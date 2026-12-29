// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSnapEngine/SnapState.h>

#include <PhosphorEngine/DesktopRemap.h>

#include <algorithm>

namespace PhosphorSnapEngine {

SnapState::SnapState(const QString& screenId, QObject* parent)
    : QObject(parent)
    , m_screenId(screenId)
{
}

SnapState::~SnapState() = default;

uint8_t SnapState::compatBitsForFlags(uint16_t flags) noexcept
{
    uint8_t bits = 0;
    if ((flags & SnapStateTable::FlagHasZones) != 0) {
        bits = static_cast<uint8_t>(bits | CompatZones);
    }
    if ((flags & SnapStateTable::FlagHasScreen) != 0) {
        bits = static_cast<uint8_t>(bits | CompatScreens);
    }
    if ((flags & SnapStateTable::FlagHasDesktop) != 0) {
        bits = static_cast<uint8_t>(bits | CompatDesktops);
    }
    if ((flags & SnapStateTable::FlagHasPreFloatZones) != 0) {
        bits = static_cast<uint8_t>(bits | CompatPreFloatZones);
    }
    if ((flags & SnapStateTable::FlagHasPreFloatScreen) != 0) {
        bits = static_cast<uint8_t>(bits | CompatPreFloatScreens);
    }
    return bits;
}

// ── Window-id canonicalization ──────────────────────────────────────────────
//
// The KWin effect freezes a window's composite id `appId|instanceId` at first
// observation, but that freeze is per effect process. If the effect restarts
// while a window's WM_CLASS mutated during downtime (Electron/CEF apps rename
// their class after mapping), the restarted effect re-derives a DIFFERENT
// composite (`appId'|instanceId`) for the same window, while the daemon's snap
// stores still hold the old `appId|instanceId`. Canonicalizing every store key
// through the shared registry (instanceId → first-seen composite) re-unifies the
// two: the stable instanceId never changes, so both composites resolve to the
// first-seen one. Mirrors AutotileEngine, which already does this for tiling
// state (issue #628).
//
// SnapState only ever LOOKS UP (never seeds): the daemon seeds the canonical
// mapping once per window in WindowTrackingAdaptor::setWindowMetadata (the
// universal window-open choke point), so by the time any snap accessor runs the
// window already has a canonical entry. A lookup also never mints a registry
// entry for an id that is not a window's, which a seeding call would.

QString SnapState::canonicalizeForLookup(const QString& rawWindowId) const
{
    if (m_windowRegistry) {
        return m_windowRegistry->canonicalizeForLookup(rawWindowId);
    }
    return rawWindowId;
}

SnapWindowHandle SnapState::findHandle(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.findHandle(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.findHandle(windowId);
}

// ── IPlacementState ─────────────────────────────────────────────────────────

QString SnapState::screenId() const
{
    return m_screenId;
}

int SnapState::windowCount() const
{
    return m_table.managedWindowCount();
}

QStringList SnapState::managedWindows() const
{
    QStringList list;
    m_table.managedWindowsInto(list);
    return list;
}

bool SnapState::containsWindow(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.containsWindow(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.containsWindow(windowId);
}

bool SnapState::isFloating(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.isFloating(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.isFloating(windowId);
}

QStringList SnapState::floatingWindows() const
{
    QStringList list;
    m_table.floatingWindowsInto(list);
    return list;
}

QString SnapState::placementIdForWindow(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.placementIdForWindow(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.placementIdForWindow(windowId);
}

// ── Zone Assignment CRUD ────────────────────────────────────────────────────

void SnapState::assignWindowToZone(const QString& rawWindowId, const QString& zoneId, const QString& screenId,
                                   int virtualDesktop)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (zoneId.isEmpty()) {
        clearZoneAssignment(windowId, /*preserveScreenAndDesktop=*/false);
        return;
    }
    if (windowId.isEmpty()) {
        return;
    }

    const SnapStateTable::AssignResult res = m_table.assignSingleZone(windowId, zoneId, screenId, virtualDesktop);
    markCompatDirty(static_cast<uint8_t>(CompatZones | CompatScreens | CompatDesktops));

    if (res.zoneChanged) {
        Q_EMIT windowAssigned(windowId, zoneId);
    }
    if (res.wasFloating) {
        Q_EMIT floatingChanged(windowId, false);
    }
    if (res.zoneChanged || res.screenChanged || res.desktopChanged || res.wasFloating) {
        Q_EMIT stateChanged();
    }
}

void SnapState::assignWindowToZones(const QString& rawWindowId, const QStringList& zoneIds, const QString& screenId,
                                    int virtualDesktop)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (windowId.isEmpty()) {
        return;
    }
    if (zoneIds.isEmpty()) {
        clearZoneAssignment(windowId, /*preserveScreenAndDesktop=*/false);
        return;
    }

    const bool hasEmpty = std::any_of(zoneIds.cbegin(), zoneIds.cend(), [](const QString& id) {
        return id.isEmpty();
    });

    QStringList filtered;
    const QStringList* effectiveZones = &zoneIds;
    if (hasEmpty) {
        filtered.reserve(zoneIds.size());
        for (const QString& id : zoneIds) {
            if (!id.isEmpty()) {
                filtered.append(id);
            }
        }
        if (filtered.isEmpty()) {
            return;
        }
        effectiveZones = &filtered;
    }

    const SnapStateTable::AssignResult res = (effectiveZones->size() == 1)
        ? m_table.assignSingleZone(windowId, effectiveZones->constFirst(), screenId, virtualDesktop)
        : m_table.assignZones(windowId, *effectiveZones, screenId, virtualDesktop);
    markCompatDirty(static_cast<uint8_t>(CompatZones | CompatScreens | CompatDesktops));

    if (res.zoneChanged) {
        Q_EMIT windowAssigned(windowId, effectiveZones->constFirst());
    }
    if (res.wasFloating) {
        // The dedicated signal must fire like setFloating/setFloatingOnScreen
        // do, or an exported-API subscriber tracking float state via
        // floatingChanged misses every snap-clears-float transition.
        Q_EMIT floatingChanged(windowId, false);
    }
    if (res.zoneChanged || res.screenChanged || res.desktopChanged || res.wasFloating) {
        Q_EMIT stateChanged();
    }
}

SnapState::UnassignResult SnapState::unassignWindow(const QString& rawWindowId)
{
    return clearZoneAssignment(canonicalizeForLookup(rawWindowId), /*preserveScreenAndDesktop=*/false);
}

bool SnapState::clearScreenAndDesktop(const QString& rawWindowId)
{
    const bool removed = m_windowRegistry
        ? m_table.clearScreenAndDesktop(m_windowRegistry->canonicalizeForLookup(rawWindowId))
        : m_table.clearScreenAndDesktop(rawWindowId);
    if (removed) {
        markCompatDirty(static_cast<uint8_t>(CompatScreens | CompatDesktops));
    }
    return removed;
}

SnapState::UnassignResult SnapState::finishZoneClear(const QString& canonicalWindowId,
                                                     const SnapStateTable::ClearZoneResult& clearRes, uint8_t dirtyBits)
{
    UnassignResult result;
    if (!clearRes.wasAssigned) {
        return result;
    }
    result.wasAssigned = true;
    markCompatDirty(dirtyBits);
    if (clearRes.matchedLastUsed) {
        m_lastUsedZoneId.clear();
        m_lastUsedScreenId.clear();
        m_lastUsedZoneClass.clear();
        m_lastUsedDesktop = 0;
        result.lastUsedZoneCleared = true;
    }
    Q_EMIT windowUnassigned(canonicalWindowId);
    Q_EMIT stateChanged();
    return result;
}

SnapState::UnassignResult SnapState::clearZoneAssignment(const QString& rawWindowId, bool preserveScreenAndDesktop)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const SnapStateTable::ClearZoneResult clearRes =
        m_table.clearZoneAssignment(windowId, preserveScreenAndDesktop, m_lastUsedZoneId);
    const uint8_t dirtyBits = preserveScreenAndDesktop
        ? static_cast<uint8_t>(CompatZones)
        : static_cast<uint8_t>(CompatZones | CompatScreens | CompatDesktops);
    return finishZoneClear(windowId, clearRes, dirtyBits);
}

QString SnapState::screenForWindow(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.screenForWindow(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.screenForWindow(windowId);
}

void SnapState::recordResidence(const QString& rawWindowId, const QString& screenId, int virtualDesktop)
{
    if (rawWindowId.isEmpty() || screenId.isEmpty()) {
        return;
    }
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const SnapStateTable::ResidenceResult res = m_table.recordResidence(windowId, screenId, virtualDesktop);
    if (res.screenChanged) {
        markCompatDirty(CompatScreens);
    }
    if (res.desktopChanged) {
        markCompatDirty(CompatDesktops);
    }
    if (res.screenChanged || res.desktopChanged) {
        Q_EMIT stateChanged();
    }
}

void SnapState::renumberDesktopsAfterRemoval(int removedDesktop)
{
    if (removedDesktop < 1) {
        return;
    }
    // The removal map has to reach every number this store holds, or one
    // above its old count would read as outside the list and keep its number.
    const int highest = std::max({removedDesktop, m_lastUsedDesktop, m_table.highestDesktop()});
    remapDesktops(PhosphorEngine::DesktopRemap::removal(removedDesktop, highest));
}

void SnapState::remapDesktops(const PhosphorEngine::DesktopRemap& remap)
{
    bool changed = m_table.remapDesktops(remap);
    if (changed) {
        markCompatDirty(CompatDesktops);
    }
    if (const int next = remap.map(m_lastUsedDesktop); next != m_lastUsedDesktop) {
        m_lastUsedDesktop = next;
        changed = true;
    }
    if (changed) {
        Q_EMIT stateChanged();
    }
}

int SnapState::desktopForWindow(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.desktopForWindow(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.desktopForWindow(windowId);
}

bool SnapState::reassignDesktop(const QString& rawWindowId, int virtualDesktop)
{
    const bool changed = m_windowRegistry
        ? m_table.reassignDesktop(m_windowRegistry->canonicalizeForLookup(rawWindowId), virtualDesktop)
        : m_table.reassignDesktop(rawWindowId, virtualDesktop);
    if (!changed) {
        return false;
    }
    markCompatDirty(CompatDesktops);
    Q_EMIT stateChanged();
    return true;
}

QStringList SnapState::windowsOnScreenAndDesktop(const QString& screenId, int virtualDesktop) const
{
    QStringList result;
    m_table.windowsOnScreenAndDesktopInto(screenId, virtualDesktop, result);
    return result;
}

const QHash<QString, QString>& SnapState::screenAssignments() const
{
    if ((m_compatDirtyMask & CompatScreens) != 0) {
        m_table.exportScreenAssignments(m_compatScreenAssignments);
        m_compatDirtyMask = static_cast<uint8_t>(m_compatDirtyMask & ~CompatScreens);
    }
    return m_compatScreenAssignments;
}

const QHash<QString, int>& SnapState::desktopAssignments() const
{
    if ((m_compatDirtyMask & CompatDesktops) != 0) {
        m_table.exportDesktopAssignments(m_compatDesktopAssignments);
        m_compatDirtyMask = static_cast<uint8_t>(m_compatDirtyMask & ~CompatDesktops);
    }
    return m_compatDesktopAssignments;
}

void SnapState::setScreenAssignments(const QHash<QString, QString>& s)
{
    if (!m_table.replaceScreenAssignments(s)) {
        return;
    }
    markCompatDirty(CompatScreens);
    Q_EMIT stateChanged();
}

QString SnapState::zoneForWindow(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.zoneForWindow(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.zoneForWindow(windowId);
}

QStringList SnapState::zonesForWindow(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.zonesForWindow(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.zonesForWindow(windowId);
}

QStringList SnapState::windowsInZone(const QString& zoneId) const
{
    QStringList result;
    m_table.windowsInZoneInto(zoneId, result);
    return result;
}

QStringList SnapState::snappedWindows() const
{
    QStringList result;
    m_table.snappedWindowsInto(result);
    return result;
}

bool SnapState::isWindowSnapped(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.isSnapped(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.isSnapped(windowId);
}

void SnapState::noteFocused(const QString& rawWindowId)
{
    if (!m_windowRegistry) {
        m_table.noteFocused(rawWindowId);
        return;
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    m_table.noteFocused(windowId);
}

QString SnapState::lastSnappedFocus() const
{
    return m_table.lastSnappedFocus();
}

QString SnapState::lastFloatingFocus() const
{
    return m_table.lastFloatingFocus();
}

// ── Floating State ──────────────────────────────────────────────────────────

void SnapState::setFloating(const QString& rawWindowId, bool floating)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (m_table.setFloating(windowId, floating)) {
        Q_EMIT floatingChanged(windowId, floating);
        Q_EMIT stateChanged();
    }
}

bool SnapState::isMinimizeFloat(const QString& windowId) const
{
    return m_table.isMinimizeFloat(canonicalizeForLookup(windowId));
}

void SnapState::setMinimizeFloat(const QString& windowId, bool isMinimizeFloat)
{
    m_table.setMinimizeFloat(canonicalizeForLookup(windowId), isMinimizeFloat);
}

bool SnapState::isUserFloat(const QString& windowId) const
{
    return m_table.isUserFloat(canonicalizeForLookup(windowId));
}

bool SnapState::setUserFloat(const QString& windowId, bool isUserFloat)
{
    return m_table.setUserFloat(canonicalizeForLookup(windowId), isUserFloat);
}

bool SnapState::isFrozenFloat(const QString& windowId) const
{
    return m_table.isFrozenFloat(canonicalizeForLookup(windowId));
}

void SnapState::setFrozenFloat(const QString& windowId, bool isFrozenFloat)
{
    m_table.setFrozenFloat(canonicalizeForLookup(windowId), isFrozenFloat);
}

void SnapState::setFloatingOnScreen(const QString& rawWindowId, const QString& screenId, int virtualDesktop)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (windowId.isEmpty() || screenId.isEmpty()) {
        return;
    }
    const SnapStateTable::SetFloatingOnScreenResult res =
        m_table.setFloatingOnScreen(windowId, screenId, virtualDesktop);
    if (res.screenChanged) {
        markCompatDirty(CompatScreens);
    }
    if (res.desktopChanged) {
        markCompatDirty(CompatDesktops);
    }
    if (res.changed) {
        Q_EMIT floatingChanged(windowId, true);
        Q_EMIT stateChanged();
    }
}

SnapState::UnassignResult SnapState::unsnapForFloat(const QString& rawWindowId)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const SnapStateTable::ClearZoneResult clearRes = m_table.unsnapForFloat(windowId, m_lastUsedZoneId);
    return finishZoneClear(windowId, clearRes,
                           static_cast<uint8_t>(CompatZones | CompatPreFloatZones | CompatPreFloatScreens));
}

QString SnapState::preFloatScreen(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.preFloatScreen(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.preFloatScreen(windowId);
}

QString SnapState::preFloatZone(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.preFloatZone(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.preFloatZone(windowId);
}

QStringList SnapState::preFloatZones(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.preFloatZones(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.preFloatZones(windowId);
}

bool SnapState::clearPreFloatZone(const QString& rawWindowId)
{
    const bool removed = m_windowRegistry
        ? m_table.clearPreFloatZone(m_windowRegistry->canonicalizeForLookup(rawWindowId))
        : m_table.clearPreFloatZone(rawWindowId);
    if (removed) {
        markCompatDirty(static_cast<uint8_t>(CompatPreFloatZones | CompatPreFloatScreens));
        Q_EMIT stateChanged();
    }
    return removed;
}

void SnapState::addPreFloatZone(const QString& rawWindowId, const QStringList& zoneIds)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (!m_table.addPreFloatZone(windowId, zoneIds)) {
        return;
    }
    markCompatDirty(CompatPreFloatZones);
    Q_EMIT stateChanged();
}

void SnapState::addPreFloatScreen(const QString& rawWindowId, const QString& screenId)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (!m_table.addPreFloatScreen(windowId, screenId)) {
        return;
    }
    markCompatDirty(CompatPreFloatScreens);
    Q_EMIT stateChanged();
}

const QHash<QString, QStringList>& SnapState::preFloatZoneAssignments() const
{
    if ((m_compatDirtyMask & CompatPreFloatZones) != 0) {
        m_table.exportPreFloatZoneAssignments(m_compatPreFloatZoneAssignments);
        m_compatDirtyMask = static_cast<uint8_t>(m_compatDirtyMask & ~CompatPreFloatZones);
    }
    return m_compatPreFloatZoneAssignments;
}

const QHash<QString, QString>& SnapState::preFloatScreenAssignments() const
{
    if ((m_compatDirtyMask & CompatPreFloatScreens) != 0) {
        m_table.exportPreFloatScreenAssignments(m_compatPreFloatScreenAssignments);
        m_compatDirtyMask = static_cast<uint8_t>(m_compatDirtyMask & ~CompatPreFloatScreens);
    }
    return m_compatPreFloatScreenAssignments;
}

void SnapState::setPreFloatScreenAssignments(const QHash<QString, QString>& a)
{
    if (!m_table.replacePreFloatScreenAssignments(a)) {
        return;
    }
    markCompatDirty(CompatPreFloatScreens);
    Q_EMIT stateChanged();
}

// ── Window Lifecycle ────────────────────────────────────────────────────────

bool SnapState::removeWindowData(const QString& rawWindowId)
{
    const bool removed = m_windowRegistry
        ? m_table.removeWindowData(m_windowRegistry->canonicalizeForLookup(rawWindowId))
        : m_table.removeWindowData(rawWindowId);
    if (removed) {
        markCompatDirty(CompatAll);
    }
    return removed;
}

void SnapState::windowClosed(const QString& rawWindowId)
{
    if (removeWindowData(rawWindowId)) {
        Q_EMIT stateChanged();
    }
}

void SnapState::migrateWindowTo(SnapState* target, const QString& rawWindowId, const QString& newScreenId)
{
    if (!target || target == this) {
        return;
    }
    const SnapStateTable::MigrateResult res = m_windowRegistry
        ? m_table.migrateWindowTo(target->m_table, m_windowRegistry->canonicalizeForLookup(rawWindowId), newScreenId,
                                  target->m_screenId)
        : m_table.migrateWindowTo(target->m_table, rawWindowId, newScreenId, target->m_screenId);
    if (res.moved) {
        markCompatDirty(compatBitsForFlags(res.srcAffectedFlags));
        target->markCompatDirty(compatBitsForFlags(res.dstAffectedFlags));
        Q_EMIT stateChanged();
        Q_EMIT target->stateChanged();
    }
}

bool SnapState::isEmpty() const
{
    return m_table.isEmpty() && !m_table.hasFocusMemory() && m_lastUsedZoneId.isEmpty() && m_lastUsedScreenId.isEmpty()
        && m_lastUsedZoneClass.isEmpty() && m_lastUsedDesktop == 0 && m_userSnappedClasses.isEmpty();
}

void SnapState::clear()
{
    if (isEmpty()) {
        return;
    }
    m_table.clearAllWindowData();
    m_compatZoneAssignments.clear();
    m_compatScreenAssignments.clear();
    m_compatDesktopAssignments.clear();
    m_compatPreFloatZoneAssignments.clear();
    m_compatPreFloatScreenAssignments.clear();
    m_compatDirtyMask = 0;
    m_lastUsedZoneId.clear();
    m_lastUsedScreenId.clear();
    m_lastUsedZoneClass.clear();
    m_lastUsedDesktop = 0;
    m_lastUsedSeq = 0;
    m_userSnappedClasses.clear();
    Q_EMIT stateChanged();
}

// ── Last-Used Zone Tracking ─────────────────────────────────────────────────

namespace {
// Process-wide monotonic source for the per-store last-used recency stamp. Each
// non-empty last-used write pulls the next value, so the facade can order stores
// by "most recently updated" to pick the single representative it persists.
quint64 nextLastUsedSeq()
{
    static quint64 counter = 0;
    return ++counter;
}
} // namespace

void SnapState::updateLastUsedZone(const QString& zoneId, const QString& screenId, const QString& windowClass,
                                   int virtualDesktop)
{
    if (m_lastUsedZoneId == zoneId && m_lastUsedScreenId == screenId && m_lastUsedZoneClass == windowClass
        && m_lastUsedDesktop == virtualDesktop) {
        return;
    }
    m_lastUsedZoneId = zoneId;
    m_lastUsedScreenId = screenId;
    m_lastUsedZoneClass = windowClass;
    m_lastUsedDesktop = virtualDesktop;
    if (!zoneId.isEmpty()) {
        m_lastUsedSeq = nextLastUsedSeq();
    }
    Q_EMIT stateChanged();
}

void SnapState::restoreLastUsedZone(const QString& zoneId, const QString& screenId, const QString& zoneClass,
                                    int desktop)
{
    m_lastUsedZoneId = zoneId;
    m_lastUsedScreenId = screenId;
    m_lastUsedZoneClass = zoneClass;
    m_lastUsedDesktop = desktop;
    if (!zoneId.isEmpty()) {
        m_lastUsedSeq = nextLastUsedSeq();
    }
}

// ── Auto-Snap Bookkeeping ──────────────────────────────────────────────────

void SnapState::recordSnapIntent(const QString& windowClass, bool wasUserInitiated)
{
    if (wasUserInitiated && !windowClass.isEmpty() && !m_userSnappedClasses.contains(windowClass)) {
        m_userSnappedClasses.insert(windowClass);
        Q_EMIT stateChanged();
    }
}

void SnapState::markAsAutoSnapped(const QString& rawWindowId)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (m_table.markAsAutoSnapped(windowId)) {
        Q_EMIT stateChanged();
    }
}

bool SnapState::isAutoSnapped(const QString& rawWindowId) const
{
    if (!m_windowRegistry) {
        return m_table.isAutoSnapped(rawWindowId);
    }
    const QString windowId = m_windowRegistry->canonicalizeForLookup(rawWindowId);
    return m_table.isAutoSnapped(windowId);
}

bool SnapState::clearAutoSnapped(const QString& rawWindowId)
{
    const bool removed = m_windowRegistry
        ? m_table.clearAutoSnapped(m_windowRegistry->canonicalizeForLookup(rawWindowId))
        : m_table.clearAutoSnapped(rawWindowId);
    if (removed) {
        Q_EMIT stateChanged();
        return true;
    }
    return false;
}

// ── Occupied Zone Queries ──────────────────────────────────────────────────

QSet<QString> SnapState::buildOccupiedZoneSet(const QString& screenFilter, int desktopFilter) const
{
    QSet<QString> occupied;
    m_table.collectOccupiedZonesInto(screenFilter, desktopFilter, occupied);
    return occupied;
}

int SnapState::pruneStaleAssignments(const QSet<QString>& rawAliveWindowIds)
{
    if (m_table.isEmpty()) {
        return 0;
    }
    int pruned = 0;
    if (!m_windowRegistry) {
        pruned = m_table.pruneNotIn(rawAliveWindowIds);
    } else if (rawAliveWindowIds.isEmpty()) {
        pruned = m_table.clearAllWindowData();
    } else {
        // The stores are keyed by the canonical (first-seen) composite, so the
        // alive set must be canonicalized to compare like-for-like.
        QSet<QString> aliveWindowIds;
        aliveWindowIds.reserve(rawAliveWindowIds.size());
        for (const QString& id : rawAliveWindowIds) {
            aliveWindowIds.insert(m_windowRegistry->canonicalizeForLookup(id));
        }
        pruned = m_table.pruneNotIn(aliveWindowIds);
    }
    if (pruned > 0) {
        markCompatDirty(CompatAll);
        Q_EMIT stateChanged();
    }
    return pruned;
}

const QHash<QString, QStringList>& SnapState::zoneAssignments() const
{
    if ((m_compatDirtyMask & CompatZones) != 0) {
        m_table.exportZoneAssignments(m_compatZoneAssignments);
        m_compatDirtyMask = static_cast<uint8_t>(m_compatDirtyMask & ~CompatZones);
    }
    return m_compatZoneAssignments;
}

} // namespace PhosphorSnapEngine
