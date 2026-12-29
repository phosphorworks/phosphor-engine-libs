// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Own header
#include <PhosphorTileEngine/AutotileEngine.h>

// Project headers
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorGeometry/GeometryUtils.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/NavigationController.h>
#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/AlgorithmPreviewParams.h>
#include <PhosphorTiles/TilingAlgorithm.h>
// DwindleMemoryAlgorithm.h no longer needed — prepareTilingState() is virtual on PhosphorTiles::TilingAlgorithm
#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include "engine_internal.h"

// Qt and std
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QTimer>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>

namespace PhosphorTileEngine {

void AutotileEngine::requestPostRetileFocus(const QString& screenId, const QString& windowId)
{
    m_pendingFocusByScreen.insert(screenId, windowId);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Session Persistence
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::saveState()
{
    if (m_persistSaveFn) {
        m_persistSaveFn();
    }
}

void AutotileEngine::loadState()
{
    if (m_persistLoadFn) {
        m_persistLoadFn();
    }
}

// serializeWindowOrders / deserializeWindowOrders / serializePendingRestores /
// deserializePendingRestores / pruneExcludedPendingRestores were removed: autotile
// restore state (tiled position, floated geometry) is now persisted by the common
// WindowPlacementStore via capturePlacement(), the same path as snap. Tile order
// (current and non-current contexts alike) is reconstructed from each window's saved
// position in insertWindow() as the window re-announces in its own context — no
// separate per-context order snapshot is needed.

void AutotileEngine::scheduleRetileForScreen(const QString& screenId)
{
    // Contract: pending retiles are keyed by screenId and resolved against
    // the CURRENT desktop/activity context when processPendingRetiles runs.
    // A retile scheduled for a state living in another context (or raced by
    // a desktop switch in the one-event-loop-pass window before processing)
    // retiles the current context's state instead; the source context's
    // zones stay stale until its next operation — bounded by the same
    // accepted-drift trade-off as the identical-set desktop-switch
    // early-return in setAutotileScreens.
    m_pendingRetileScreens.insert(screenId);

    if (!m_retilePending) {
        m_retilePending = true;
        // Qt::QueuedConnection (same-thread deferral, not cross-thread — see Qt docs
        // on QMetaObject::invokeMethod) fires after all currently-pending events
        // (including D-Bus messages from the same socket read) are processed.
        // This naturally coalesces bursts: on first activation, the KWin effect
        // sends N windowOpened D-Bus calls in rapid succession — they all arrive
        // in one socket read and are dispatched before this queued call fires.
        // Single-window opens retile on the very next event loop iteration (~0ms).
        QMetaObject::invokeMethod(this, &AutotileEngine::processPendingRetiles, Qt::QueuedConnection);
    }
}

void AutotileEngine::processPendingRetiles()
{
    m_retilePending = false;

    if (m_pendingRetileScreens.isEmpty()) {
        return;
    }

    const QSet<QString> screens = m_pendingRetileScreens;
    m_pendingRetileScreens.clear();

    for (const QString& screenId : screens) {
        bool isAt = isAutotileScreen(screenId);
        bool hasState = m_states.containsKey(currentKeyForScreen(screenId));
        if (isAt && hasState) {
            qCInfo(PhosphorTileEngine::lcTileEngine) << "processPendingRetiles: retiling screen" << screenId;
            retileAfterOperation(screenId, true);
        } else {
            qCWarning(PhosphorTileEngine::lcTileEngine) << "processPendingRetiles: skipping screen" << screenId
                                                        << "isAutotile=" << isAt << "hasState=" << hasState;
        }
    }
}

void AutotileEngine::scheduleRetileRetry(const QString& screenId)
{
    int& count = m_retileRetryCount[screenId];
    if (count >= MaxRetileRetries) {
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "scheduleRetileRetry: exhausted" << MaxRetileRetries << "retries for screen" << screenId
            << "- screen geometry may be permanently unavailable";
        m_retileRetryCount.remove(screenId);
        m_retileRetryScreens.remove(screenId);
        // The geometry can come back while the screen shows another desktop.
        // This one is then laid out when it comes back into view.
        m_dirtyBackgroundContexts.insert(currentKeyForScreen(screenId));
        return;
    }
    ++count;
    m_retileRetryScreens.insert(screenId);
    qCInfo(PhosphorTileEngine::lcTileEngine) << "scheduleRetileRetry: attempt" << count << "/" << MaxRetileRetries
                                             << "for screen" << screenId << "in" << RetileRetryIntervalMs << "ms";
    // Single shared timer across all screens — a screen queued later in the
    // same interval gets a shorter effective wait, which is harmless (it just
    // retries sooner and re-schedules if geometry is still unavailable).
    if (!m_retileRetryTimer.isActive()) {
        m_retileRetryTimer.start();
    }
}

void AutotileEngine::processRetileRetries()
{
    if (m_retileRetryScreens.isEmpty()) {
        return;
    }

    const QSet<QString> screens = m_retileRetryScreens;
    m_retileRetryScreens.clear();

    for (const QString& screenId : screens) {
        if (!isAutotileScreen(screenId)) {
            m_retileRetryCount.remove(screenId);
            continue;
        }
        qCInfo(PhosphorTileEngine::lcTileEngine) << "processRetileRetries: retrying screen" << screenId;
        retileAfterOperation(screenId, true);
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// Manual tiling operations
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::retile(const QString& screenId)
{
    // m_retiling serves as a re-entrancy guard for both retile() and
    // retileAfterOperation(). Both methods set it with QScopeGuard and check it
    // on entry. They are mutually exclusive: retileAfterOperation() returns early
    // if m_retiling is already true (set by retile()), so the dual QScopeGuard
    // pattern cannot leave the flag inconsistent.
    if (m_retiling) {
        return;
    }
    QScopeGuard guard([this] {
        m_retiling = false;
    });
    m_retiling = true;

    if (screenId.isEmpty()) {
        // Retile autotile screens only (current desktop/activity)
        // From a copy: a layout emits signals at once, and a slot that calls
        // setAutotileScreens replaces the set.
        const QSet<QString> screens = m_autotileScreens;
        for (const QString& screen : screens) {
            if (isAutotileScreen(screen) && m_states.containsKey(currentKeyForScreen(screen))) {
                retileScreen(screen);
            }
        }
    } else {
        if (!isAutotileScreen(screenId)) {
            return;
        }
        retileScreen(screenId);
    }
}

void AutotileEngine::swapWindows(const QString& rawId1, const QString& rawId2)
{
    const QString windowId1 = canonicalizeWindowId(rawId1);
    const QString windowId2 = canonicalizeWindowId(rawId2);
    // Early return if same window (no-op)
    if (windowId1 == windowId2) {
        return;
    }

    // Find screens for both windows
    const auto key1 = m_states.keyForWindow(windowId1);
    const auto key2 = m_states.keyForWindow(windowId2);
    const QString screen1 = key1.screenId;
    const QString screen2 = key2.screenId;

    if (screen1.isEmpty() || screen2.isEmpty()) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::swapWindows: window not found";
        return;
    }

    if (screen1 != screen2) {
        qCWarning(PhosphorTileEngine::lcTileEngine) << "AutotileEngine::swapWindows: windows on different screens";
        return;
    }

    // Use the stored key — not tilingStateForScreen(currentContext) — to avoid
    // wrong-desktop lookups from stale D-Bus calls after a context switch.
    PhosphorTiles::TilingState* state = m_states.stateForKey(key1);
    if (!state) {
        return;
    }

    if (state->swapWindowsById(windowId1, windowId2)) {
        dropWaitingSplitShare(key1, windowId1);
        dropWaitingSplitShare(key1, windowId2);
        retileContextAfterChange(key1);
    }
}

void AutotileEngine::promoteToMaster(const QString& rawWindowId)
{
    const QString windowId = canonicalizeWindowId(rawWindowId);
    PhosphorTiles::TilingState* state = stateForWindow(windowId);
    if (!state) {
        return;
    }

    if (state->moveToTiledPosition(windowId, 0)) {
        const TilingStateKey key = m_states.keyForWindow(windowId);
        clearWaitingSplitShares(key);
        retileContextAfterChange(key);
    }
}

void AutotileEngine::demoteFromMaster(const QString& rawWindowId)
{
    const QString windowId = canonicalizeWindowId(rawWindowId);
    PhosphorTiles::TilingState* state = stateForWindow(windowId);
    if (!state) {
        return;
    }

    // Move to position after master area (only if currently in master area)
    const int masterCount = state->masterCount();
    const int currentPos = state->tiledWindowIndex(windowId);

    if (currentPos >= 0 && currentPos < masterCount && state->moveToTiledPosition(windowId, masterCount)) {
        const TilingStateKey key = m_states.keyForWindow(windowId);
        clearWaitingSplitShares(key);
        retileContextAfterChange(key);
    }
}

bool AutotileEngine::toggleMaximizeToEdges(const QString& screenId, const QString& rawWindowId)
{
    QString windowId;
    if (rawWindowId.isEmpty()) {
        PhosphorTiles::TilingState* current = screenId.isEmpty() ? nullptr : tilingStateForScreen(screenId);
        windowId = current ? current->focusedWindow() : QString();
    } else {
        windowId = canonicalizeWindowId(rawWindowId);
    }
    if (windowId.isEmpty()) {
        return false;
    }
    PhosphorTiles::TilingState* state = stateForWindow(windowId);
    if (!state || !state->containsWindow(windowId) || state->isFloating(windowId)) {
        return false;
    }
    // A monocle stack already fills the area with every window and owns
    // their maximize bits (the batch's monocle flag). A second claim on one
    // of them would put the bit under two owners. applyTiling prunes the
    // state when a stack becomes monocle, and this keeps it from being set
    // while it is one. Judged on the zones the last layout produced, which is
    // the layout on screen.
    if (isMonocleLayout(state->calculatedZones(), state->tiledWindowCount())) {
        return false;
    }
    // The maximize of a window that floated waits for the next layout in view.
    const bool isComingBack = m_maximizedBeforeFloat.remove(windowId);
    if (!m_maximizedToEdgesWindows.remove(windowId) && !isComingBack) {
        m_maximizedToEdgesWindows.insert(windowId);
    }
    retileContextAfterChange(m_states.keyForWindow(windowId));
    return true;
}

bool AutotileEngine::isMaximizedToEdges(const QString& rawWindowId) const
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    return m_maximizedToEdgesWindows.contains(windowId)
        || (m_maximizedBeforeFloat.contains(windowId) && isWindowTiled(windowId));
}

void AutotileEngine::maximizeToEdgesOnArrival(const QString& rawWindowId)
{
    const QString windowId = canonicalizeWindowId(rawWindowId);
    if (!windowId.isEmpty()) {
        m_maximizedToEdgesWindows.insert(windowId);
    }
}

void AutotileEngine::dropMaximizeOnArrival(const QString& rawWindowId)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    if (windowId.isEmpty() || isWindowTracked(windowId) || m_ownWorkspaceHolds.contains(windowId)) {
        return;
    }
    m_maximizedToEdgesWindows.remove(windowId);
}

void AutotileEngine::holdForOwnWorkspace(const QString& rawWindowId)
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const auto key = m_states.windowKey(windowId);
    PhosphorTiles::TilingState* state = key ? m_states.stateForKey(*key) : nullptr;
    if (!state || !state->containsWindow(windowId)) {
        return;
    }
    m_ownWorkspaceHolds.insert(windowId, OwnWorkspaceHold{*key, state->windowOrder()});
}

void AutotileEngine::returnFromOwnWorkspace(const QString& rawWindowId)
{
    if (const auto it = m_ownWorkspaceHolds.find(canonicalizeForLookup(rawWindowId)); it != m_ownWorkspaceHolds.end()) {
        it->returning = true;
    }
}

int AutotileEngine::ownWorkspaceReturnIndex(const OwnWorkspaceHold& hold, const QString& windowId,
                                            const PhosphorTiles::TilingState& state)
{
    int insertAt = 0;
    for (const QString& earlier : hold.order) {
        if (earlier == windowId) {
            break;
        }
        if (state.containsWindow(earlier)) {
            ++insertAt;
        }
    }
    return insertAt;
}

void AutotileEngine::placeReturningWindows(const QString& screenId)
{
    if (m_ownWorkspaceHolds.isEmpty() || !isAutotileScreen(screenId)) {
        return;
    }
    const TilingStateKey key = currentKeyForScreen(screenId);
    PhosphorTiles::TilingState* state = m_states.stateForKey(key);
    if (!state) {
        // The origin's state went away: the arrival builds one and places the
        // window, as before.
        return;
    }
    QStringList returning;
    for (auto it = m_ownWorkspaceHolds.constBegin(); it != m_ownWorkspaceHolds.constEnd(); ++it) {
        if (it->returning && it->origin == key) {
            returning.append(it.key());
        }
    }
    bool placed = false;
    for (const QString& windowId : std::as_const(returning)) {
        // A window another context still holds, a floating one among them,
        // is left to its arrival: the compositor's report of its new desktop
        // has not released it yet.
        if (state->containsWindow(windowId) || m_states.windowKey(windowId)) {
            continue;
        }
        const OwnWorkspaceHold hold = m_ownWorkspaceHolds.value(windowId);
        m_states.addMembership(windowId, key);
        if (!state->addWindow(windowId, ownWorkspaceReturnIndex(hold, windowId, *state))) {
            // The hold stays: the arrival tries again.
            m_states.removeMembership(windowId, key);
            continue;
        }
        m_ownWorkspaceHolds.remove(windowId);
        m_maximizedToEdgesWindows.remove(windowId);
        notifyAlgorithmWindowAdded(state, screenId, windowId);
        // The controller activates the window with the move.
        state->setFocusedWindow(windowId);
        placed = true;
        qCInfo(PhosphorTileEngine::lcTileEngine) << "own workspace return:" << windowId << "back on desktop"
                                                 << key.desktop << "of" << screenId << "with the switch";
    }
    if (placed) {
        m_activeScreen = screenId;
        scheduleRetileForScreen(screenId);
    }
}

void AutotileEngine::dropOwnWorkspaceHold(const QString& rawWindowId)
{
    if (const auto it = PhosphorEngine::findOwnWorkspaceHold(m_ownWorkspaceHolds, canonicalizeForLookup(rawWindowId));
        it != m_ownWorkspaceHolds.end()) {
        m_ownWorkspaceHolds.erase(it);
    }
    // The trip is over, so a maximize kept for it or for an arrival that did
    // not come goes too, as the scroll engine drops its arrival hold here.
    dropMaximizeOnArrival(rawWindowId);
}

QJsonObject AutotileEngine::ownWorkspaceHoldJson(const QString& rawWindowId) const
{
    const auto it =
        PhosphorEngine::findOwnWorkspaceHold(std::as_const(m_ownWorkspaceHolds), canonicalizeForLookup(rawWindowId));
    if (it == m_ownWorkspaceHolds.constEnd()) {
        return {};
    }
    QJsonObject obj;
    // The canonical id: the import runs at start, before the registry knows
    // the window and could canonicalize it.
    obj[QLatin1String("id")] = it.key();
    obj[QLatin1String("screen")] = it->origin.screenId;
    obj[QLatin1String("desktop")] = it->origin.desktop;
    obj[QLatin1String("activity")] = it->origin.activity;
    obj[QLatin1String("order")] = QJsonArray::fromStringList(it->order);
    return obj;
}

void AutotileEngine::restoreOwnWorkspaceHold(const QString& rawWindowId, const QJsonObject& hold)
{
    const QString screen = hold.value(QLatin1String("screen")).toString();
    const int desktop = hold.value(QLatin1String("desktop")).toInt(0);
    if (rawWindowId.isEmpty() || screen.isEmpty() || desktop <= 0) {
        return;
    }
    QStringList order;
    for (const QJsonValue& v : hold.value(QLatin1String("order")).toArray()) {
        order.append(v.toString());
    }
    const QString id = hold.value(QLatin1String("id")).toString();
    m_ownWorkspaceHolds.insert(
        id.isEmpty() ? canonicalizeForLookup(rawWindowId) : id,
        OwnWorkspaceHold{TilingStateKey{screen, desktop, hold.value(QLatin1String("activity")).toString()}, order});
}

void AutotileEngine::swapFocusedWithMaster()
{
    m_navigation->swapFocusedWithMaster();
}

// ═══════════════════════════════════════════════════════════════════════════════
// Focus/window cycling
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::focusNext()
{
    m_navigation->focusNext();
}

void AutotileEngine::focusPrevious()
{
    m_navigation->focusPrevious();
}

void AutotileEngine::focusMaster()
{
    m_navigation->focusMaster();
}

void AutotileEngine::setFocusedWindow(const QString& rawWindowId)
{
    onWindowFocused(canonicalizeWindowId(rawWindowId));
}

void AutotileEngine::setActiveScreenHint(const QString& screenId)
{
    if (!screenId.isEmpty()) {
        m_activeScreen = screenId;
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// Split ratio adjustment
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::increaseMasterRatio(qreal delta)
{
    m_navigation->increaseMasterRatio(delta);
}

void AutotileEngine::decreaseMasterRatio(qreal delta)
{
    m_navigation->decreaseMasterRatio(delta);
}

void AutotileEngine::setGlobalSplitRatio(qreal ratio)
{
    // An explicit global set overrides any per-desktop tunings, as a new value
    // of the settings does.
    //
    // This clear spans every key without an override of the ratio, so the write
    // below must span the same states:
    // NavigationController::setGlobalSplitRatio walks all of them. Do not
    // narrow one scope without the other. A clear that outruns the write leaves a
    // state holding a tuned value with no flag protecting it.
    dropAllTunedSplitRatios();
    m_navigation->setGlobalSplitRatio(ratio);
}

void AutotileEngine::setGlobalMasterCount(int count)
{
    // Same clear-scope/write-scope pairing as setGlobalSplitRatio above.
    dropAllTunedMasterCounts();
    m_navigation->setGlobalMasterCount(count);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Master count adjustment
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::increaseMasterCount()
{
    m_navigation->adjustMasterCount(1);
}

void AutotileEngine::decreaseMasterCount()
{
    m_navigation->adjustMasterCount(-1);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Window rotation and floating
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::rotateWindowOrder(bool clockwise)
{
    m_navigation->rotateWindowOrder(clockwise);
}

void AutotileEngine::swapFocusedInDirection(const QString& direction, const QString& action)
{
    m_navigation->swapFocusedInDirection(direction, action);
}

void AutotileEngine::retileScreen(const QString& screenId)
{
    PhosphorTiles::TilingState* state = tilingStateForScreen(screenId);
    if (!state) {
        return;
    }

    // Pre-validate screen geometry BEFORE mutating state (overflow recovery).
    // QScreen can be transiently unavailable during Wayland desktop switches
    // (Plasma rebuilds the output list). If invalid, schedule a bounded retry
    // rather than proceeding — without this, the ratio change / window add
    // that triggered this retile is silently dropped, leaving stale zones.
    //
    // Only gate on geometry when a PhosphorScreens::ScreenManager exists (production). Without
    // one (unit tests), the existing recalculateLayout gracefully handles
    // the empty geometry as a structural no-op, not a transient failure.
    if (m_screenManager) {
        const QRect preValidatedGeometry = screenGeometry(screenId);
        if (!preValidatedGeometry.isValid()) {
            qCWarning(PhosphorTileEngine::lcTileEngine)
                << "retileScreen: screen geometry transiently invalid for" << screenId << "- deferring retile";
            scheduleRetileRetry(screenId);
            return;
        }

        // Geometry valid — clear any pending retry state for this screen.
        m_retileRetryCount.remove(screenId);
        m_retileRetryScreens.remove(screenId);
        m_dirtyBackgroundContexts.remove(currentKeyForScreen(screenId));
    }

    // Step 1: Recover overflow windows when room is available.
    // Collect recovery list first, mutate state, then defer signal emission
    // until after the entire retile cycle completes (prevents re-entrant
    // signal handlers from seeing partially-modified state).
    QStringList unfloated;
    if (!m_overflow.isEmpty()) {
        // Clamp the recovery ceiling at MaxZones, mirroring recalculateLayout's
        // windowCount cap: under Unlimited overflow effectiveMaxWindows returns
        // a huge sentinel, but the layout never places more than MaxZones
        // zones. Recovery must not admit windows the layout can never place,
        // or applyTiling re-floats them and the next retile unfloats them
        // again — a stable float/unfloat signal churn. The minimum sizes are
        // the third cap, below.
        int recoveryMaxWindows = std::min(effectiveMaxWindows(screenId), PhosphorTiles::AutotileDefaults::MaxZones);
        // The same holds for the minimum sizes: while nothing that decides
        // the fit has changed since the last recalc, a window past the count
        // they allowed would only float again. The round trip is not free: an
        // unfloat rebuilds the split tree, which drops the split ratios (a
        // resize snapped back) and the last tiled focus.
        if (const auto capIt = m_minFitCaps.constFind(currentKeyForScreen(screenId));
            capIt != m_minFitCaps.constEnd()) {
            if (capIt->inputs == minFitInputs(capIt.key(), *state, minFitSettings(screenId))) {
                recoveryMaxWindows = std::min(recoveryMaxWindows, capIt->count);
            }
        }
        unfloated = m_overflow.recoverIfRoom(
            screenId, state->tiledWindowCount(), recoveryMaxWindows,
            [state](const QString& wid) {
                return state->isFloating(wid);
            },
            [state](const QString& wid) {
                return state->containsWindow(wid);
            },
            // Deterministic recovery: with more overflow candidates than
            // freed slots, the ones nearest the FRONT of the window order
            // return first — not whichever QSet hash order yields.
            [state](const QString& wid) {
                return state->windowIndex(wid);
            },
            currentKeyForScreen(screenId));
        for (const QString& wid : unfloated) {
            state->setFloating(wid, false);
            // The min-size entry is deliberately KEPT: the window is
            // re-entering the tiled set on the same screen, and the effect
            // re-reports a declared minimum only once the tile batch this
            // retile emits lands (forced when a window enters a screen's
            // tiling, F911), so dropping the clamp here would lay this pass
            // out unconstrained.
        }
    }

    // Step 2-3: Recalculate layout and apply tiling (applyTiling also handles
    // new overflow detection and collects overflow signals internally).
    // On failure, zones are unchanged from the last successful recalc —
    // applyTiling must still run to handle overflow recovery from step 1.
    if (!recalculateLayout(screenId)) {
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "retileScreen: recalculateLayout failed for" << screenId << "- applying previous zone layout";
    }
    // A recovered window that still does not fit (the minimum sizes of the
    // tiles, see recalculateLayout) goes back to the overflow set in
    // applyTiling, and neither move is announced.
    QStringList refloated;
    applyTiling(screenId, unfloated, &refloated);
    for (const QString& wid : std::as_const(refloated)) {
        unfloated.removeAll(wid);
    }

    // Step 4: Emit all deferred signals after state is fully consistent.
    // Recovery signals first (unfloated windows), then overflow signals
    // (newly floated windows) were already handled inside applyTiling's
    // batch emit, and placementChanged is emitted last.
    for (const QString& wid : unfloated) {
        // PASSIVE, not active: overflow recovery is engine-initiated (the cap
        // freed a slot), never a user toggle. The active signal's daemon
        // handler unconditionally shows the navigation OSD, so an automatic
        // recovery popped a "Tiled" OSD the user never asked for. The
        // symmetric direction — overflow FLOATING — already rides the
        // batch/passive channel.
        Q_EMIT windowFloatingStateSynced(wid, false, screenId);
    }
    // This signal also tells of the desktops out of view.
    m_changedBackgroundScreens.remove(screenId);
    Q_EMIT placementChanged(screenId);
}

void AutotileEngine::retileAfterOperation(const QString& screenId, bool operationSucceeded)
{
    if (!operationSucceeded) {
        return; // No change, no signal
    }

    if (!isAutotileScreen(screenId)) {
        return;
    }

    // This synchronous retile recomputes from the current state, so any deferred
    // retile already queued for the SAME screen is now redundant. Drop it —
    // otherwise processPendingRetiles fires a second batch for this screen
    // microseconds later, and that duplicate supersedes the staggered apply of
    // this one, stranding every window past the first (a cross-output move left
    // the source monitor with windows that never reflowed).
    m_pendingRetileScreens.remove(screenId);

    // When already inside retile(), still recalc and apply for this screen so
    // navigation (rotate, swap, etc.) is never dropped — user expects geometry
    // to update immediately. Do not clear m_retiling; let the outer retile() do that.
    if (m_retiling) {
        retileScreen(screenId);
        return;
    }

    QScopeGuard guard([this] {
        m_retiling = false;
    });
    m_retiling = true;
    retileScreen(screenId);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Helper Methods
// ═══════════════════════════════════════════════════════════════════════════════

} // namespace PhosphorTileEngine
