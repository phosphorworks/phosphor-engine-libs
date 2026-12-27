// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/WindowEligibility.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/GeometryUtils.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>

#include <QSet>

#include <algorithm>

namespace PhosphorEngineRuntime {

// ═══════════════════════════════════════════════════════════════════════════════
// Snap-mode navigation D-Bus slots: the focused-window verbs, gated as the
// keyboard twin gates them (focusedVerbPermitted), then forwarded to SnapEngine.
// ═══════════════════════════════════════════════════════════════════════════════

void SnapService::moveWindowToAdjacentZone(const QString& direction)
{
    if (focusedVerbPermitted(QString(), true)) {
        m_engine->moveFocusedInDirection(direction, NavigationContext{});
    }
}

void SnapService::focusAdjacentZone(const QString& direction)
{
    if (focusedVerbPermitted(QString(), false)) {
        m_engine->focusInDirection(direction, NavigationContext{});
    }
}

void SnapService::pushToEmptyZone(const QString& screenId)
{
    if (screenId.isEmpty()) {
        if (focusedVerbPermitted(QString(), true)) {
            m_engine->pushFocusedToEmptyZone(NavigationContext{});
        }
        return;
    }
    // A named screen is the target: its first empty zone, through the bus
    // snap gate (F362).
    if (!m_adaptor || !m_adaptor->service()) {
        return;
    }
    const QString windowId = m_adaptor->lastActiveWindowId();
    if (windowId.isEmpty()) {
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("push"), QStringLiteral("no_window"), QString(),
                                             QString(), screenId);
        return;
    }
    // The gates refuse silently with a log line, ahead of any outcome the OSD
    // reports (l13_refusal_feedback): an unknown screen, or one snapping may
    // not place on.
    const QString screen = m_adaptor->resolveBusScreen(screenId, windowId);
    if (screen.isEmpty()) {
        qCInfo(lcDbusWindow) << "Bus push of" << windowId << "refused: unknown screen" << screenId;
        return;
    }
    if (!m_engine || m_adaptor->isInteractiveDragWindow(windowId) || !m_engine->isActiveOnScreen(screen)
        || !snapPermittedForContext(windowId, screen, 0)) {
        qCInfo(lcDbusWindow) << "Bus push of" << windowId << "refused: snapping does not place it on" << screen;
        return;
    }
    const QString emptyZone = m_adaptor->service()->findEmptyZone(screen);
    if (emptyZone.isEmpty()) {
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("push"), QStringLiteral("no_empty_zone"), QString(),
                                             QString(), screen);
        return;
    }
    moveWindowToZoneOnScreen(windowId, emptyZone, screen);
}

void SnapService::restoreWindowSize()
{
    if (focusedVerbPermitted(QString(), true)) {
        m_engine->restoreFocusedWindow(NavigationContext{});
    }
}

void SnapService::swapWindowWithAdjacentZone(const QString& direction)
{
    if (focusedVerbPermitted(QString(), true)) {
        m_engine->swapFocusedInDirection(direction, NavigationContext{});
    }
}

void SnapService::snapToZoneByNumber(int zoneNumber, const QString& screenId)
{
    if (screenId.isEmpty()) {
        // Like the shortcut: the focused window's own screen when it is
        // snapped, else the cursor's, else the last active one.
        if (focusedVerbPermitted(QString(), true)) {
            m_engine->moveFocusedToPosition(zoneNumber, NavigationContext{});
        }
        return;
    }
    // A named screen is the target, which the shell's placement map names
    // (F362), and its layout may have more than nine zones (F85).
    if (!m_adaptor) {
        return;
    }
    const QString windowId = m_adaptor->lastActiveWindowId();
    if (windowId.isEmpty()) {
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("snap"), QStringLiteral("no_window"), QString(),
                                             QString(), screenId);
        return;
    }
    moveWindowToZoneNumberOnScreen(windowId, zoneNumber, screenId);
}

void SnapService::rotateWindowsInLayout(bool clockwise, const QString& screenId)
{
    if (!m_engine || !m_adaptor) {
        return;
    }
    // A named screen must be one the daemon knows; the engine refuses one
    // snapping does not run (F367).
    const QString screen = screenId.isEmpty() ? QString() : m_adaptor->resolveBusScreen(screenId);
    if (!screenId.isEmpty() && screen.isEmpty()) {
        qCInfo(lcDbusWindow) << "Bus rotate refused: unknown screen" << screenId;
        return;
    }
    m_engine->rotateWindowsInLayout(clockwise, screen);
}

void SnapService::cycleWindowsInZone(bool forward)
{
    if (focusedVerbPermitted(QString(), false)) {
        m_engine->cycleFocus(forward, NavigationContext{});
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// Batch helper for every method here that commits pre-built
// ZoneAssignmentEntry vectors: the engine's own batches (applyEngineResnap),
// reapplySnapZones, layOutAfterTiling, resnapCurrentAssignments,
// resnapFromAutotileOrder, resnapForVirtualScreenReconfigure and
// handleBatchedResnap. Thin wrapper over SnapEngine::applyBatchAssignments. The
// engine commits at once, and every one of these emissions goes through the
// announce sequencer (emitPlacementBatch), so they reach the effect in commit
// order and behind any screens announce queued before them (#1151).
// ═══════════════════════════════════════════════════════════════════════════════
bool SnapService::commitBatch(const QVector<ZoneAssignmentEntry>& entries, const QString& action)
{
    if (!m_engine || !m_adaptor) {
        return false;
    }

    WindowTracker* const wta = m_adaptor;
    PhosphorProtocol::WindowGeometryList geometries =
        m_engine->applyBatchAssignments(entries, SnapIntent::UserInitiated, [wta]() -> QString {
            const QString cursor = wta->lastCursorScreenName();
            return cursor.isEmpty() ? wta->lastActiveScreenName() : cursor;
        });

    const bool isPlaced = !geometries.isEmpty();
    if (isPlaced) {
        emitPlacementBatch(std::move(geometries), action);
    }
    // A batch gives a minimized window its zone back, for example when its desktop snaps again.
    QStringList screenIds;
    for (const ZoneAssignmentEntry& entry : entries) {
        if (!screenIds.contains(entry.targetScreenId)) {
            screenIds.append(entry.targetScreenId);
        }
    }
    suspendMinimized(screenIds);
    return isPlaced;
}

void SnapService::restateBatch(const QVector<ZoneAssignmentEntry>& entries, const QString& action)
{
    if (m_adaptor) {
        m_adaptor->placeWithoutUser([&] {
            commitBatch(entries, action);
        });
    }
}

/// A batch whose every entry re-states a placement (the desktop carry, the
/// re-apply on a switch) is relayed as "restate": no Snap Assist (F461).
void SnapService::commitResnapBatch(const QVector<ZoneAssignmentEntry>& entries)
{
    const bool restatement = !entries.isEmpty() && std::all_of(entries.cbegin(), entries.cend(), [](const auto& e) {
        return e.restatement;
    });
    commitBatch(entries, restatement ? QStringLiteral("restate") : QStringLiteral("resnap"));
}

void SnapService::suspendMinimized(const QStringList& screenIds)
{
    if (m_adaptor) {
        m_adaptor->suspendMinimizedInView(screenIds);
    }
}

QStringList SnapService::resolveSnapModeScreensForResnap(const QString& screenFilter) const
{
    if (!m_adaptor) {
        return {};
    }
    return m_adaptor->resolveSnapModeScreensForResnap(screenFilter);
}

void SnapService::resnapToNewLayout()
{
    if (m_engine) {
        m_engine->resnapToNewLayout();
    }
}

void SnapService::resnapCurrentAssignments(const QString& screenFilter)
{
    if (!m_engine || !m_adaptor) {
        return;
    }
    // Only screens snapping runs, switched on and not disabled in the context
    // in view (resolveSnapModeScreensForResnap). A physical filter keeps its
    // whole monitor.
    QString scope;
    if (!screenFilter.isEmpty()) {
        const QString resolved = m_adaptor->resolveBusScreen(screenFilter);
        if (resolved.isEmpty()) {
            qCInfo(lcDbusWindow) << "Bus resnap refused: unknown screen" << screenFilter;
            return;
        }
        scope = PhosphorIdentity::VirtualScreenId::isVirtual(screenFilter)
            ? resolved
            : PhosphorIdentity::VirtualScreenId::extractPhysicalId(resolved);
    }
    QVector<ZoneAssignmentEntry> entries;
    for (const QString& screenId : resolveSnapModeScreensForResnap(scope)) {
        if (m_engine->isActiveOnScreen(screenId)) {
            entries.append(m_engine->calculateResnapFromCurrentAssignments(screenId));
        }
    }
    if (entries.isEmpty()) {
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("resnap"), QStringLiteral("no_windows_to_resnap"),
                                             QString(), QString(),
                                             scope.isEmpty() ? m_adaptor->lastActiveScreenName() : scope);
        return;
    }
    restateBatch(entries, QStringLiteral("resnap"));
}

void SnapService::reapplySnapZones(const QStringList& screens)
{
    if (!m_engine) {
        return;
    }
    QVector<ZoneAssignmentEntry> entries;
    for (const QString& screenId : resolveSnapModeScreensForResnap(QString())) {
        if (screens.isEmpty() || screens.contains(screenId)) {
            entries.append(m_engine->calculateResnapFromCurrentAssignments(screenId));
        }
    }
    for (ZoneAssignmentEntry& entry : entries) {
        entry.restatement = true;
    }
    restateBatch(entries, QStringLiteral("restate"));
}

QSet<QString> SnapService::layOutAfterTiling(const QSet<QString>& screens, const QHash<QString, int>& zonePositions,
                                             const LayoutLookup& layoutFor,
                                             const QList<PhosphorEngine::PlacementStateKey>& hidden,
                                             const QHash<QString, QRect>* stated)
{
    if (!m_engine || !m_adaptor || !m_adaptor->service()) {
        return {};
    }
    const PhosphorPlacement::WindowTrackingService* const windows = m_adaptor->service();
    QVector<ZoneAssignmentEntry> entries;
    QSet<QString> laidOut;
    const auto layOut = [&](const QString& screenId, ZoneAssignmentEntry entry) {
        const PhosphorZones::Layout* const layout = layoutFor(screenId, entry.virtualDesktop);
        if (!layout || layout->zoneCount() == 0) {
            return;
        }
        const QStringList held = entry.targetZoneIds.isEmpty() ? QStringList{entry.targetZoneId} : entry.targetZoneIds;
        const bool holdsOne = std::any_of(held.cbegin(), held.cend(), [layout](const QString& zoneId) {
            return PhosphorZones::LayoutUtils::layoutHoldsZones(layout, {zoneId});
        });
        if (!holdsOne) {
            const QStringList zones = PhosphorZones::LayoutUtils::sameNumberedZones(held, layout, zonePositions);
            const QRect geometry = zones.isEmpty()
                ? windows->validatedUnmanagedGeometry(entry.windowId, screenId).value_or(QRect())
                : windows->resolveZoneGeometry(zones, screenId);
            if (!geometry.isValid()) {
                return;
            }
            entry.targetZoneId = zones.isEmpty() ? QString(PhosphorEngine::RestoreSentinel) : zones.constFirst();
            entry.targetZoneIds.clear();
            entry.targetGeometry = geometry;
        }
        laidOut.insert(entry.windowId);
        if (holdsOne && stated && stated->value(entry.windowId) == entry.targetGeometry) {
            return;
        }
        // The user did not snap the window: its zone is not the last used one.
        entry.restatement = true;
        entries.append(entry);
    };
    bool changesView = false;
    for (const QString& screenId : resolveSnapModeScreensForResnap(QString())) {
        if (!screens.contains(screenId)) {
            continue;
        }
        for (const ZoneAssignmentEntry& entry : m_engine->calculateResnapFromCurrentAssignments(screenId)) {
            // A switch leaves the windows of the other desktops where they are.
            const bool isInView = windows->isOnDesktop(entry.windowId, m_adaptor->currentDesktopForScreen(screenId));
            const qsizetype before = entries.size();
            if (isInView || !stated) {
                layOut(screenId, entry);
            }
            changesView = changesView || (isInView && !stated && entries.size() > before);
        }
    }
    for (const PhosphorEngine::PlacementStateKey& context : hidden) {
        for (const ZoneAssignmentEntry& entry : m_engine->calculateResnapForContext(context)) {
            if (!laidOut.contains(entry.windowId)
                && !windows->isOnDesktop(entry.windowId, m_adaptor->currentDesktopForScreen(context.screenId))) {
                layOut(context.screenId, entry);
            }
        }
    }
    restateBatch(entries, changesView ? QStringLiteral("resnap") : QStringLiteral("restate"));
    return laidOut;
}

void SnapService::resnapFromAutotileOrder(const QStringList& autotileWindowOrder, const QString& screenId)
{
    qCDebug(lcDbusWindow) << "resnapFromAutotileOrder: count=" << autotileWindowOrder.size() << "screen=" << screenId;

    if (!m_engine || !m_adaptor) {
        return;
    }
    // Only on a known screen snapping runs and the user has not disabled, and
    // only live windows snapping does not leave alone there.
    const QString screen = m_adaptor->resolveBusScreen(screenId);
    if (screen.isEmpty() || !m_engine->isActiveOnScreen(screen) || !snapPermittedForContext(QString(), screen, 0)) {
        qCInfo(lcDbusWindow) << "Bus resnap from autotile order refused on" << screenId;
        return;
    }
    // A caller can name one window twice, by its bare id and by its canonical
    // id. The window takes its first place only, so it gets one zone.
    QStringList order;
    QSet<QString> seen;
    for (const QString& busId : autotileWindowOrder) {
        const QString windowId = busWindowId(busId);
        if (seen.contains(windowId)) {
            continue;
        }
        seen.insert(windowId);
        if (m_adaptor->isRegistryTracked(windowId) && !m_engine->isWindowExcluded(windowId, screen)) {
            order.append(windowId);
        }
    }
    const QVector<ZoneAssignmentEntry> entries = m_engine->calculateResnapEntriesFromAutotileOrder(order, screen);
    if (!entries.isEmpty()) {
        commitBatch(entries, QStringLiteral("resnap"));
    }
}

void SnapService::resnapForVirtualScreenReconfigure(const QString& physicalScreenId)
{
    qCDebug(lcDbusWindow) << "resnapForVirtualScreenReconfigure: physId=" << physicalScreenId;

    if (!m_engine) {
        return;
    }

    const QStringList snapScreens = resolveSnapModeScreensForResnap(physicalScreenId);
    QVector<ZoneAssignmentEntry> entries;
    for (const QString& sid : snapScreens) {
        entries.append(m_engine->calculateResnapFromCurrentAssignments(sid));
    }

    if (entries.isEmpty()) {
        return;
    }

    // Tagged "vs_reconfigure" so the kwin-effect does NOT fire snap-assist
    // continuation — no user-initiated snap happened here, windows are just
    // following their VS's new geometry after a swap/rotate/split edit.
    // Sequenced like the zone restores the same reconfigure flushes first
    // (EngineRuntime::flushPendingSnapZoneRestores), so this newer batch lands after
    // them and not ahead.
    restateBatch(entries, QStringLiteral("vs_reconfigure"));
}

PhosphorProtocol::SnapAllResultList SnapService::calculateSnapAllWindows(const QStringList& busIds,
                                                                         const QString& screenId)
{
    qCDebug(lcDbusWindow) << "calculateSnapAllWindows: count=" << busIds.size() << "screen=" << screenId;
    if (!m_engine) {
        return {};
    }
    QStringList windowIds;
    windowIds.reserve(busIds.size());
    // A window named twice, by its bare id and by its canonical id, gets one
    // zone, at the place of its first name.
    QSet<QString> seen;
    for (const QString& busId : busIds) {
        const QString windowId = busWindowId(busId);
        if (seen.contains(windowId)) {
            continue;
        }
        seen.insert(windowId);
        windowIds.append(windowId);
    }
    const PhosphorProtocol::SnapAllResultList results = m_engine->calculateSnapAllWindows(windowIds, screenId);
    // Each candidate's free frame, while the shadow still holds it: the effect
    // applies the zone geometry only after this reply, and its own pre-snap
    // capture then meets a window already in a zone.
    for (const PhosphorProtocol::SnapAllResultEntry& r : results) {
        m_engine->recordFreeFrameBeforeUserSnap(r.windowId, screenId);
    }
    return results;
}

void SnapService::snapAllWindows(const QString& screenId)
{
    qCDebug(lcDbusWindow) << "snapAllWindows: screen=" << screenId;
    if (!m_engine || !m_adaptor || !m_adaptor->service()) {
        return;
    }
    // Only a known screen that snapping runs, switched on and not disabled in
    // the context in view, as its sibling bus verbs gate it.
    const QString screen = m_adaptor->resolveBusScreen(screenId);
    if (screen.isEmpty() || !m_engine->isActiveOnScreen(screen) || !snapPermittedForContext(QString(), screen, 0)) {
        qCInfo(lcDbusWindow) << "Bus snap-all refused on" << screenId;
        return;
    }

    PhosphorEngine::WindowRegistry* const registry = m_adaptor->windowRegistry();
    if (!registry) {
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("snap_all"), QStringLiteral("no_unsnapped_windows"),
                                             QString(), QString(), screen);
        return;
    }

    QSet<QString> snappedCanonicalIds;
    const QStringList snappedList = m_adaptor->service()->snappedWindows();
    for (const QString& id : snappedList) {
        if (!id.isEmpty()) {
            snappedCanonicalIds.insert(m_adaptor->shadowWindowId(id));
        }
    }

    const int shownDesktop = WindowTrackingInternal::shownDesktop(*m_adaptor, screen);
    const QString currentActivity =
        m_adaptor->layoutRegistry() ? m_adaptor->layoutRegistry()->currentActivity() : QString();

    QStringList candidates;
    const QStringList instances = registry->instanceIds();
    const int minW = m_settings ? m_settings->minimumWindowWidth() : 0;
    const int minH = m_settings ? m_settings->minimumWindowHeight() : 0;
    for (const QString& instanceId : instances) {
        const QString canonicalId = m_adaptor->canonicalWindowIdForInstance(instanceId);
        if (canonicalId.isEmpty() || registry->isMinimized(canonicalId)
            || m_adaptor->isInteractiveDragWindow(canonicalId)) {
            continue;
        }
        const QString winScreen = m_adaptor->liveScreenOrMetadataScreenForWindow(canonicalId);
        if (winScreen.isEmpty() || !PhosphorScreens::ScreenIdentity::screensMatch(winScreen, screen)) {
            continue;
        }
        if (WindowTrackingInternal::ownDesktopOn(m_adaptor->windowDesktopContext(canonicalId), shownDesktop,
                                                 currentActivity)
            != 0) {
            continue;
        }
        if (snappedCanonicalIds.contains(m_adaptor->shadowWindowId(canonicalId))) {
            continue;
        }
        QSize frameSize = m_adaptor->frameGeometry(canonicalId).size();
        if (frameSize.isEmpty()) {
            if (const std::optional<PhosphorEngine::WindowMetadata> meta = registry->metadata(instanceId);
                meta && meta->width && meta->height && *meta->width > 0 && *meta->height > 0) {
                frameSize = QSize(*meta->width, *meta->height);
            }
        }
        if (!WindowEligibility::meetsMinimumWindowSize(frameSize, minW, minH)) {
            continue;
        }
        if (!m_adaptor->isWindowEligibleForPlacement(canonicalId, screen)) {
            continue;
        }
        candidates.append(canonicalId);
    }

    std::sort(candidates.begin(), candidates.end());
    if (candidates.isEmpty()) {
        qCDebug(lcDbusWindow) << "snapAllWindows: no unsnapped eligible windows on" << screen;
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("snap_all"), QStringLiteral("no_unsnapped_windows"),
                                             QString(), QString(), screen);
        return;
    }

    const QVector<ZoneAssignmentEntry> entries = m_engine->calculateSnapAllWindowEntries(candidates, screen);
    if (entries.isEmpty()) {
        qCDebug(lcDbusWindow) << "snapAllWindows: no empty zones available on" << screen;
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("snap_all"), QStringLiteral("no_empty_zones"),
                                             QString(), QString(), screen);
        return;
    }

    for (const ZoneAssignmentEntry& entry : entries) {
        m_engine->recordFreeFrameBeforeUserSnap(entry.windowId, screen);
    }
    if (commitBatch(entries, QStringLiteral("snap_all"))) {
        for (const ZoneAssignmentEntry& entry : entries) {
            recordSnapIntent(entry.windowId, true);
        }
    } else {
        Q_EMIT m_adaptor->navigationFeedback(false, QStringLiteral("snap_all"), QStringLiteral("no_empty_zones"),
                                             QString(), QString(), screen);
    }
}

void SnapService::applyEngineResnap(const QString& resnapData)
{
    // Deserialize through the lib-side pair of serializeZoneAssignments — one
    // serializer, one deserializer, shared JsonKeys, so the two sides cannot
    // drift and the parse is unit-testable next to the serializer.
    QString parseError;
    const QVector<ZoneAssignmentEntry> entries =
        PhosphorEngine::GeometryUtils::deserializeZoneAssignments(resnapData, &parseError);
    if (!parseError.isEmpty()) {
        qCWarning(lcDbusWindow) << "applyEngineResnap: invalid JSON:" << parseError;
        return;
    }
    // The engine's batches come out of passes that can also change the
    // managed screen set (a desktop switch off a scrolling desktop), so the
    // emission waits for that pass's announce (commitBatch).
    if (m_adaptor) {
        m_adaptor->placeWithoutUser([&] {
            commitResnapBatch(entries);
        });
    }
}

void SnapService::handleBatchedResnap(const QString& resnapData, bool restoresAdmitted)
{
    if (!m_engine || !m_adaptor) {
        return;
    }
    QString parseError;
    const QVector<ZoneAssignmentEntry> entries =
        PhosphorEngine::GeometryUtils::deserializeZoneAssignments(resnapData, &parseError);
    if (!parseError.isEmpty()) {
        qCWarning(lcDbusWindow) << "handleBatchedResnap: invalid JSON:" << parseError;
        return;
    }
    // An external batch commits only what a bus snap could: a live window, a
    // known screen, a desktop that exists, and a landing the snap gate admits.
    // A restore entry unsnaps the window, floats it on the named screen and
    // moves it to the entry's rect, none of which a snap gate checks, so it is
    // taken only from the registered compositor bridge (or a direct call),
    // which restoresAdmitted says, and only on a screen snapping runs.
    const int desktops = m_adaptor->desktopCount();
    QVector<ZoneAssignmentEntry> admitted;
    // The windows already named. A window named twice, by its bare id and by
    // its canonical id, keeps its first entry only, even when that entry is
    // refused.
    QSet<QString> seen;
    for (ZoneAssignmentEntry entry : entries) {
        // The compositor applies the batch by canonical id, and the stores
        // key it, so a bare instance id is resolved first.
        entry.windowId = busWindowId(entry.windowId);
        if (seen.contains(entry.windowId)) {
            continue;
        }
        seen.insert(entry.windowId);
        if (!m_adaptor->isRegistryTracked(entry.windowId) || (desktops > 0 && entry.virtualDesktop > desktops)) {
            continue;
        }
        const QString screen = m_adaptor->resolveBusScreen(entry.targetScreenId, entry.windowId);
        if (screen.isEmpty()) {
            continue;
        }
        if (entry.targetZoneId == PhosphorEngine::RestoreSentinel) {
            if (!restoresAdmitted || !m_engine->isActiveOnScreen(screen)) {
                continue;
            }
        } else {
            const QStringList zones =
                entry.targetZoneIds.isEmpty() ? QStringList{entry.targetZoneId} : entry.targetZoneIds;
            const std::optional<BusSnapTarget> target =
                admitBusSnap(entry.windowId, zones, screen, entry.virtualDesktop);
            if (!target) {
                continue;
            }
            entry.virtualDesktop = target->desktop;
        }
        entry.targetScreenId = screen;
        admitted.append(entry);
    }
    if (admitted.size() < entries.size()) {
        qCInfo(lcDbusWindow) << "handleBatchedResnap: dropped" << entries.size() - admitted.size() << "of"
                             << entries.size() << "entries";
    }
    commitResnapBatch(admitted);
}

} // namespace PhosphorEngineRuntime
