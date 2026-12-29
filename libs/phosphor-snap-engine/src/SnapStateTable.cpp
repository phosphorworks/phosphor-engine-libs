// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSnapEngine/SnapStateTable.h>

#include <PhosphorEngine/DesktopRemap.h>

#include <algorithm>
#include <utility>

namespace PhosphorSnapEngine {

namespace {

constexpr size_t kMinBuckets = 16;

size_t nextPowerOfTwo(size_t value) noexcept
{
    size_t n = kMinBuckets;
    while (n < value && n < (size_t{1} << 28)) {
        n <<= 1;
    }
    return n;
}

uint32_t bumpGeneration(uint32_t generation) noexcept
{
    const uint32_t next = generation + 1u;
    return next == 0u ? 1u : next;
}

bool containsZone(const QStringList& zones, size_t primaryHash, QStringView target, size_t targetHash) noexcept
{
    if (zones.size() == 1) {
        return primaryHash == targetHash && QStringView(zones.constFirst()) == target;
    }
    for (const QString& z : zones) {
        if (QStringView(z) == target) {
            return true;
        }
    }
    return false;
}

} // namespace

SnapStateTable::SnapStateTable() = default;
SnapStateTable::~SnapStateTable() = default;

SnapStateTable::SnapStateTable(SnapStateTable&& other) noexcept
    : m_generations(std::move(other.m_generations))
    , m_flags(std::move(other.m_flags))
    , m_desktops(std::move(other.m_desktops))
    , m_idHashes(std::move(other.m_idHashes))
    , m_primaryZoneHashes(std::move(other.m_primaryZoneHashes))
    , m_activePos(std::move(other.m_activePos))
    , m_activeSlots(std::move(other.m_activeSlots))
    , m_freeSlots(std::move(other.m_freeSlots))
    , m_buckets(std::move(other.m_buckets))
    , m_bucketOccupied(std::exchange(other.m_bucketOccupied, 0))
    , m_managedCount(std::exchange(other.m_managedCount, 0))
    , m_snappedCount(std::exchange(other.m_snappedCount, 0))
    , m_floatingCount(std::exchange(other.m_floatingCount, 0))
    , m_screenCount(std::exchange(other.m_screenCount, 0))
    , m_desktopCount(std::exchange(other.m_desktopCount, 0))
    , m_preFloatZonesCount(std::exchange(other.m_preFloatZonesCount, 0))
    , m_preFloatScreenCount(std::exchange(other.m_preFloatScreenCount, 0))
    , m_lastSnappedFocus(std::exchange(other.m_lastSnappedFocus, SnapWindowHandle{}))
    , m_lastFloatingFocus(std::exchange(other.m_lastFloatingFocus, SnapWindowHandle{}))
    , m_windowIds(std::move(other.m_windowIds))
    , m_zones(std::move(other.m_zones))
    , m_screens(std::move(other.m_screens))
    , m_preFloatZones(std::move(other.m_preFloatZones))
    , m_preFloatScreens(std::move(other.m_preFloatScreens))
{
}

SnapStateTable& SnapStateTable::operator=(SnapStateTable&& other) noexcept
{
    if (this == &other) {
        return *this;
    }
    m_generations = std::move(other.m_generations);
    m_flags = std::move(other.m_flags);
    m_desktops = std::move(other.m_desktops);
    m_idHashes = std::move(other.m_idHashes);
    m_primaryZoneHashes = std::move(other.m_primaryZoneHashes);
    m_activePos = std::move(other.m_activePos);
    m_activeSlots = std::move(other.m_activeSlots);
    m_freeSlots = std::move(other.m_freeSlots);
    m_buckets = std::move(other.m_buckets);
    m_bucketOccupied = std::exchange(other.m_bucketOccupied, 0);
    m_managedCount = std::exchange(other.m_managedCount, 0);
    m_snappedCount = std::exchange(other.m_snappedCount, 0);
    m_floatingCount = std::exchange(other.m_floatingCount, 0);
    m_screenCount = std::exchange(other.m_screenCount, 0);
    m_desktopCount = std::exchange(other.m_desktopCount, 0);
    m_preFloatZonesCount = std::exchange(other.m_preFloatZonesCount, 0);
    m_preFloatScreenCount = std::exchange(other.m_preFloatScreenCount, 0);
    m_lastSnappedFocus = std::exchange(other.m_lastSnappedFocus, SnapWindowHandle{});
    m_lastFloatingFocus = std::exchange(other.m_lastFloatingFocus, SnapWindowHandle{});
    m_windowIds = std::move(other.m_windowIds);
    m_zones = std::move(other.m_zones);
    m_screens = std::move(other.m_screens);
    m_preFloatZones = std::move(other.m_preFloatZones);
    m_preFloatScreens = std::move(other.m_preFloatScreens);
    return *this;
}

const QString& SnapStateTable::emptyString() noexcept
{
    static const QString kEmpty;
    return kEmpty;
}

const QStringList& SnapStateTable::emptyStringList() noexcept
{
    static const QStringList kEmpty;
    return kEmpty;
}

void SnapStateTable::reserve(int expectedWindows)
{
    if (expectedWindows <= 0) {
        return;
    }
    const auto cap = static_cast<size_t>(expectedWindows);
    m_generations.reserve(cap);
    m_flags.reserve(cap);
    m_desktops.reserve(cap);
    m_idHashes.reserve(cap);
    m_primaryZoneHashes.reserve(cap);
    m_activePos.reserve(cap);
    m_activeSlots.reserve(cap);
    m_freeSlots.reserve(cap);
    m_windowIds.reserve(cap);
    m_zones.reserve(cap);
    m_screens.reserve(cap);
    m_preFloatZones.reserve(cap);
    m_preFloatScreens.reserve(cap);

    const size_t minBuckets = nextPowerOfTwo((cap * 10u + 6u) / 7u);
    if (m_buckets.size() < minBuckets) {
        rehashBuckets(minBuckets);
    }
}

// ── Generational handle lookup and validation ────────────────────────────────

bool SnapStateTable::isValidHandle(SnapWindowHandle handle) const noexcept
{
    return handle.isValid() && handle.index < m_generations.size()
        && m_activePos[handle.index] != SnapWindowHandle::InvalidIndex
        && m_generations[handle.index] == handle.generation;
}

SnapWindowHandle SnapStateTable::findHandle(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return {};
    }
    return SnapWindowHandle{slot, m_generations[slot]};
}

// ── Handle-based O(1) queries ────────────────────────────────────────────────

uint16_t SnapStateTable::flags(SnapWindowHandle handle) const noexcept
{
    return isValidHandle(handle) ? m_flags[handle.index] : static_cast<uint16_t>(FlagNone);
}

bool SnapStateTable::containsWindow(SnapWindowHandle handle) const noexcept
{
    return (flags(handle) & (FlagHasZones | FlagFloating)) != 0;
}

bool SnapStateTable::isSnapped(SnapWindowHandle handle) const noexcept
{
    return (flags(handle) & FlagHasZones) != 0;
}

bool SnapStateTable::isFloating(SnapWindowHandle handle) const noexcept
{
    return (flags(handle) & FlagFloating) != 0;
}

bool SnapStateTable::isAutoSnapped(SnapWindowHandle handle) const noexcept
{
    return (flags(handle) & FlagAutoSnapped) != 0;
}

int SnapStateTable::desktop(SnapWindowHandle handle) const noexcept
{
    return isValidHandle(handle) && (m_flags[handle.index] & FlagHasDesktop) ? m_desktops[handle.index] : 0;
}

QStringView SnapStateTable::windowIdView(SnapWindowHandle handle) const noexcept
{
    return isValidHandle(handle) ? QStringView(m_windowIds[handle.index]) : QStringView{};
}

QStringView SnapStateTable::screenView(SnapWindowHandle handle) const noexcept
{
    return isValidHandle(handle) && (m_flags[handle.index] & FlagHasScreen) ? QStringView(m_screens[handle.index])
                                                                            : QStringView{};
}

QStringView SnapStateTable::primaryZoneView(SnapWindowHandle handle) const noexcept
{
    if (!isValidHandle(handle) || (m_flags[handle.index] & FlagHasZones) == 0 || m_zones[handle.index].isEmpty()) {
        return {};
    }
    return QStringView(m_zones[handle.index].constFirst());
}

QStringView SnapStateTable::preFloatScreenView(SnapWindowHandle handle) const noexcept
{
    return isValidHandle(handle) && (m_flags[handle.index] & FlagHasPreFloatScreen)
        ? QStringView(m_preFloatScreens[handle.index])
        : QStringView{};
}

QStringView SnapStateTable::preFloatPrimaryZoneView(SnapWindowHandle handle) const noexcept
{
    if (!isValidHandle(handle) || (m_flags[handle.index] & FlagHasPreFloatZones) == 0
        || m_preFloatZones[handle.index].isEmpty()) {
        return {};
    }
    return QStringView(m_preFloatZones[handle.index].constFirst());
}

const QStringList& SnapStateTable::zones(SnapWindowHandle handle) const noexcept
{
    return isValidHandle(handle) && (m_flags[handle.index] & FlagHasZones) ? m_zones[handle.index] : emptyStringList();
}

const QStringList& SnapStateTable::preFloatZones(SnapWindowHandle handle) const noexcept
{
    return isValidHandle(handle) && (m_flags[handle.index] & FlagHasPreFloatZones) ? m_preFloatZones[handle.index]
                                                                                   : emptyStringList();
}

// ── String-keyed O(1) queries ────────────────────────────────────────────────

bool SnapStateTable::containsWindow(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    return slot != SnapWindowHandle::InvalidIndex && (m_flags[slot] & (FlagHasZones | FlagFloating)) != 0;
}

bool SnapStateTable::isSnapped(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    return slot != SnapWindowHandle::InvalidIndex && (m_flags[slot] & FlagHasZones) != 0;
}

bool SnapStateTable::isFloating(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    return slot != SnapWindowHandle::InvalidIndex && (m_flags[slot] & FlagFloating) != 0;
}

bool SnapStateTable::isAutoSnapped(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    return slot != SnapWindowHandle::InvalidIndex && (m_flags[slot] & FlagAutoSnapped) != 0;
}

int SnapStateTable::desktopForWindow(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasDesktop) == 0) {
        return 0;
    }
    return m_desktops[slot];
}

QString SnapStateTable::screenForWindow(QStringView windowId) const
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasScreen) == 0) {
        return {};
    }
    return m_screens[slot];
}

QString SnapStateTable::zoneForWindow(QStringView windowId) const
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasZones) == 0 || m_zones[slot].isEmpty()) {
        return {};
    }
    return m_zones[slot].constFirst();
}

QStringList SnapStateTable::zonesForWindow(QStringView windowId) const
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasZones) == 0) {
        return {};
    }
    return m_zones[slot];
}

QString SnapStateTable::placementIdForWindow(QStringView windowId) const
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return {};
    }
    const uint16_t f = m_flags[slot];
    if ((f & FlagFloating) != 0 || (f & FlagHasZones) == 0 || m_zones[slot].isEmpty()) {
        return {};
    }
    return m_zones[slot].constFirst();
}

QString SnapStateTable::preFloatScreen(QStringView windowId) const
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasPreFloatScreen) == 0) {
        return {};
    }
    return m_preFloatScreens[slot];
}

QString SnapStateTable::preFloatZone(QStringView windowId) const
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasPreFloatZones) == 0
        || m_preFloatZones[slot].isEmpty()) {
        return {};
    }
    return m_preFloatZones[slot].constFirst();
}

QStringList SnapStateTable::preFloatZones(QStringView windowId) const
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasPreFloatZones) == 0) {
        return {};
    }
    return m_preFloatZones[slot];
}

int SnapStateTable::highestDesktop() const noexcept
{
    int highest = 0;
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasDesktop) != 0 && m_desktops[slot] > highest) {
            highest = m_desktops[slot];
        }
    }
    return highest;
}

// ── Buffer-reusing bulk queries ──────────────────────────────────────────────

void SnapStateTable::managedWindowsInto(QStringList& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_managedCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagManagedMask) != 0) {
            out.append(m_windowIds[slot]);
        }
    }
    out.sort();
}

void SnapStateTable::snappedWindowsInto(QStringList& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_snappedCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasZones) != 0) {
            out.append(m_windowIds[slot]);
        }
    }
}

void SnapStateTable::floatingWindowsInto(QStringList& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_floatingCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagFloating) != 0) {
            out.append(m_windowIds[slot]);
        }
    }
    out.sort();
}

void SnapStateTable::windowsInZoneInto(QStringView zoneId, QStringList& out) const
{
    out.clear();
    if (m_snappedCount == 0) {
        return;
    }
    const size_t targetHash = qHash(zoneId);
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasZones) == 0) {
            continue;
        }
        if (containsZone(m_zones[slot], m_primaryZoneHashes[slot], zoneId, targetHash)) {
            out.append(m_windowIds[slot]);
        }
    }
}

void SnapStateTable::windowsOnScreenAndDesktopInto(QStringView screenId, int virtualDesktop, QStringList& out) const
{
    out.clear();
    if (m_desktopCount == 0) {
        return;
    }
    for (const uint32_t slot : m_activeSlots) {
        const uint16_t f = m_flags[slot];
        if ((f & FlagHasDesktop) == 0 || m_desktops[slot] != virtualDesktop) {
            continue;
        }
        const QStringView winScreen = (f & FlagHasScreen) != 0 ? QStringView(m_screens[slot]) : QStringView{};
        if (winScreen != screenId) {
            continue;
        }
        out.append(m_windowIds[slot]);
    }
    out.sort();
}

void SnapStateTable::collectOccupiedZonesInto(QStringView screenFilter, int desktopFilter, QSet<QString>& out) const
{
    out.clear();
    if (m_snappedCount == 0) {
        return;
    }
    const bool filterScreen = !screenFilter.isEmpty();
    const bool filterDesktop = desktopFilter > 0;
    for (const uint32_t slot : m_activeSlots) {
        const uint16_t f = m_flags[slot];
        if ((f & FlagHasZones) == 0) {
            continue;
        }
        if (filterDesktop) {
            const int winDesktop = (f & FlagHasDesktop) != 0 ? m_desktops[slot] : 0;
            if (winDesktop != 0 && winDesktop != desktopFilter) {
                continue;
            }
        }
        if (filterScreen) {
            if ((f & FlagHasScreen) == 0 || QStringView(m_screens[slot]) != screenFilter) {
                continue;
            }
        }
        for (const QString& zoneId : m_zones[slot]) {
            out.insert(zoneId);
        }
    }
}

// ── Mutations ────────────────────────────────────────────────────────────────

SnapStateTable::AssignResult SnapStateTable::assignSingleZone(const QString& windowId, const QString& zoneId,
                                                              const QString& screenId, int virtualDesktop)
{
    AssignResult res;
    if (windowId.isEmpty() || zoneId.isEmpty()) {
        return res;
    }
    const size_t hash = qHash(QStringView(windowId));
    const uint32_t slot = findOrCreateSlot(windowId, hash);
    const uint16_t oldFlags = m_flags[slot];

    res.zoneChanged =
        (oldFlags & FlagHasZones) == 0 || m_zones[slot].size() != 1 || m_zones[slot].constFirst() != zoneId;
    res.screenChanged =
        ((oldFlags & FlagHasScreen) != 0 ? QStringView(m_screens[slot]) : QStringView{}) != QStringView(screenId);
    res.desktopChanged = ((oldFlags & FlagHasDesktop) != 0 ? m_desktops[slot] : -1) != virtualDesktop;
    res.wasFloating = (oldFlags & FlagFloating) != 0;

    if (res.zoneChanged) {
        if (m_zones[slot].size() == 1) {
            m_zones[slot][0] = zoneId;
        } else {
            m_zones[slot].resize(1);
            m_zones[slot][0] = zoneId;
        }
        m_primaryZoneHashes[slot] = qHash(QStringView(zoneId));
    }
    m_screens[slot] = screenId;
    m_desktops[slot] = virtualDesktop;

    const uint16_t newFlags =
        static_cast<uint16_t>((oldFlags & ~FlagFloating) | FlagHasZones | FlagHasScreen | FlagHasDesktop);
    setSlotFlags(slot, newFlags);

    if (res.wasFloating && m_lastFloatingFocus.index == slot) {
        m_lastFloatingFocus = {};
    }
    return res;
}

SnapStateTable::AssignResult SnapStateTable::assignZones(const QString& windowId, const QStringList& validZoneIds,
                                                         const QString& screenId, int virtualDesktop)
{
    AssignResult res;
    if (windowId.isEmpty() || validZoneIds.isEmpty()) {
        return res;
    }
    const size_t hash = qHash(QStringView(windowId));
    const uint32_t slot = findOrCreateSlot(windowId, hash);
    const uint16_t oldFlags = m_flags[slot];

    res.zoneChanged = (oldFlags & FlagHasZones) == 0 || m_zones[slot] != validZoneIds;
    res.screenChanged =
        ((oldFlags & FlagHasScreen) != 0 ? QStringView(m_screens[slot]) : QStringView{}) != QStringView(screenId);
    res.desktopChanged = ((oldFlags & FlagHasDesktop) != 0 ? m_desktops[slot] : -1) != virtualDesktop;
    res.wasFloating = (oldFlags & FlagFloating) != 0;

    if (res.zoneChanged) {
        m_zones[slot] = validZoneIds;
        m_primaryZoneHashes[slot] = qHash(QStringView(validZoneIds.constFirst()));
    }
    m_screens[slot] = screenId;
    m_desktops[slot] = virtualDesktop;

    const uint16_t newFlags =
        static_cast<uint16_t>((oldFlags & ~FlagFloating) | FlagHasZones | FlagHasScreen | FlagHasDesktop);
    setSlotFlags(slot, newFlags);

    if (res.wasFloating && m_lastFloatingFocus.index == slot) {
        m_lastFloatingFocus = {};
    }
    return res;
}

SnapStateTable::ClearZoneResult SnapStateTable::clearZoneAssignment(QStringView windowId, bool preserveScreenAndDesktop,
                                                                    QStringView lastUsedZoneId)
{
    ClearZoneResult res;
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasZones) == 0) {
        return res;
    }
    res.wasAssigned = true;
    if (!lastUsedZoneId.isEmpty()) {
        res.matchedLastUsed =
            containsZone(m_zones[slot], m_primaryZoneHashes[slot], lastUsedZoneId, qHash(lastUsedZoneId));
    }

    if (m_lastSnappedFocus.index == slot) {
        m_lastSnappedFocus = {};
    }

    uint16_t newFlags = static_cast<uint16_t>(m_flags[slot] & ~FlagHasZones);
    m_zones[slot].clear();
    m_primaryZoneHashes[slot] = 0;

    if (!preserveScreenAndDesktop) {
        newFlags = static_cast<uint16_t>(newFlags & ~(FlagHasScreen | FlagHasDesktop));
        m_screens[slot].clear();
        m_desktops[slot] = 0;
    }

    setSlotFlags(slot, newFlags);
    return res;
}

SnapStateTable::ClearZoneResult SnapStateTable::unsnapForFloat(QStringView windowId, QStringView lastUsedZoneId)
{
    ClearZoneResult res;
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagHasZones) == 0) {
        return res;
    }
    res.wasAssigned = true;
    if (!lastUsedZoneId.isEmpty()) {
        res.matchedLastUsed =
            containsZone(m_zones[slot], m_primaryZoneHashes[slot], lastUsedZoneId, qHash(lastUsedZoneId));
    }

    uint16_t newFlags = static_cast<uint16_t>(m_flags[slot] & ~FlagHasZones);
    if (!m_zones[slot].isEmpty()) {
        m_preFloatZones[slot] = std::move(m_zones[slot]);
        newFlags = static_cast<uint16_t>(newFlags | FlagHasPreFloatZones);
        if ((newFlags & FlagHasScreen) != 0 && !m_screens[slot].isEmpty()) {
            m_preFloatScreens[slot] = m_screens[slot];
            newFlags = static_cast<uint16_t>(newFlags | FlagHasPreFloatScreen);
        }
    }
    m_zones[slot].clear();
    m_primaryZoneHashes[slot] = 0;

    if (m_lastSnappedFocus.index == slot) {
        m_lastSnappedFocus = {};
    }

    setSlotFlags(slot, newFlags);
    return res;
}

bool SnapStateTable::clearScreenAndDesktop(QStringView windowId)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return false;
    }
    const uint16_t oldFlags = m_flags[slot];
    if ((oldFlags & (FlagHasScreen | FlagHasDesktop)) == 0) {
        return false;
    }
    m_screens[slot].clear();
    m_desktops[slot] = 0;
    setSlotFlags(slot, static_cast<uint16_t>(oldFlags & ~(FlagHasScreen | FlagHasDesktop)));
    return true;
}

SnapStateTable::ResidenceResult SnapStateTable::recordResidence(const QString& windowId, const QString& screenId,
                                                                int virtualDesktop)
{
    ResidenceResult res;
    if (windowId.isEmpty() || screenId.isEmpty()) {
        return res;
    }
    const size_t hash = qHash(QStringView(windowId));
    const uint32_t slot = findOrCreateSlot(windowId, hash);
    const uint16_t oldFlags = m_flags[slot];
    uint16_t newFlags = oldFlags;

    if ((oldFlags & FlagHasScreen) == 0 || m_screens[slot] != screenId) {
        m_screens[slot] = screenId;
        newFlags = static_cast<uint16_t>(newFlags | FlagHasScreen);
        res.screenChanged = true;
    }
    if ((oldFlags & FlagHasDesktop) == 0 || m_desktops[slot] != virtualDesktop) {
        m_desktops[slot] = virtualDesktop;
        newFlags = static_cast<uint16_t>(newFlags | FlagHasDesktop);
        res.desktopChanged = true;
    }
    if (newFlags != oldFlags) {
        setSlotFlags(slot, newFlags);
    }
    return res;
}

bool SnapStateTable::reassignDesktop(QStringView windowId, int virtualDesktop)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return false;
    }
    const uint16_t oldFlags = m_flags[slot];
    if ((oldFlags & FlagHasZones) == 0) {
        return false;
    }
    const int currentDesktop = (oldFlags & FlagHasDesktop) != 0 ? m_desktops[slot] : 0;
    if (currentDesktop == virtualDesktop) {
        return false;
    }
    m_desktops[slot] = virtualDesktop;
    setSlotFlags(slot, static_cast<uint16_t>(oldFlags | FlagHasDesktop));
    return true;
}

bool SnapStateTable::remapDesktops(const PhosphorEngine::DesktopRemap& remap)
{
    bool changed = false;
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasDesktop) == 0) {
            continue;
        }
        const int next = remap.map(m_desktops[slot]);
        if (next != m_desktops[slot]) {
            m_desktops[slot] = next;
            changed = true;
        }
    }
    return changed;
}

bool SnapStateTable::setFloating(const QString& windowId, bool floating)
{
    if (floating) {
        const size_t hash = qHash(QStringView(windowId));
        const uint32_t slot = findOrCreateSlot(windowId, hash);
        const uint16_t oldFlags = m_flags[slot];
        if ((oldFlags & FlagFloating) != 0) {
            if ((oldFlags & FlagFrozenFloat) != 0) {
                setSlotFlags(slot, static_cast<uint16_t>(oldFlags & ~FlagFrozenFloat));
            }
            return false;
        }
        if (m_lastSnappedFocus.index == slot) {
            m_lastSnappedFocus = {};
        }
        setSlotFlags(slot, static_cast<uint16_t>((oldFlags & ~FlagFrozenFloat) | FlagFloating));
        return true;
    }

    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagFloating) == 0) {
        return false;
    }
    if (m_lastFloatingFocus.index == slot) {
        m_lastFloatingFocus = {};
    }
    setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] & ~FlagFloating));
    return true;
}

SnapStateTable::SetFloatingOnScreenResult
SnapStateTable::setFloatingOnScreen(const QString& windowId, const QString& screenId, int virtualDesktop)
{
    SetFloatingOnScreenResult res;
    if (windowId.isEmpty() || screenId.isEmpty()) {
        return res;
    }
    const size_t hash = qHash(QStringView(windowId));
    const uint32_t slot = findOrCreateSlot(windowId, hash);
    const uint16_t oldFlags = m_flags[slot];
    uint16_t newFlags = static_cast<uint16_t>(oldFlags & ~FlagFrozenFloat);

    if ((oldFlags & FlagFloating) == 0) {
        newFlags = static_cast<uint16_t>(newFlags | FlagFloating);
        if (m_lastSnappedFocus.index == slot) {
            m_lastSnappedFocus = {};
        }
        res.floatingChanged = true;
        res.changed = true;
    }
    if ((oldFlags & FlagHasScreen) == 0 || m_screens[slot] != screenId) {
        m_screens[slot] = screenId;
        newFlags = static_cast<uint16_t>(newFlags | FlagHasScreen);
        res.screenChanged = true;
        res.changed = true;
    }
    if ((oldFlags & FlagHasDesktop) == 0 || m_desktops[slot] != virtualDesktop) {
        m_desktops[slot] = virtualDesktop;
        newFlags = static_cast<uint16_t>(newFlags | FlagHasDesktop);
        res.desktopChanged = true;
        res.changed = true;
    }
    if (newFlags != oldFlags) {
        setSlotFlags(slot, newFlags);
    }
    return res;
}

bool SnapStateTable::isMinimizeFloat(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    return slot != SnapWindowHandle::InvalidIndex && (m_flags[slot] & FlagMinimizeFloat) != 0;
}

void SnapStateTable::setMinimizeFloat(QStringView windowId, bool isMinimizeFloat)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return;
    }
    const uint16_t cleared = static_cast<uint16_t>(m_flags[slot] & ~FlagMinimizeFloat);
    setSlotFlags(slot, isMinimizeFloat ? static_cast<uint16_t>(cleared | FlagMinimizeFloat) : cleared);
}

bool SnapStateTable::isUserFloat(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    return slot != SnapWindowHandle::InvalidIndex && (m_flags[slot] & FlagUserFloat) != 0;
}

bool SnapStateTable::setUserFloat(QStringView windowId, bool isUserFloat)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagFloating) == 0
        || ((m_flags[slot] & FlagUserFloat) != 0) == isUserFloat) {
        return false;
    }
    setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] ^ FlagUserFloat));
    return true;
}

bool SnapStateTable::isFrozenFloat(QStringView windowId) const noexcept
{
    const uint32_t slot = findSlot(windowId);
    return slot != SnapWindowHandle::InvalidIndex && (m_flags[slot] & FlagFrozenFloat) != 0;
}

void SnapStateTable::setFrozenFloat(QStringView windowId, bool isFrozenFloat)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagFloating) == 0
        || ((m_flags[slot] & FlagFrozenFloat) != 0) == isFrozenFloat) {
        return;
    }
    setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] ^ FlagFrozenFloat));
}

bool SnapStateTable::clearPreFloatZone(QStringView windowId)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return false;
    }
    const uint16_t oldFlags = m_flags[slot];
    if ((oldFlags & (FlagHasPreFloatZones | FlagHasPreFloatScreen)) == 0) {
        return false;
    }
    m_preFloatZones[slot].clear();
    m_preFloatScreens[slot].clear();
    setSlotFlags(slot, static_cast<uint16_t>(oldFlags & ~(FlagHasPreFloatZones | FlagHasPreFloatScreen)));
    return true;
}

bool SnapStateTable::addPreFloatZone(const QString& windowId, const QStringList& zoneIds)
{
    const size_t hash = qHash(QStringView(windowId));
    const uint32_t existing = findSlot(windowId, hash);
    if (existing == SnapWindowHandle::InvalidIndex) {
        if (zoneIds.isEmpty()) {
            return false;
        }
        const uint32_t slot = findOrCreateSlot(windowId, hash);
        m_preFloatZones[slot] = zoneIds;
        setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] | FlagHasPreFloatZones));
        return true;
    }
    const uint16_t oldFlags = m_flags[existing];
    const QStringList& current = (oldFlags & FlagHasPreFloatZones) != 0 ? m_preFloatZones[existing] : emptyStringList();
    if (current == zoneIds) {
        return false;
    }
    m_preFloatZones[existing] = zoneIds;
    setSlotFlags(existing, static_cast<uint16_t>(oldFlags | FlagHasPreFloatZones));
    return true;
}

bool SnapStateTable::addPreFloatScreen(const QString& windowId, const QString& screenId)
{
    const size_t hash = qHash(QStringView(windowId));
    const uint32_t existing = findSlot(windowId, hash);
    if (existing == SnapWindowHandle::InvalidIndex) {
        if (screenId.isEmpty()) {
            return false;
        }
        const uint32_t slot = findOrCreateSlot(windowId, hash);
        m_preFloatScreens[slot] = screenId;
        setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] | FlagHasPreFloatScreen));
        return true;
    }
    const uint16_t oldFlags = m_flags[existing];
    const QStringView current =
        (oldFlags & FlagHasPreFloatScreen) != 0 ? QStringView(m_preFloatScreens[existing]) : QStringView{};
    if (current == QStringView(screenId)) {
        return false;
    }
    m_preFloatScreens[existing] = screenId;
    setSlotFlags(existing, static_cast<uint16_t>(oldFlags | FlagHasPreFloatScreen));
    return true;
}

bool SnapStateTable::markAsAutoSnapped(const QString& windowId)
{
    const size_t hash = qHash(QStringView(windowId));
    const uint32_t slot = findOrCreateSlot(windowId, hash);
    const uint16_t oldFlags = m_flags[slot];
    if ((oldFlags & FlagAutoSnapped) != 0) {
        return false;
    }
    setSlotFlags(slot, static_cast<uint16_t>(oldFlags | FlagAutoSnapped));
    return true;
}

bool SnapStateTable::clearAutoSnapped(QStringView windowId)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex || (m_flags[slot] & FlagAutoSnapped) == 0) {
        return false;
    }
    setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] & ~FlagAutoSnapped));
    return true;
}

bool SnapStateTable::removeWindowData(QStringView windowId)
{
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return false;
    }
    setSlotFlags(slot, FlagNone);
    return true;
}

SnapStateTable::MigrateResult SnapStateTable::migrateWindowTo(SnapStateTable& target, QStringView windowId,
                                                              const QString& newScreenId,
                                                              const QString& targetFallbackScreen)
{
    MigrateResult res;
    if (&target == this) {
        return res;
    }
    const size_t hash = qHash(windowId);
    const uint32_t srcSlot = findSlot(windowId, hash);
    if (srcSlot == SnapWindowHandle::InvalidIndex) {
        return res;
    }
    const uint16_t srcFlags = m_flags[srcSlot];
    if (srcFlags == FlagNone) {
        return res;
    }

    const uint32_t dstSlot = target.findOrCreateSlot(m_windowIds[srcSlot], hash);
    const uint16_t dstOldFlags = target.m_flags[dstSlot];
    uint16_t dstNewFlags = dstOldFlags;

    if ((srcFlags & FlagHasZones) != 0) {
        // Keep the target's existing zone when present because multi-desktop
        // windows hold an independent placement per store.
        if ((dstOldFlags & FlagHasZones) == 0) {
            target.m_zones[dstSlot] = std::move(m_zones[srcSlot]);
            target.m_primaryZoneHashes[dstSlot] = m_primaryZoneHashes[srcSlot];
            dstNewFlags = static_cast<uint16_t>(dstNewFlags | FlagHasZones);
            res.dstAffectedFlags = static_cast<uint16_t>(res.dstAffectedFlags | FlagHasZones);
        }
        res.srcAffectedFlags = static_cast<uint16_t>(res.srcAffectedFlags | FlagHasZones);
        res.moved = true;
    }
    if ((srcFlags & FlagHasScreen) != 0) {
        target.m_screens[dstSlot] = newScreenId.isEmpty() ? targetFallbackScreen : newScreenId;
        dstNewFlags = static_cast<uint16_t>(dstNewFlags | FlagHasScreen);
        res.srcAffectedFlags = static_cast<uint16_t>(res.srcAffectedFlags | FlagHasScreen);
        res.dstAffectedFlags = static_cast<uint16_t>(res.dstAffectedFlags | FlagHasScreen);
        res.moved = true;
    }
    if ((srcFlags & FlagHasDesktop) != 0) {
        target.m_desktops[dstSlot] = m_desktops[srcSlot];
        dstNewFlags = static_cast<uint16_t>(dstNewFlags | FlagHasDesktop);
        res.srcAffectedFlags = static_cast<uint16_t>(res.srcAffectedFlags | FlagHasDesktop);
        res.dstAffectedFlags = static_cast<uint16_t>(res.dstAffectedFlags | FlagHasDesktop);
        res.moved = true;
    }
    if ((srcFlags & FlagFloating) != 0) {
        // A float of the user on either side stays one.
        const bool isMinimizeFloat = (srcFlags & FlagMinimizeFloat) != 0
            && ((dstOldFlags & FlagFloating) == 0 || (dstOldFlags & FlagMinimizeFloat) != 0);
        const bool isFrozenFloat = (srcFlags & FlagFrozenFloat) != 0
            && ((dstOldFlags & FlagFloating) == 0 || (dstOldFlags & FlagFrozenFloat) != 0);
        dstNewFlags =
            static_cast<uint16_t>((dstNewFlags & ~(FlagMinimizeFloat | FlagFrozenFloat)) | FlagFloating
                                  | (isMinimizeFloat ? FlagMinimizeFloat : FlagNone)
                                  | (isFrozenFloat ? FlagFrozenFloat : FlagNone) | (srcFlags & FlagUserFloat));
        res.moved = true;
    }
    if ((srcFlags & FlagHasPreFloatZones) != 0) {
        target.m_preFloatZones[dstSlot] = std::move(m_preFloatZones[srcSlot]);
        dstNewFlags = static_cast<uint16_t>(dstNewFlags | FlagHasPreFloatZones);
        res.srcAffectedFlags = static_cast<uint16_t>(res.srcAffectedFlags | FlagHasPreFloatZones);
        res.dstAffectedFlags = static_cast<uint16_t>(res.dstAffectedFlags | FlagHasPreFloatZones);
        res.moved = true;
    }
    if ((srcFlags & FlagHasPreFloatScreen) != 0) {
        target.m_preFloatScreens[dstSlot] = std::move(m_preFloatScreens[srcSlot]);
        dstNewFlags = static_cast<uint16_t>(dstNewFlags | FlagHasPreFloatScreen);
        res.srcAffectedFlags = static_cast<uint16_t>(res.srcAffectedFlags | FlagHasPreFloatScreen);
        res.dstAffectedFlags = static_cast<uint16_t>(res.dstAffectedFlags | FlagHasPreFloatScreen);
        res.moved = true;
    }
    if ((srcFlags & FlagAutoSnapped) != 0) {
        dstNewFlags = static_cast<uint16_t>(dstNewFlags | FlagAutoSnapped);
        res.moved = true;
    }

    target.setSlotFlags(dstSlot, dstNewFlags);
    setSlotFlags(srcSlot, FlagNone);
    return res;
}

int SnapStateTable::pruneNotIn(const QSet<QString>& aliveWindowIds)
{
    int pruned = 0;
    // Reverse iteration keeps every unvisited index below i - 1 intact when
    // releaseSlot() swap-and-pops m_activeSlots[i - 1] with back().
    for (size_t i = m_activeSlots.size(); i > 0; --i) {
        const uint32_t slot = m_activeSlots[i - 1];
        if (!aliveWindowIds.contains(m_windowIds[slot])) {
            setSlotFlags(slot, FlagNone);
            ++pruned;
        }
    }
    return pruned;
}

int SnapStateTable::clearAllWindowData()
{
    const int cleared = static_cast<int>(m_activeSlots.size());
    if (cleared == 0) {
        return 0;
    }
    for (const uint32_t slot : m_activeSlots) {
        m_generations[slot] = bumpGeneration(m_generations[slot]);
        m_flags[slot] = FlagNone;
        m_desktops[slot] = 0;
        m_idHashes[slot] = 0;
        m_primaryZoneHashes[slot] = 0;
        m_activePos[slot] = SnapWindowHandle::InvalidIndex;
        m_windowIds[slot].clear();
        m_zones[slot].clear();
        m_screens[slot].clear();
        m_preFloatZones[slot].clear();
        m_preFloatScreens[slot].clear();
        m_freeSlots.push_back(slot);
    }
    m_activeSlots.clear();
    std::fill(m_buckets.begin(), m_buckets.end(), EmptyBucket);
    m_bucketOccupied = 0;
    m_managedCount = 0;
    m_snappedCount = 0;
    m_floatingCount = 0;
    m_screenCount = 0;
    m_desktopCount = 0;
    m_preFloatZonesCount = 0;
    m_preFloatScreenCount = 0;
    m_lastSnappedFocus = {};
    m_lastFloatingFocus = {};
    return cleared;
}

// ── Focus memory ─────────────────────────────────────────────────────────────

void SnapStateTable::noteFocused(QStringView windowId)
{
    if (windowId.isEmpty()) {
        return;
    }
    const uint32_t slot = findSlot(windowId);
    if (slot == SnapWindowHandle::InvalidIndex) {
        return;
    }
    const uint16_t f = m_flags[slot];
    if ((f & FlagFloating) != 0) {
        m_lastFloatingFocus = SnapWindowHandle{slot, m_generations[slot]};
    } else if ((f & FlagHasZones) != 0) {
        m_lastSnappedFocus = SnapWindowHandle{slot, m_generations[slot]};
    }
}

QString SnapStateTable::lastSnappedFocus() const
{
    if (!isValidHandle(m_lastSnappedFocus)) {
        return {};
    }
    return m_windowIds[m_lastSnappedFocus.index];
}

QString SnapStateTable::lastFloatingFocus() const
{
    if (!isValidHandle(m_lastFloatingFocus)) {
        return {};
    }
    return m_windowIds[m_lastFloatingFocus.index];
}

// ── Compatibility view export and bulk replacement ───────────────────────────

void SnapStateTable::exportZoneAssignments(QHash<QString, QStringList>& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_snappedCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasZones) != 0) {
            out.insert(m_windowIds[slot], m_zones[slot]);
        }
    }
}

void SnapStateTable::exportScreenAssignments(QHash<QString, QString>& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_screenCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasScreen) != 0) {
            out.insert(m_windowIds[slot], m_screens[slot]);
        }
    }
}

void SnapStateTable::exportDesktopAssignments(QHash<QString, int>& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_desktopCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasDesktop) != 0) {
            out.insert(m_windowIds[slot], m_desktops[slot]);
        }
    }
}

void SnapStateTable::exportPreFloatZoneAssignments(QHash<QString, QStringList>& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_preFloatZonesCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasPreFloatZones) != 0) {
            out.insert(m_windowIds[slot], m_preFloatZones[slot]);
        }
    }
}

void SnapStateTable::exportPreFloatScreenAssignments(QHash<QString, QString>& out) const
{
    out.clear();
    out.reserve(static_cast<qsizetype>(m_preFloatScreenCount));
    for (const uint32_t slot : m_activeSlots) {
        if ((m_flags[slot] & FlagHasPreFloatScreen) != 0) {
            out.insert(m_windowIds[slot], m_preFloatScreens[slot]);
        }
    }
}

bool SnapStateTable::replaceScreenAssignments(const QHash<QString, QString>& screens)
{
    if (m_screenCount == static_cast<uint32_t>(screens.size())) {
        bool equal = true;
        for (const uint32_t slot : m_activeSlots) {
            if ((m_flags[slot] & FlagHasScreen) == 0) {
                continue;
            }
            const auto it = screens.constFind(m_windowIds[slot]);
            if (it == screens.constEnd() || it.value() != m_screens[slot]) {
                equal = false;
                break;
            }
        }
        if (equal) {
            return false;
        }
    }

    for (size_t i = m_activeSlots.size(); i > 0; --i) {
        const uint32_t slot = m_activeSlots[i - 1];
        if ((m_flags[slot] & FlagHasScreen) == 0) {
            continue;
        }
        if (!screens.contains(m_windowIds[slot])) {
            m_screens[slot].clear();
            setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] & ~FlagHasScreen));
        }
    }
    for (auto it = screens.constBegin(); it != screens.constEnd(); ++it) {
        const size_t hash = qHash(QStringView(it.key()));
        const uint32_t slot = findOrCreateSlot(it.key(), hash);
        m_screens[slot] = it.value();
        setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] | FlagHasScreen));
    }
    return true;
}

bool SnapStateTable::replacePreFloatScreenAssignments(const QHash<QString, QString>& screens)
{
    if (m_preFloatScreenCount == static_cast<uint32_t>(screens.size())) {
        bool equal = true;
        for (const uint32_t slot : m_activeSlots) {
            if ((m_flags[slot] & FlagHasPreFloatScreen) == 0) {
                continue;
            }
            const auto it = screens.constFind(m_windowIds[slot]);
            if (it == screens.constEnd() || it.value() != m_preFloatScreens[slot]) {
                equal = false;
                break;
            }
        }
        if (equal) {
            return false;
        }
    }

    for (size_t i = m_activeSlots.size(); i > 0; --i) {
        const uint32_t slot = m_activeSlots[i - 1];
        if ((m_flags[slot] & FlagHasPreFloatScreen) == 0) {
            continue;
        }
        if (!screens.contains(m_windowIds[slot])) {
            m_preFloatScreens[slot].clear();
            setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] & ~FlagHasPreFloatScreen));
        }
    }
    for (auto it = screens.constBegin(); it != screens.constEnd(); ++it) {
        const size_t hash = qHash(QStringView(it.key()));
        const uint32_t slot = findOrCreateSlot(it.key(), hash);
        m_preFloatScreens[slot] = it.value();
        setSlotFlags(slot, static_cast<uint16_t>(m_flags[slot] | FlagHasPreFloatScreen));
    }
    return true;
}

// ── Internal slot map and open-addressed hash table ──────────────────────────

uint32_t SnapStateTable::findSlot(QStringView windowId, size_t hash) const noexcept
{
    const size_t bucketCount = m_buckets.size();
    if (bucketCount == 0 || m_activeSlots.empty()) {
        return SnapWindowHandle::InvalidIndex;
    }
    const size_t mask = bucketCount - 1u;
    size_t pos = hash & mask;
    for (;;) {
        const uint32_t entry = m_buckets[pos];
        if (entry == EmptyBucket) {
            return SnapWindowHandle::InvalidIndex;
        }
        if (entry != TombstoneBucket && m_idHashes[entry] == hash && QStringView(m_windowIds[entry]) == windowId) {
            return entry;
        }
        pos = (pos + 1u) & mask;
    }
}

uint32_t SnapStateTable::findSlot(QStringView windowId) const noexcept
{
    if (m_activeSlots.empty()) {
        return SnapWindowHandle::InvalidIndex;
    }
    return findSlot(windowId, qHash(windowId));
}

uint32_t SnapStateTable::findOrCreateSlot(const QString& windowId, size_t hash)
{
    const uint32_t existing = findSlot(windowId, hash);
    if (existing != SnapWindowHandle::InvalidIndex) {
        return existing;
    }

    ensureBucketCapacity(m_bucketOccupied + 1u);

    uint32_t slot = 0;
    if (!m_freeSlots.empty()) {
        slot = m_freeSlots.back();
        m_freeSlots.pop_back();
    } else {
        slot = static_cast<uint32_t>(m_generations.size());
        m_generations.push_back(1u);
        m_flags.push_back(FlagNone);
        m_desktops.push_back(0);
        m_idHashes.push_back(0);
        m_primaryZoneHashes.push_back(0);
        m_activePos.push_back(SnapWindowHandle::InvalidIndex);
        m_windowIds.emplace_back();
        m_zones.emplace_back();
        m_screens.emplace_back();
        m_preFloatZones.emplace_back();
        m_preFloatScreens.emplace_back();
    }

    m_windowIds[slot] = windowId;
    m_idHashes[slot] = hash;
    m_flags[slot] = FlagNone;
    m_desktops[slot] = 0;
    m_primaryZoneHashes[slot] = 0;

    m_activePos[slot] = static_cast<uint32_t>(m_activeSlots.size());
    m_activeSlots.push_back(slot);

    insertBucketEntry(slot, hash);
    return slot;
}

void SnapStateTable::setSlotFlags(uint32_t slot, uint16_t newFlags)
{
    if ((newFlags & FlagFloating) == 0) {
        newFlags = static_cast<uint16_t>(newFlags & ~(FlagMinimizeFloat | FlagUserFloat | FlagFrozenFloat));
    }
    const uint16_t oldFlags = m_flags[slot];
    if (oldFlags == newFlags) {
        if (newFlags == FlagNone) {
            releaseSlot(slot);
        }
        return;
    }

    const bool oldManaged = (oldFlags & FlagManagedMask) != 0;
    const bool newManaged = (newFlags & FlagManagedMask) != 0;
    if (oldManaged != newManaged) {
        m_managedCount = newManaged ? (m_managedCount + 1u) : (m_managedCount - 1u);
    }

    const uint16_t diff = static_cast<uint16_t>(oldFlags ^ newFlags);
    if ((diff & FlagHasZones) != 0) {
        m_snappedCount = (newFlags & FlagHasZones) != 0 ? (m_snappedCount + 1u) : (m_snappedCount - 1u);
    }
    if ((diff & FlagFloating) != 0) {
        m_floatingCount = (newFlags & FlagFloating) != 0 ? (m_floatingCount + 1u) : (m_floatingCount - 1u);
    }
    if ((diff & FlagHasScreen) != 0) {
        m_screenCount = (newFlags & FlagHasScreen) != 0 ? (m_screenCount + 1u) : (m_screenCount - 1u);
    }
    if ((diff & FlagHasDesktop) != 0) {
        m_desktopCount = (newFlags & FlagHasDesktop) != 0 ? (m_desktopCount + 1u) : (m_desktopCount - 1u);
    }
    if ((diff & FlagHasPreFloatZones) != 0) {
        m_preFloatZonesCount =
            (newFlags & FlagHasPreFloatZones) != 0 ? (m_preFloatZonesCount + 1u) : (m_preFloatZonesCount - 1u);
    }
    if ((diff & FlagHasPreFloatScreen) != 0) {
        m_preFloatScreenCount =
            (newFlags & FlagHasPreFloatScreen) != 0 ? (m_preFloatScreenCount + 1u) : (m_preFloatScreenCount - 1u);
    }

    m_flags[slot] = newFlags;
    if (newFlags == FlagNone) {
        releaseSlot(slot);
    }
}

void SnapStateTable::releaseSlot(uint32_t slot)
{
    eraseBucketEntry(slot, m_idHashes[slot]);

    const uint32_t pos = m_activePos[slot];
    const uint32_t lastSlot = m_activeSlots.back();
    m_activeSlots[pos] = lastSlot;
    m_activePos[lastSlot] = pos;
    m_activeSlots.pop_back();
    m_activePos[slot] = SnapWindowHandle::InvalidIndex;

    if (m_lastSnappedFocus.index == slot) {
        m_lastSnappedFocus = {};
    }
    if (m_lastFloatingFocus.index == slot) {
        m_lastFloatingFocus = {};
    }

    m_generations[slot] = bumpGeneration(m_generations[slot]);
    m_flags[slot] = FlagNone;
    m_desktops[slot] = 0;
    m_idHashes[slot] = 0;
    m_primaryZoneHashes[slot] = 0;
    m_windowIds[slot].clear();
    m_zones[slot].clear();
    m_screens[slot].clear();
    m_preFloatZones[slot].clear();
    m_preFloatScreens[slot].clear();
    m_freeSlots.push_back(slot);

    if (m_activeSlots.empty() && m_bucketOccupied > 0u) {
        std::fill(m_buckets.begin(), m_buckets.end(), EmptyBucket);
        m_bucketOccupied = 0;
    }
}

void SnapStateTable::ensureBucketCapacity(size_t requiredEntries)
{
    if (m_buckets.empty()) {
        rehashBuckets(kMinBuckets);
        return;
    }
    if (requiredEntries * 10u <= m_buckets.size() * 7u) {
        return;
    }
    // Rehash in place when tombstones inflated occupancy while live slots remain below 60% load.
    const size_t targetSize =
        ((m_activeSlots.size() + 1u) * 10u <= m_buckets.size() * 6u) ? m_buckets.size() : (m_buckets.size() * 2u);
    rehashBuckets(nextPowerOfTwo(targetSize));
}

void SnapStateTable::rehashBuckets(size_t newBucketCount)
{
    m_buckets.assign(newBucketCount, EmptyBucket);
    m_bucketOccupied = 0;
    const size_t mask = newBucketCount - 1u;
    for (const uint32_t slot : m_activeSlots) {
        size_t pos = m_idHashes[slot] & mask;
        while (m_buckets[pos] != EmptyBucket) {
            pos = (pos + 1u) & mask;
        }
        m_buckets[pos] = slot;
        ++m_bucketOccupied;
    }
}

void SnapStateTable::insertBucketEntry(uint32_t slot, size_t hash)
{
    const size_t mask = m_buckets.size() - 1u;
    size_t pos = hash & mask;
    size_t firstTombstone = m_buckets.size();
    for (;;) {
        const uint32_t entry = m_buckets[pos];
        if (entry == EmptyBucket) {
            if (firstTombstone < m_buckets.size()) {
                m_buckets[firstTombstone] = slot;
            } else {
                m_buckets[pos] = slot;
                ++m_bucketOccupied;
            }
            return;
        }
        if (entry == TombstoneBucket && firstTombstone == m_buckets.size()) {
            firstTombstone = pos;
        }
        pos = (pos + 1u) & mask;
    }
}

void SnapStateTable::eraseBucketEntry(uint32_t slot, size_t hash)
{
    const size_t bucketCount = m_buckets.size();
    if (bucketCount == 0) {
        return;
    }
    const size_t mask = bucketCount - 1u;
    size_t pos = hash & mask;
    for (;;) {
        const uint32_t entry = m_buckets[pos];
        if (entry == EmptyBucket) {
            return;
        }
        if (entry == slot) {
            m_buckets[pos] = TombstoneBucket;
            return;
        }
        pos = (pos + 1u) & mask;
    }
}

} // namespace PhosphorSnapEngine
