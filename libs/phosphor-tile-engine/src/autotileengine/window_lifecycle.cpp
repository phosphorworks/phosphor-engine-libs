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
#include <PhosphorEngine/ICrossSurfaceResolver.h>
#include <PhosphorEngine/OverflowTarget.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include "engine_internal.h"
#include "evacueepark_p.h"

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
#include <cstdlib>
#include <initializer_list>
#include <iterator>

namespace PhosphorTileEngine {

bool AutotileEngine::claimCrossScreenReopen(const QString& rawWindowId, const QString& openingScreenId, int minWidth,
                                            int minHeight)
{
    if (!warnIfEmptyWindowId(rawWindowId, "claimCrossScreenReopen")) {
        return false;
    }
    const QString windowId = canonicalizeWindowId(rawWindowId);
    // The reopen contract: this claims only a FIFO record (another instance
    // of the app) on another virtual screen of the OPENING output, in this
    // engine's mode, for a window opening on one of this engine's screens.
    // Never a record on another monitor, never the window's own record.
    // openingScreenId validated here, at the library boundary: the adaptor's
    // dispatch cannot produce an empty one, but this is public engine API
    // and an empty opening screen would defeat the predicate's same-screen
    // bail (empty compares unequal to every recorded screen). Every decline
    // is logged; the ones that fire on every ordinary open are debug.
    if (openingScreenId.isEmpty() || !m_windowTracker || !m_layoutManager) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen: declining" << windowId << "on" << openingScreenId
            << "— preconditions unmet (screen empty" << openingScreenId.isEmpty() << "tracker" << bool(m_windowTracker)
            << "layouts" << bool(m_layoutManager) << ")";
        return false;
    }
    // First observation only: a window this engine tracks anywhere is an
    // in-session move or re-announce, never a session restore — yanking it
    // back to the record's screen would undo the very move that re-announced
    // it. Membership, not the raw reverse-map key: a REFUSED first open
    // leaves a phantom key (windowOpened keys before onWindowAdded can refuse).
    const PhosphorTiles::TilingState* state = m_states.forWindow(windowId);
    if (state && state->containsWindow(windowId)) {
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen: declining" << windowId
            << "— already held here, so this is an in-session re-announce, not a restore";
        return false;
    }
    // Same mode: the window opens on a screen this engine runs (F647). A
    // window opening on another engine's screen is that engine's.
    if (!isActiveOnScreen(openingScreenId)) {
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen: declining" << windowId << "— opening screen" << openingScreenId
            << "is not an autotile screen";
        return false;
    }
    // The window's own record is final: restored (or not) where it names,
    // never stood in for by a sibling's.
    if (const auto own = m_windowTracker->placementStore().peekExact(windowId); own && !own->engines.isEmpty()) {
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen: declining" << windowId << "— it has its own placement record";
        return false;
    }
    const QString appId = currentAppIdFor(windowId);
    if (!PhosphorEngine::hasStableAppIdFor(appId, windowId)) {
        // Logged at info: a decline here means no sibling record can ever
        // match this window, which explains a reopen that restored nothing.
        qCInfo(PhosphorTileEngine::lcTileEngine).nospace()
            << "claimCrossScreenReopen: declining " << windowId << " — no stable appId: " << appId
            << " (its placement records cannot be matched)";
        return false;
    }
    // A window this engine could not TILE must not be claimed either: the
    // open path commits setKeyForWindow before onWindowAdded can refuse on
    // !shouldTileWindow (sticky under RestoreOnly/IgnoreAll), and a refusal
    // after an optimistic claim left the window phantom-keyed with no
    // geometry and no float state, on the wrong monitor, claimed by nobody.
    // Scroll's open path FLOATS an untileable arrival instead of refusing,
    // so its twin declines on the float verdicts (see below) rather than on
    // this predicate.
    if (!shouldTileWindow(windowId)) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen:" << windowId << "— declining, this engine would refuse to tile it anyway";
        return false;
    }
    // peekForReclaim, not peek: the live-instance exclusion is what stops a
    // fresh second instance being pulled onto its OPEN sibling's virtual
    // screen on the strength of that sibling's live record, and it honors the
    // open claim, so this reads the record the claim reserved. Non-consuming
    // either way: consumption stays with windowOpened's own restore machinery,
    // which this claim funnels the window into by re-entering the open path
    // with the RECORDED screen. Only a TILED slot earns the pull; an
    // autotile-floating record is screen-local, matching snap's float doctrine.
    const auto pending = m_windowTracker->placementStore().peekForReclaim(
        windowId, appId, [&](const PhosphorEngine::WindowPlacement& p) {
            return PhosphorEngine::pendingCrossScreenManagedRestore(
                p, PhosphorEngine::WindowPlacement::autotileEngineId(), PhosphorEngine::WindowPlacement::stateTiled(),
                windowId, openingScreenId, [&](const QString& rec, int desktop, const QString& activity) {
                    return m_layoutManager->modeForScreen(rec, desktop, activity)
                        == PhosphorZones::AssignmentEntry::Mode::Autotile;
                });
        });
    if (!pending) {
        // Debug: the ordinary-open case, and on a system with no autotile
        // screens it fires for every open before the scroll twin is even
        // asked. "No usable record" covers all of the store's null answers,
        // including a qualifying record held by a still-live sibling
        // instance, which naming only the homed-elsewhere case would
        // misreport.
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen: declining" << windowId << "appId" << appId << "on" << openingScreenId
            << "— no usable cross-screen autotile record";
        return false;
    }
    const QString homeScreen = pending->screenId;
    // The LIVE screen set must agree with the record-context verdict:
    // windowOpened's own isActiveOnScreen self-guard would otherwise refuse
    // the adoption AFTER this method already answered "claimed", stranding
    // the window untracked.
    if (!isActiveOnScreen(homeScreen)) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen:" << windowId << "recorded home" << homeScreen
            << "is autotile-mode by record context but absent from the live set — declining";
        return false;
    }
    // Grant-context must be compatible with insert-context. The predicate
    // granted on the RECORD's (desktop, activity); windowOpened inserts into
    // the home screen's CURRENT key (currentKeyForScreen). When two CONCRETE
    // contexts disagree, adopting would tile the window into the current
    // desktop's state while KWin has it on its recorded desktop — the
    // cross-desktop tracking breach. Sticky / unknown-context records (the 0
    // and empty sentinels) stay eligible; see recordContextMatchesLive.
    const TilingStateKey homeKey = currentKeyForScreen(homeScreen);
    if (!PhosphorEngine::recordContextMatchesLive(*pending, homeKey.desktop, homeKey.activity)) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen:" << windowId << "recorded context desktop" << pending->virtualDesktop
            << "activity" << pending->activity << "differs from" << homeScreen << "current context — declining";
        return false;
    }
    // A float is screen-local: the home open would mark the window floating
    // in the HOME state and move nothing, leaving it tracked on a monitor it
    // is not on and sized against that monitor's tiles. The arrival screen's
    // open floats it where it stands instead. No migration arrival is armed
    // on a reopen, so insertShouldFloat reduces to the open-time rule.
    if (insertShouldFloat(windowId, homeScreen)) {
        qCInfo(PhosphorTileEngine::lcTileEngine) << "claimCrossScreenReopen:" << windowId << "would float on"
                                                 << homeScreen << "— declining, a float has nothing to pull home for";
        return false;
    }
    windowOpened(windowId, homeScreen, minWidth, minHeight);
    // Return the REAL outcome, verified by membership: an optimistic true
    // converted every silently-refused adoption (cap overflow and any
    // future gate) into a window no engine manages — the caller hands a
    // claimed window to no other engine.
    const PhosphorTiles::TilingState* adopted = m_states.forWindow(windowId);
    if (!adopted || !adopted->containsWindow(windowId)) {
        qCWarning(PhosphorTileEngine::lcTileEngine)
            << "claimCrossScreenReopen:" << windowId << "adoption on" << homeScreen << "was refused — not claimed";
        // The phantom key the refused open leaves must not outlive the
        // failed claim: isWindowTracked would keep answering true for a
        // window this engine does not hold. The shared sweep is the whole
        // drop set, so this path and the other refusals cannot drift — a
        // float marker left behind would re-float the window at the next
        // mode transition, and a pending focus entry would have applyTiling
        // activate a window another engine owns.
        sweepPhantomTracking(windowId);
        return false;
    }
    qCInfo(PhosphorTileEngine::lcTileEngine) << "claimCrossScreenReopen:" << windowId << "opened on" << openingScreenId
                                             << "— reclaimed to recorded autotile home" << homeScreen;
    return true;
}

QString AutotileEngine::heldScreenForWindow(const QString& windowId) const
{
    // MEMBERSHIP-grade, unlike screenForTrackedWindow (raw reverse-map key):
    // the screen is answered only when a TilingState genuinely holds the
    // window, tiled or floating — a phantom key from a refused open answers
    // empty. This is the predicate the adaptor's ownership check of an
    // announce runs; see IPlacementEngine::heldScreenForWindow for why neither
    // isWindowTracked nor isWindowManaged can serve, and why the answer is
    // scoped to the screen's CURRENT context.
    const QString canonical = canonicalizeForLookup(windowId);
    // The primary membership already prefers the one in the screen's current
    // context, so a multi-desktop window answers for the desktop in view
    // rather than for whichever context it first opened in.
    const auto key = m_states.windowKey(canonical);
    if (!key) {
        return {};
    }
    const PhosphorTiles::TilingState* state = m_states.stateForKey(*key);
    if (state && state->containsWindow(canonical) && *key == currentKeyForScreen(key->screenId)) {
        return key->screenId;
    }
    return {};
}

std::optional<PhosphorEngine::PlacementStateKey> AutotileEngine::heldKeyForWindow(const QString& windowId) const
{
    // Same membership check as heldScreenForWindow, minus the current-context
    // scoping: the key is answered from whichever state holds the window, a
    // background desktop's included. See IPlacementEngine::heldKeyForWindow.
    const QString canonical = canonicalizeForLookup(windowId);
    PhosphorEngine::PlacementStateKey key;
    const PhosphorTiles::TilingState* state = m_states.forWindow(canonical, &key);
    if (state && state->containsWindow(canonical)) {
        return key;
    }
    return std::nullopt;
}

void AutotileEngine::windowOpened(const QString& rawWindowId, const QString& screenId, int minWidth, int minHeight)
{
    if (!warnIfEmptyWindowId(rawWindowId, "windowOpened")) {
        return;
    }
    // First observation of this window — canonicalize locks the canonical key
    // used by every internal map from here on. Subsequent arrivals with a
    // mutated appId (Electron/CEF apps) resolve back to the same string so
    // m_states / PhosphorTiles::TilingState / m_windowMinSizes stay consistent.
    const QString windowId = canonicalizeWindowId(rawWindowId);

    // Self-guard, symmetric with ScrollEngine::windowOpened: never adopt a
    // window for a screen this engine does not own. The adaptor dispatches
    // by live-set claim, but a mid-flip caller (or a future one) must not be
    // able to make autotile tile a window on another engine's screen.
    if (!screenId.isEmpty() && !isActiveOnScreen(screenId)) {
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "windowOpened:" << windowId << "ignored - screen" << screenId << "not autotile-active";
        return;
    }

    qCInfo(PhosphorTileEngine::lcTileEngine)
        << "windowOpened:" << windowId << "screen=" << screenId << "minSize=" << minWidth << "x" << minHeight;

    // A window opening here is this engine's, whatever its placement record
    // says about another screen: under the reopen contract no engine defers a
    // window to another engine's cross-screen restore, and the window is never
    // pulled to another monitor. (The adaptor's open dispatch releases the
    // slots of a window whose own record names another screen first.)

    // If the window is already tracked on a DIFFERENT screen (e.g., dragged from
    // VS2 to VS1), remove it from the old screen's PhosphorTiles::TilingState first. Without this,
    // the window remains in the old PhosphorTiles::TilingState as a ghost entry — the old screen
    // retiles around a window that's no longer there, and zone assignments stay stale.
    bool crossScreenMigration = false;
    bool wasFloating = false;
    bool isEngineFloat = false;
    if (!screenId.isEmpty()) {
        const TilingStateKey newKey = currentKeyForScreen(screenId);
        // A window already a member HERE resolves its primary to newKey (the
        // primary prefers the screen's current context), so the guard below
        // reads false and no migration runs — which is what a re-announce on
        // a desktop the window already occupies should do.
        const auto existing = m_states.windowKey(windowId);
        // A window that is on both desktops of its screen keeps its place on
        // the other one.
        if (existing && *existing != newKey
            && !(existing->screenId == newKey.screenId && isWindowOnContexts(windowId, {*existing, newKey}))) {
            const TilingStateKey oldKey = *existing;
            PhosphorTiles::TilingState* oldState = m_states.stateForKey(oldKey);
            if (oldState && oldState->containsWindow(windowId)) {
                // Mirror migrateWindowBetweenKeys: capture the live float
                // state before the source drops the window, run the clean
                // removal hook, and keep the overflow bookkeeping coherent.
                wasFloating = oldState->isFloating(windowId);
                // The float of a window past the limit has its mark in the overflow only.
                isEngineFloat = oldState->isEngineFloat(windowId) || m_overflow.isOverflowIn(windowId, oldKey);
                PhosphorTiles::TilingAlgorithm* oldAlgo = effectiveAlgorithm(oldKey.screenId);
                if (oldAlgo && oldAlgo->supportsLifecycleHooks()) {
                    const int idx = oldState->tiledWindowIndex(windowId);
                    if (idx >= 0) {
                        oldAlgo->onWindowRemoved(oldState, idx);
                    }
                }
                oldState->removeWindow(windowId);
                dropWaitingSplitShare(oldKey, windowId);
                m_overflow.migrateWindow(windowId);
                crossScreenMigration = true;
                qCInfo(PhosphorTileEngine::lcTileEngine) << "windowOpened: removed" << windowId << "from old screen"
                                                         << oldKey.screenId << "before adding to" << screenId;
                scheduleRetileForScreen(oldKey.screenId);
                // The scheduled retile relayouts the screen's CURRENT context;
                // a removal from a background one is remembered and retiled
                // when that context comes back on screen.
                if (oldKey != currentKeyForScreen(oldKey.screenId)) {
                    noteBackgroundChange(oldKey);
                }
                // A move out of every context the window held, not only the
                // one resolved above: its other desktops' states would keep
                // the tile otherwise.
                dropFromOtherContexts(windowId, oldKey);
            }
            m_states.removeMembership(windowId, oldKey);
        }
        // ADD, never replace: a re-announce of a window already a member here
        // (existing == newKey) must leave its other desktops' memberships
        // alone, and after the migration above there is nothing else to
        // replace. For a fresh open this is the same as the replace it
        // supersedes.
        m_states.addMembership(windowId, newKey);
    }

    // Store window minimum size from KWin (used by enforceMinSizes).
    // Gated on >0 deliberately, which does leave storeWindowMinSize's own
    // clearing arm unreachable from THIS path: a re-announce reporting a
    // genuine 0x0 cannot clear a stale constraint here (windowClosed
    // documents the same inflation risk for its own entry). Calling it
    // unconditionally to reach that arm was tried and backed out: the stored
    // value is SCREEN-CAPPED before comparison, so a 0x0 re-announce would
    // discard a cap the layout is currently sized around, and whether the
    // compositor ever reports 0x0 for a window that previously reported
    // non-zero is not something the code can answer. Closing this properly
    // needs that observation first, not a guess.
    if ((minWidth > 0 || minHeight > 0) && storeWindowMinSize(windowId, minWidth, minHeight)) {
        layOutAfterNewMinSize(windowId);
    }

    if (crossScreenMigration) {
        // Migration ARRIVAL, same as migrateWindowBetweenKeys: without the
        // marker, a FLOATING window's re-add re-derived its state from the
        // open-time float rule and got tiled on the new screen, silently
        // dropping the user's float.
        QScopeGuard clearArrival([this] {
            m_migrationArrival.reset();
        });
        m_migrationArrival = MigrationArrival{windowId, wasFloating, isEngineFloat};
        onWindowAdded(windowId);
        return;
    }
    onWindowAdded(windowId);
}

QSize AutotileEngine::windowMinimumSize(const QString& rawWindowId) const
{
    return m_windowMinSizes.value(canonicalizeForLookup(rawWindowId), QSize(0, 0));
}

void AutotileEngine::windowMinSizeUpdated(const QString& rawWindowId, int minWidth, int minHeight)
{
    if (!warnIfEmptyWindowId(rawWindowId, "windowMinSizeUpdated")) {
        return;
    }
    const QString windowId = canonicalizeWindowId(rawWindowId);

    qCDebug(PhosphorTileEngine::lcTileEngine)
        << "windowMinSizeUpdated:" << windowId << "minSize=" << minWidth << "x" << minHeight;

    // A window parked with its output takes the new minimum too. The re-seat
    // lays it out with the parked minimum, and a live host reports a minimum
    // only when it changes.
    updateParkedMinSize(windowId, QSize(qMax(0, minWidth), qMax(0, minHeight)));

    // A window that no state holds has no screen to cap the minimum against,
    // and no close reaches this engine for it. The park, a handoff or an open
    // gives the minimum when the window arrives.
    if (!isWindowTracked(windowId)) {
        return;
    }

    if (!storeWindowMinSize(windowId, minWidth, minHeight)) {
        return; // No change
    }

    layOutAfterNewMinSize(windowId);
}

void AutotileEngine::layOutAfterNewMinSize(const QString& windowId)
{
    const auto memberships = m_states.membershipsForWindow(windowId);
    for (const TilingStateKey& key : memberships) {
        const PhosphorTiles::TilingState* const state = m_states.stateForKey(key);
        if (!state || !state->containsWindow(windowId)) {
            continue; // Its insert lays the desktop out.
        }
        if (key == currentKeyForScreen(key.screenId)) {
            scheduleRetileForScreen(key.screenId);
        } else {
            noteBackgroundChange(key);
        }
    }
}

void AutotileEngine::dropMinSizeOnReturnToTiles(const QString& windowId)
{
    // The minimum can change while the window floats or is minimized (a
    // browser loads media, a terminal resizes). A host that reports only
    // when a window cannot fill its tile leaves a stale entry behind, and a
    // stale entry can push the split past the user's ratio. Such a host
    // reports the minimum again after the return. A host that reports every
    // change at once keeps the entry current, so the entry stays.
    if (m_liveMinSizeReports) {
        return;
    }
    if (const auto it = m_windowMinSizes.constFind(windowId); it != m_windowMinSizes.constEnd()) {
        qCDebug(PhosphorTileEngine::lcTileEngine) << "return to tiles: dropped minSize=" << *it << "for" << windowId;
        m_windowMinSizes.erase(it);
    }
}

bool AutotileEngine::storeWindowMinSize(const QString& rawWindowId, int minWidth, int minHeight)
{
    const QString windowId = canonicalizeWindowId(rawWindowId);
    // Cap min-sizes against the screen geometry to prevent a single window's
    // min-size from overwhelming the split ratio. Without this cap, a transiently
    // inflated min-size (e.g., from a browser loading media) can dominate the
    // master/stack split and get stuck at ~90% or full width.
    const auto stateKey = m_states.keyForWindow(windowId);
    const QString screenId = stateKey.screenId;
    if (!screenId.isEmpty()) {
        const QRect screen = screenGeometry(screenId);
        if (screen.isValid()) {
            const int maxMinW = static_cast<int>(screen.width() * PhosphorTiles::AutotileDefaults::MaxSplitRatio);
            const int maxMinH = static_cast<int>(screen.height() * PhosphorTiles::AutotileDefaults::MaxSplitRatio);
            minWidth = qMin(qMax(0, minWidth), maxMinW);
            minHeight = qMin(qMax(0, minHeight), maxMinH);
        }
    }

    const QSize newMin(qMax(0, minWidth), qMax(0, minHeight));
    const QSize oldMin = m_windowMinSizes.value(windowId, QSize(0, 0));

    if (newMin == oldMin) {
        return false; // No change
    }

    if (newMin.width() > 0 || newMin.height() > 0) {
        m_windowMinSizes[windowId] = newMin;
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "storeWindowMinSize:" << windowId << "min=" << newMin << "old=" << oldMin;
    } else {
        m_windowMinSizes.remove(windowId);
    }

    if (Q_UNLIKELY(PhosphorTileEngine::lcTileEngine().isDebugEnabled()) && !screenId.isEmpty()) {
        const QRect screen = screenGeometry(screenId);
        if (screen.isValid()) {
            qCDebug(PhosphorTileEngine::lcTileEngine)
                << "storeWindowMinSize: cap="
                << static_cast<int>(screen.width() * PhosphorTiles::AutotileDefaults::MaxSplitRatio) << "x"
                << static_cast<int>(screen.height() * PhosphorTiles::AutotileDefaults::MaxSplitRatio)
                << "screen=" << screen.size();
        }
    }
    return true;
}

void AutotileEngine::dropClosedWindowFromDragPreview(const QString& windowId)
{
    if (!m_dragInsertPreview) {
        return;
    }
    if (m_dragInsertPreview->windowId == windowId) {
        // Dragged window gone mid-preview — drop the preview entirely.
        // Cannot "restore" or "commit" a gone window; clear and move on.
        m_dragInsertPreview.reset();
    } else if (m_dragInsertPreview->evictedWindowId == windowId) {
        // Evicted neighbor gone mid-preview — forget the eviction so
        // commit/cancel don't try to operate on it.
        m_dragInsertPreview->evictedWindowId.clear();
    }
}

void AutotileEngine::windowClosed(const QString& rawWindowId)
{
    if (!warnIfEmptyWindowId(rawWindowId, "windowClosed")) {
        return;
    }
    const QString windowId = canonicalizeWindowId(rawWindowId);

    // Drag-insert preview bookkeeping: react before onWindowRemoved tears
    // down state. Leaving a stale reference would later drive setFloating or
    // windowsBatchFloated on a dead window id.
    dropClosedWindowFromDragPreview(windowId);

    m_autotileFloatedWindows.remove(windowId);
    m_pendingOverflowMoves.remove(windowId);
    m_overflowMovedWindows.remove(windowId);
    m_maximizedToEdgesWindows.remove(windowId);
    m_lastAppliedMaximizedToEdges.remove(windowId);
    m_maximizedBeforeFloat.remove(windowId);
    m_ownWorkspaceHolds.remove(windowId);
    for (auto it = m_stashedOrders.begin(); it != m_stashedOrders.end();) {
        it->removeAll(windowId);
        it = it->isEmpty() ? m_stashedOrders.erase(it) : std::next(it);
    }
    if (m_evacueePark) {
        for (auto it = m_evacueePark->grants.begin(); it != m_evacueePark->grants.end();) {
            it->order.removeAll(windowId);
            it->savedPositions.remove(windowId);
            it->windows.remove(windowId);
            it->floating.remove(windowId);
            it->engineFloats.remove(windowId);
            it->splitShares.remove(windowId);
            it->minSizes.remove(windowId);
            it = it->windows.isEmpty() ? m_evacueePark->grants.erase(it) : std::next(it);
        }
        dropWaitingSplitSharesForWindow(windowId);
        for (auto it = m_evacueePark->stashedShares.begin(); it != m_evacueePark->stashedShares.end();) {
            it->shares.remove(windowId);
            it = it->shares.isEmpty() ? m_evacueePark->stashedShares.erase(it) : std::next(it);
        }
    }
    // Min-size cleanup must not depend on tracking: a window released from
    // tracking (autotile toggle-off, orphaned VS) and later closed would hit
    // onWindowRemoved's empty-stored-key early return and keep its entry for
    // the session — a later re-entry reporting min 0x0 never clears it
    // (windowOpened only stores when minWidth/minHeight > 0), inflating
    // enforceMinSizes constraints with a stale value.
    m_windowMinSizes.remove(windowId);
    // m_lastAppliedTileRect is deliberately RETAINED here. The effect
    // notifies autotile of a close BEFORE WindowTracking (two fire-and-forget
    // calls on the same connection, delivered in order), so the orchestrator's
    // captureWindowPlacement — and its close-path tile-rect guard — runs
    // AFTER this teardown, on a live frame that is still the tile rect for a
    // window that closed tiled. Erasing now would blind that guard and let
    // the tile rect be recorded as the reopen float-back. pruneStaleWindows
    // reclaims the entry (its sweep is independent of tracking).

    onWindowRemoved(windowId);
    // Release the canonical translation last — downstream cleanup above may
    // still need to resolve lookups keyed by this window's instance id.
    cleanupCanonical(rawWindowId);
}

void AutotileEngine::focusReported(const QString& rawWindowId)
{
    m_lastReportedFocus = canonicalizeForLookup(rawWindowId);
}

void AutotileEngine::windowFocused(const QString& rawWindowId, const QString& screenId)
{
    if (!warnIfEmptyWindowId(rawWindowId, "windowFocused")) {
        return;
    }
    const QString windowId = canonicalizeWindowId(rawWindowId);
    focusReported(windowId);

    // Detect cross-screen moves. When a window's focus moves to a different
    // screen, migrate its PhosphorTiles::TilingState membership so m_states and the
    // PhosphorTiles::TilingState remain consistent. This handles both overflow-floated windows
    // and windows that were previously migrated (preventing the Screen1->2->1
    // rapid-migration desync where the second hop was silently skipped).
    //
    // Only update m_states for windows already tracked via windowOpened().
    // The KWin effect sends focus events for ALL handleable windows (including
    // transients and non-tileable windows that pass shouldHandleWindow but fail
    // isTileableWindow). Creating entries for these phantom windows causes
    // backfillWindows() to insert them on algorithm switches, inflating the
    // tiled window count.
    const auto trackedKey = m_states.windowKey(windowId);
    const bool tracked = trackedKey.has_value();
    const TilingStateKey oldKey = tracked ? *trackedKey : TilingStateKey{};
    const QString oldScreen = oldKey.screenId;
    if (!screenId.isEmpty() && tracked) {
        if (oldKey.screenId == screenId) {
            // SAME SCREEN: the window has NOT moved monitors, so any key delta
            // is a context-only delta — the current desktop/activity changed
            // underneath the window, not the window's location. This fires when
            // a focus/activation event for the previously-active window lands
            // during a desktop switch: KWin re-activates the last-focused window
            // (e.g. the active window when the user left the desktop), and that
            // focus arrives with the daemon's current desktop already advanced.
            //
            // isAutotileScreen() is evaluated against the CURRENT desktop, so it
            // reads FALSE here whenever the window's own desktop differs from the
            // one just switched to — even though the screen IS autotile on the
            // window's real desktop. The old code took that false reading as
            // "window moved to a non-autotile screen" and removed it from its
            // (still-live, off-desktop) TilingState, silently dropping the window
            // from that desktop's tiling so the survivors reflowed on return.
            //
            // Never migrate or remove on a same-screen focus. Defer one event
            // loop pass: revalidateWindowContext migrates ONLY if a real
            // desktop/activity move persists after the in-flight context push
            // settles, and leaves the window untouched in its owning state when
            // the screen is still non-autotile then (the window genuinely
            // belongs to another desktop — windowDesktopsChanged owns real
            // desktop moves). The map is left untouched here so the catch-scan's
            // windowOpened ghost-removal still detects a genuine move meanwhile.
            const bool alreadyCorrect = isAutotileScreen(screenId) && currentKeyForScreen(screenId) == oldKey;
            if (!alreadyCorrect) {
                QMetaObject::invokeMethod(
                    this,
                    [this, windowId, screenId]() {
                        revalidateWindowContext(windowId, screenId);
                    },
                    Qt::QueuedConnection);
            }
        } else if (isAutotileScreen(screenId)) {
            // Genuine cross-screen move to an autotile screen: migrate now. The
            // window leaves its old OUTPUT, so every other context it held
            // there goes first; then move the resolved membership via the
            // shared primitive and run autotile's own state-lifecycle
            // migration around it.
            dropFromOtherContexts(windowId, oldKey);
            m_states.migrate(windowId, oldKey, currentKeyForScreen(screenId));
            migrateWindowBetweenKeys(windowId, oldKey, screenId);
        } else if (!isKnownScreen(screenId)) {
            // The screen does not exist. Do NOTHING rather than read this as a
            // move to a non-autotile screen.
            //
            // This branch is reachable from the wire: Tiling.notifyWindowFocused
            // validates only that screenId is non-empty, and the adaptor's
            // engine lookup falls back to the first pipeline engine when no
            // engine claims the named screen. Without this guard any session-bus
            // peer could untrack an arbitrary tiled window, permanently, by
            // naming a screen that does not exist — the removal below has no
            // repair path on the focus channel. A REAL non-autotile screen is
            // known, so the genuine cross-screen move still takes the arm below.
            qCDebug(PhosphorTileEngine::lcTileEngine)
                << "Ignoring focus report for unknown screen" << screenId << "on" << windowId;
        } else {
            // Genuine cross-screen move to a non-autotile screen — remove
            // tracking entirely. Leaving a stale entry pointing at a snap screen
            // causes phantom lookups and prevents clean re-entry if the window
            // returns. Drop the per-window caches too: removeWindow()/
            // windowClosed() clear these on their paths, and a lingering
            // autotile-floated marker would keep feeding the daemon's mode-flip
            // logic while a stored min-size would survive a later re-entry stale.
            // Every other context on the old output first, with the hook
            // pairing; the resolved one is emptied by the migration below.
            dropFromOtherContexts(windowId, oldKey);
            m_states.removeWindow(windowId);
            m_windowMinSizes.remove(windowId);
            m_autotileFloatedWindows.remove(windowId);
            m_lastAppliedTileRect.remove(windowId);
            // Pending seeds and focus follow the same obligation every other
            // drop path carries (removeWindow, handoffRelease,
            // claimCrossScreenReopen). Without the focus purge, the autotile
            // screen's next applyTiling drains an entry naming a window that
            // now lives on another monitor and emits activateWindowRequested
            // for it — a focus steal with no repair path.
            purgeFromPendingOrders(windowId);
            purgePendingFocusForWindow(windowId);
            if (!oldScreen.isEmpty()) {
                migrateWindowBetweenKeys(windowId, oldKey, screenId);
            }
        }
    }

    onWindowFocused(windowId, screenId);
}

bool AutotileEngine::releaseScreenStateForTeardown(const PhosphorEngine::TilingStateKey& key,
                                                   PhosphorTiles::TilingState* state, QStringList& releasedWindows,
                                                   bool clearScreenOrderMaps)
{
    const QString& screenId = key.screenId;
    // Snapshot each window's autotile slot into the unified record BEFORE the
    // PhosphorTiles::TilingState is torn down — the record is the SINGLE
    // source of truth for cross-mode state (no parallel saved-floating set).
    // capturePlacement records a USER float as floating and a tiled/overflow
    // window as tiled (so it re-tiles on re-entry); the shared free geometry
    // rides from the engine's own float-back cache.
    const QStringList tiled = state->tiledWindows();
    const QStringList floated = state->floatingWindows();
    // The return feeds the callers' placementChanged emission. That signal
    // describes the LIVE OCCUPANCY release (windows leaving the tiling), so
    // it is membership-based BY CONTRACT — it must fire even when the durable
    // record is already content-identical (pinned by
    // testMinimizedFloatDoesNotReplaceTiledPlacementOnTeardown), and a
    // tracker-less engine still released its windows.
    const bool releasedAny = !tiled.isEmpty() || !floated.isEmpty();
    if (m_windowTracker) {
        // Two passes instead of `floated + tiled` — this runs once per
        // context in the orphaned-VS teardown loop and the concatenation
        // would allocate a temporary list each time.
        // Against THIS state, not the window's primary: a window present on
        // several desktops captures the slot of the context being torn down,
        // and its primary's state may already be gone earlier in the same
        // sweep (the orphaned-output teardown visits every context of a
        // screen).
        // When a virtual-screen split, unsplit or re-split replaced key.screenId
        // with one or more live screens on the same physical monitor, migration
        // has already moved existing placement records onto the live screen.
        // Recording key.screenId verbatim would call moveToScreen(deadScreen) ->
        // forgetPlaces() (wiping multi-desktop placeByContext / zonesByDesktop
        // across all engines) and leave p.screenId pointing at the dead screen.
        const QStringList effectiveScreens = m_screenManager ? m_screenManager->effectiveScreenIds() : QStringList{};
        QStringList samePhysicalLiveScreens;
        if (m_screenManager && !effectiveScreens.contains(key.screenId)) {
            for (const QString& sid : effectiveScreens) {
                if (PhosphorIdentity::VirtualScreenId::samePhysical(sid, key.screenId)) {
                    samePhysicalLiveScreens.append(sid);
                }
            }
        }
        const auto resolveReplacedScreen = [&](const QString& wid,
                                               const std::optional<PhosphorEngine::WindowPlacement>& stored) {
            const QString wtsScreen = m_windowTracker->screenForWindow(wid);
            if (samePhysicalLiveScreens.contains(wtsScreen)) {
                return wtsScreen;
            }
            if (stored) {
                for (const QString& cand : std::as_const(samePhysicalLiveScreens)) {
                    if (stored->freeGeometryByScreen.value(cand).isValid()) {
                        return cand;
                    }
                }
            }
            if (PhosphorIdentity::VirtualScreenId::isVirtual(key.screenId) && samePhysicalLiveScreens.size() > 1) {
                const int oldIdx = PhosphorIdentity::VirtualScreenId::extractIndex(key.screenId);
                QString best = samePhysicalLiveScreens.constFirst();
                int bestDist = std::abs(PhosphorIdentity::VirtualScreenId::extractIndex(best) - oldIdx);
                for (const QString& cand : std::as_const(samePhysicalLiveScreens)) {
                    const int dist = std::abs(PhosphorIdentity::VirtualScreenId::extractIndex(cand) - oldIdx);
                    if (dist < bestDist) {
                        bestDist = dist;
                        best = cand;
                    }
                }
                return best;
            }
            return samePhysicalLiveScreens.constFirst();
        };
        const auto captureAll = [this, &key, &samePhysicalLiveScreens,
                                 &resolveReplacedScreen](const QStringList& wids) {
            for (const QString& wid : wids) {
                auto rec = capturePlacementForKey(wid, key);
                if (!rec) {
                    continue;
                }
                if (!samePhysicalLiveScreens.isEmpty()) {
                    const auto stored = m_windowTracker->placementStore().peekExact(wid);
                    if (stored && samePhysicalLiveScreens.contains(stored->screenId)) {
                        rec->screenId = stored->screenId;
                    } else if (!stored || stored->screenId.isEmpty()) {
                        rec->screenId = resolveReplacedScreen(wid, stored);
                    }
                }
                m_windowTracker->recordPlacement(*rec);
            }
        };
        captureAll(floated);
        captureAll(tiled);
    }
    // The overflow marks stay: capturePlacement tells an overflow float from one
    // of the user by them, and the other contexts of the screen still need theirs.
    // The caller drops those of the states that are gone after all captures.
    releasedWindows.append(tiled);
    releasedWindows.append(floated);
    // The min-size cache leaves with the tracking, exactly as it does in
    // handoffRelease and windowFocused's off-autotile arm: entries are
    // SCREEN-CAPPED by storeWindowMinSize, so a released window that returns
    // (re-enable, replug, another output) would otherwise be laid out against
    // a cap computed for the screen it just left. The effect re-reports a
    // live min size with every re-announce, so nothing is lost.
    //
    // The other two per-window caches deliberately stay: m_lastAppliedTileRect
    // is the float-back poison guard for windows that are still OPEN here (see
    // its member doc), and m_autotileFloatedWindows must survive until the
    // daemon's windowsReleased handler has read isModeSpecificFloated — that
    // handler is the marker's consumer and clears it per window.
    // Over this state's own two lists, not the caller's accumulator — that
    // one spans every state torn down in the same sweep.
    // A maximize leaves with the tracking too: a window that returns is
    // tiled again from its plain tile, as after any other release.
    // They are values of the window. The maximize ends with the last tile.
    // The minimum and a maximize that waits for the end of a float stay while
    // another desktop holds the window. A sweep visits the desktops of a
    // window in any order, and the memberships go after it.
    const auto isHeldElsewhere = [&](const QString& windowId, bool asTile) {
        return std::ranges::any_of(m_states.membershipsForWindow(windowId), [&](const TilingStateKey& other) {
            const PhosphorTiles::TilingState* const held = other != key ? m_states.stateForKey(other) : nullptr;
            return held && held->containsWindow(windowId) && !(asTile && held->isFloating(windowId));
        });
    };
    for (const QString& windowId : tiled) {
        if (!isHeldElsewhere(windowId, /*asTile=*/true)) {
            m_maximizedToEdgesWindows.remove(windowId);
            m_lastAppliedMaximizedToEdges.remove(windowId);
        }
        if (!isHeldElsewhere(windowId, /*asTile=*/false)) {
            m_maximizedBeforeFloat.remove(windowId);
        }
    }
    for (const QString& windowId : floated) {
        // The window can have been a tile on a desktop that went before.
        if (m_states.membershipsForWindow(windowId).size() > 1 && !isHeldElsewhere(windowId, /*asTile=*/false)) {
            m_maximizedBeforeFloat.remove(windowId);
        }
    }
    for (const QStringList& windows : {tiled, floated}) {
        for (const QString& windowId : windows) {
            if (!isHeldElsewhere(windowId, /*asTile=*/false)) {
                m_windowMinSizes.remove(windowId);
            }
        }
    }
    // SCREEN-keyed, not context-keyed, so they only go when the whole screen
    // does. A context-scoped prune on a surviving screen (removed desktop or
    // activity) passes false: the seed order in flight belongs to the screen,
    // and dropping it would leave a parallel mode transition inserting its
    // windows in arbitrary order.
    if (clearScreenOrderMaps) {
        m_pendingInitialOrders.remove(screenId);
        m_pendingOrderGeneration.remove(screenId);
        m_strictInitialOrderScreens.remove(screenId);
        m_pendingInitialFocus.remove(screenId);
    }
    state->deleteLater();
    return releasedAny;
}

void AutotileEngine::forgetReleasedWindowValues(const QString& windowId, bool wasTile)
{
    m_windowMinSizes.remove(windowId);
    if (wasTile) {
        m_maximizedToEdgesWindows.remove(windowId);
        m_lastAppliedMaximizedToEdges.remove(windowId);
        m_maximizedBeforeFloat.remove(windowId);
    }
}

void AutotileEngine::migrateWindowBetweenKeys(const QString& windowId, const TilingStateKey& oldKey,
                                              const QString& newScreenId)
{
    PhosphorTiles::TilingState* oldState = m_states.stateForKey(oldKey);
    if (!oldState || !oldState->containsWindow(windowId)) {
        return;
    }
    // Capture the float state BEFORE the source drops the window: the re-add
    // below must carry it across (see MigrationArrival). Reading it after the
    // removal is impossible — no state holds the window in between.
    const bool wasFloating = oldState->isFloating(windowId);
    const bool isEngineFloat = oldState->isEngineFloat(windowId) || m_overflow.isOverflowIn(windowId, oldKey);
    // Use the algorithm's lifecycle hook for clean removal (e.g.
    // dwindle-memory updates its split tree) — mirrors windowOpened's
    // migration path.
    PhosphorTiles::TilingAlgorithm* oldAlgo = effectiveAlgorithm(oldKey.screenId);
    if (oldAlgo && oldAlgo->supportsLifecycleHooks()) {
        const int idx = oldState->tiledWindowIndex(windowId);
        if (idx >= 0) {
            oldAlgo->onWindowRemoved(oldState, idx);
        }
    }
    oldState->removeWindow(windowId);
    dropWaitingSplitShare(oldKey, windowId);
    // Only the mark of the context the window left. A move to another
    // desktop of the same screen keeps the marks of its other desktops, and
    // a move to another screen released those contexts before this call.
    if (m_overflow.isOverflowIn(windowId, oldKey)) {
        m_overflow.clearOverflowIn(windowId, oldKey);
    }
    qCInfo(PhosphorTileEngine::lcTileEngine)
        << "Window" << windowId << "moved from" << oldKey.screenId << "to" << newScreenId << "- migrating";
    // Close the hole the departing window left on the SOURCE screen — the
    // destination's own insert schedules a retile there, but nothing else
    // retiles the source (mirrors windowOpened's migration path). That retile
    // relayouts the screen's CURRENT context; a departure from a background
    // one is remembered and retiled when the context comes back on screen.
    scheduleRetileForScreen(oldKey.screenId);
    if (oldKey != currentKeyForScreen(oldKey.screenId)) {
        noteBackgroundChange(oldKey);
    }
    if (isAutotileScreen(newScreenId)) {
        // Re-add to the new screen's normal flow (will be overflow-checked
        // on next retile). Mark the re-add as a migration ARRIVAL for the
        // duration of this synchronous call so insertWindow carries the
        // window's live float state across instead of re-deriving it from the
        // open-time float rule. Scope-guarded: the marker describes this one
        // re-add and must not leak into a later open, and onWindowAdded runs the
        // daemon-injected float predicate and emits into daemon slots inside the
        // window.
        QScopeGuard clearArrival([this] {
            m_migrationArrival.reset();
        });
        m_migrationArrival = MigrationArrival{windowId, wasFloating, isEngineFloat};
        onWindowAdded(windowId);
    }
    // Re-adding on a non-autotile destination would route through
    // screenForWindow()'s primary-screen fallback and re-tile a window that
    // just left autotile — the cross-engine misroute class the tracking
    // removal exists to prevent.
}

void AutotileEngine::revalidateWindowContext(const QString& windowId, const QString& screenId)
{
    // Deferred half of windowFocused's context-only key-delta handling. By
    // now any context push that was in flight when the focus event arrived
    // has been processed, so a persisting mismatch means the window REALLY
    // moved desktop/activity (the catch-scan race the full-key migration
    // exists for), not that the focus outran the push.
    const auto trackedKey = m_states.windowKey(windowId);
    if (!trackedKey || !isAutotileScreen(screenId)) {
        return; // closed / untracked / screen left autotile meanwhile
    }
    const TilingStateKey oldKey = *trackedKey;
    if (oldKey.screenId != screenId) {
        return; // a genuine cross-screen event superseded this re-check
    }
    const TilingStateKey newKey = currentKeyForScreen(screenId);
    if (newKey == oldKey) {
        return; // the context push arrived — nothing actually moved
    }
    // A window present on several desktops already holds its place here (its
    // primary resolves to the context in view), and one the membership pass
    // would refuse to adopt (sticky under RestoreOnly / IgnoreAll) must not
    // be yanked into this desktop's layout by a focus report either: the
    // migration would take it out of the desktop it was tiled on and the
    // pass would never put it back.
    if (m_states.hasMembership(windowId, newKey) || !shouldTileWindow(windowId)) {
        return;
    }
    if (isWindowOnContexts(windowId, {oldKey, newKey})) {
        // The window did not leave its other desktop. It gets a place here
        // too. The end of a minimize gives a minimized window its place.
        if (!isMinimizedOrSuspended(windowId) && adoptIntoContext(windowId, newKey)) {
            scheduleRetileForScreen(screenId);
            onWindowFocused(windowId);
        }
        return;
    }
    // Move the reverse-map entry via the shared primitive, then run autotile's
    // own state-lifecycle migration (remove-from-old + retile) around it.
    m_states.migrate(windowId, oldKey, newKey);
    migrateWindowBetweenKeys(windowId, oldKey, screenId);
    // Re-record focus on the DESTINATION state: the original focus event
    // ran onWindowFocused against the old key, and the migration's
    // removeWindow just cleared that marker — without this, the window the
    // user is actively focused on stays unmarked in its owning state until
    // the next activation (mirrors the pre-deferral ordering, harmless
    // no-op when nothing relies on it).
    onWindowFocused(windowId);
}

// ═══════════════════════════════════════════════════════════════════════════════
// Private slot event handlers
// ═══════════════════════════════════════════════════════════════════════════════

void AutotileEngine::onWindowAdded(const QString& windowId)
{
    const QString screenId = screenForWindow(windowId);
    // Computed before the gate below, which exempts an arrival from the
    // tileability half.
    const bool isMigrationArrival = m_migrationArrival && m_migrationArrival->windowId == windowId;
    // The two disjuncts are NOT symmetric for an arrival, so they are not
    // exempted together:
    //
    // isAutotileScreen stays unconditional. It asks whether the DESTINATION can
    // hold a tile at all, which an arrival can never make true by itself — and
    // migrateWindowBetweenKeys only re-adds under its own isAutotileScreen check
    // on the same screen id (the reverse map is re-pointed at the destination
    // before the re-add, so screenForWindow returns it here), so an arrival
    // cannot reach this line with a non-autotile screen. Exempting it would buy
    // nothing and would drop the guard against ever tiling onto a snap screen.
    //
    // shouldTileWindow IS exempted for an arrival: the source state has already dropped the window, so refusing here
    // strands it — removed from the source, keyed to the destination, present in
    // neither, and isWindowTiled() then reports a phantom tile forever. An
    // arrival's tileability was already settled on the source (a sticky window
    // tiled there under TreatAsNormal, or before the user made it sticky, stays
    // tiled here), its float half is carried across by insertShouldFloat, and
    // applyTiling's overflow pass floats out whatever the destination cannot
    // hold. Screens that must turn an arrival away have to refuse BEFORE the
    // removal, which is what NavigationController::crossOutputMove's
    // pre-mutation shouldTileWindow check does on the proactive path.
    if (!isAutotileScreen(screenId) || (!isMigrationArrival && !shouldTileWindow(windowId))) {
        qCDebug(PhosphorTileEngine::lcTileEngine) << "onWindowAdded: skipping" << windowId << "screen=" << screenId
                                                  << "isAutotile=" << isAutotileScreen(screenId);
        // windowOpened keys the reverse map BEFORE calling in here, so this
        // return has to sweep that key exactly as claimCrossScreenReopen
        // sweeps its own — otherwise isWindowTracked
        // answers true for a window no TilingState holds, the daemon's float
        // dispatch skips the adoption handoff, and setWindowFloat writes into a
        // state that ignores it. That is the #1028 stranding, reached through
        // this gate rather than the cap gate that used to sit below.
        //
        // The membership test is LOAD-BEARING, not defensive. shouldTileWindow
        // answers false for a window floating in a current-context state, which
        // is every window the overflow pass floated out — so those windows take
        // this same return on their next re-announce. An unconditional sweep
        // here would untrack every one of them.
        if (const auto heldKey = m_states.windowKey(windowId)) {
            const PhosphorTiles::TilingState* held = m_states.stateForKey(*heldKey);
            if (!held || !held->containsWindow(windowId)) {
                sweepPhantomTracking(windowId);
            }
        }
        // A window the membership reconcile already adopted here as a FLOAT
        // (its own desktop edit pushed the metadata first) takes this return,
        // because shouldTileWindow refuses a current-context float. It is still
        // an arrival the user is looking at, focused like a floating open
        // (F583). isAutotileScreen first, so no state is made for a screen
        // another engine owns.
        if (isAutotileScreen(screenId) && openFocusEligible() && m_config && m_config->focusNewWindows) {
            if (const PhosphorTiles::TilingState* current = m_states.stateForKey(currentKeyForScreen(screenId));
                current && current->containsWindow(windowId)) {
                requestPostRetileFocus(screenId, windowId);
                scheduleRetileForScreen(screenId);
            }
        }
        // Such a float takes the focus seed too.
        if (isAutotileScreen(screenId)) {
            if (PhosphorTiles::TilingState* const current = m_states.stateForKey(currentKeyForScreen(screenId));
                current && current->containsWindow(windowId) && applyInitialFocus(current, screenId, windowId)) {
                scheduleRetileForScreen(screenId);
            }
        }
        return;
    }

    // Complete an in-flight overflow move when the window arrives off its source surface.
    // Ignore source-surface re-announces while the async compositor move is still in flight.
    QString effectiveScreenId = screenId;
    if (const auto pendingIt = m_pendingOverflowMoves.constFind(windowId);
        pendingIt != m_pendingOverflowMoves.constEnd()) {
        const PendingOverflowMove pending = pendingIt.value();
        const int curDesktop = currentKeyForScreen(screenId).desktop;
        if (screenId == pending.sourceScreenId && curDesktop == pending.sourceDesktop) {
            sweepPhantomTracking(windowId);
            return;
        }
        m_pendingOverflowMoves.remove(windowId);
        if (pending.minSize.isValid() && !m_windowMinSizes.contains(windowId)) {
            m_windowMinSizes.insert(windowId, pending.minSize);
        }
        if (!pending.isDesktopMove && PhosphorIdentity::VirtualScreenId::isVirtual(pending.targetScreenId)
            && PhosphorIdentity::VirtualScreenId::samePhysical(screenId, pending.targetScreenId)
            && screenId != pending.targetScreenId && isAutotileScreen(pending.targetScreenId)) {
            m_states.removeMembership(windowId, currentKeyForScreen(screenId));
            effectiveScreenId = pending.targetScreenId;
            m_states.addMembership(windowId, currentKeyForScreen(effectiveScreenId));
        }
    } else if (!m_migrationArrival.has_value() && openFocusEligible() && tryOverflowMove(windowId, screenId)) {
        return;
    }

    // No cap gate here. The cap is enforced by applyTiling's overflow pass,
    // which floats everything past effectiveMaxWindows back out; under
    // Unlimited the only ceiling left is MaxZones, which that pass still
    // applies.
    // Refusing the window here instead delivered neither: the open was dropped
    // on the floor, so an over-cap window was left unmanaged (not tiled, not
    // floated, just wherever KWin put it) and — because windowOpened keys the
    // reverse map BEFORE this call — it also left a phantom key behind.
    // isWindowTracked then answered true for a window no TilingState held, so
    // the daemon's float dispatch skipped the adoption handoff and drove
    // setWindowFloat straight into a state that silently ignored it: the
    // minimize float and the unminimize unfloat both became no-ops, the effect's
    // float cache latched at "floating" for the rest of the session, and
    // focus-follows-mouse (which pauses while the active window floats) died
    // with it. Admitting the window and letting the overflow pass decide is the
    // behavior AutotileConfig::overflowBehavior documents, and it is what a
    // migration arrival has always done.
    PhosphorTiles::TilingState* state = tilingStateForScreen(effectiveScreenId);
    const bool inserted = insertWindow(windowId, effectiveScreenId);

    if (inserted) {
        emitInsertFloatStateSync(windowId, effectiveScreenId);
    }

    // A re-placement (a daemon-restart re-announce, a catch-scan or unminimize
    // re-add) never takes focus: "Focus new windows" focuses genuine opens only.
    // A window the membership reconcile already adopted into this context (its
    // own desktop or activity edit pushed the metadata first) is held here, not
    // inserted, and is still an arrival the user is looking at (F583). Only the
    // effect's in-view arrival sends an eligible open for a held window.
    const bool adoptedArrival = !inserted && state && state->containsWindow(windowId);
    if ((inserted || adoptedArrival) && openFocusEligible() && m_config && m_config->focusNewWindows) {
        // Defer focus until after applyTiling emits windowsTiled. The KWin effect's
        // onComplete raises windows in tiling order; emitting focus before retile
        // causes the raise loop to bury the new window behind existing ones.
        m_pendingFocusByScreen.insert(effectiveScreenId, windowId);
        if (adoptedArrival) {
            // The adopt's own retile may already have run.
            scheduleRetileForScreen(effectiveScreenId);
        }
    }

    // Replay a focus notification that arrived before this window was tracked (see
    // m_pendingFocusReseed). Seed the focus state directly rather than
    // re-entering onWindowFocused: the scheduleRetileForScreen() below already
    // reflows the screen, and a focus-driven layout (Theater) reads focusedIndex
    // from focusedWindow() at that retile — so seeding here lands the spotlight on
    // the pre-restart active window without a second, competing retile.
    if (inserted && windowId == m_pendingFocusReseed.windowId) {
        m_pendingFocusReseed = {};
        // The report is newer than the seed: setInitialFocusedWindow drops an
        // older one for its screen.
        m_pendingInitialFocus.remove(effectiveScreenId);
        m_activeScreen = effectiveScreenId;
        if (state) {
            state->setFocusedWindow(windowId);
        }
    }

    // Before the retile, as the replay above, and also for a window that the
    // state already held.
    if (state && state->containsWindow(windowId) && applyInitialFocus(state, effectiveScreenId, windowId)
        && !inserted) {
        scheduleRetileForScreen(effectiveScreenId);
    }

    if (inserted) {
        // Notify algorithm via lifecycle hook before retile
        notifyAlgorithmWindowAdded(state, effectiveScreenId, windowId);
        scheduleRetileForScreen(effectiveScreenId);
    }
}

bool AutotileEngine::hasPendingOverflowMove(const QString& rawWindowId) const
{
    return m_pendingOverflowMoves.contains(canonicalizeForLookup(rawWindowId));
}

bool AutotileEngine::tryOverflowMove(const QString& windowId, const QString& screenId)
{
    if (windowId.isEmpty() || screenId.isEmpty() || !m_crossSurfaceResolver) {
        return false;
    }

    const PhosphorTiles::AutotileOverflowBehavior effectiveBehavior =
        m_configResolver ? m_configResolver->effectiveOverflowBehavior(screenId) : m_config->overflowBehavior;
    PhosphorEngine::OverflowMoveMode moveMode = PhosphorEngine::OverflowMoveMode::None;
    switch (effectiveBehavior) {
    case PhosphorTiles::AutotileOverflowBehavior::NextScreen:
        moveMode = PhosphorEngine::OverflowMoveMode::NextScreen;
        break;
    case PhosphorTiles::AutotileOverflowBehavior::NextDesktop:
        moveMode = PhosphorEngine::OverflowMoveMode::NextDesktop;
        break;
    case PhosphorTiles::AutotileOverflowBehavior::NextScreenThenDesktop:
        moveMode = PhosphorEngine::OverflowMoveMode::NextScreenThenDesktop;
        break;
    case PhosphorTiles::AutotileOverflowBehavior::Float:
    case PhosphorTiles::AutotileOverflowBehavior::Unlimited:
        return false;
    }

    const TilingStateKey sourceKey = currentKeyForScreen(screenId);
    const PhosphorTiles::TilingState* sourceState = m_states.stateForKey(sourceKey);
    if (!sourceState || sourceState->containsWindow(windowId)) {
        return false;
    }

    const int sourceCap = std::min(effectiveMaxWindows(screenId), PhosphorTiles::AutotileDefaults::MaxZones);
    if (sourceState->tiledWindowCount() < sourceCap) {
        return false;
    }

    // Windows matched by a Float rule float in place instead of moving for overflow.
    if (insertShouldFloat(windowId, screenId)) {
        return false;
    }

    PhosphorEngine::OverflowQuery query;
    query.sourceScreenId = screenId;
    query.sourceDesktop = sourceKey.desktop;
    query.sourceActivity = sourceKey.activity;
    query.sourceMode = PhosphorEngine::OverflowSurfaceMode::Autotile;
    query.behavior = moveMode;

    const auto deskCtx = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    query.sticky =
        (m_windowTracker && m_windowTracker->isWindowSticky(windowId)) || (deskCtx && deskCtx->sticky.value_or(false));
    query.multiDesktop = deskCtx && deskCtx->virtualDesktops.size() > 1;
    query.transient = m_windowRegistry && m_windowRegistry->isTransientOrFullscreen(windowId);
    query.fullscreen = query.transient;
    query.ruleRouted = isWindowRuleRouted(windowId, screenId);
    if (m_windowTracker) {
        const auto& store = m_windowTracker->placementStore();
        const bool exactRestored = placedByPreviousLineage(store, windowId);
        // Mirror WindowPlacementStore::acceptsReopen: only a restorable floating
        // record on this screen is consumed by takeForReopen in insertWindow().
        // Matching stateTiled() here would suppress overflow moves for every
        // subsequent window of an app after any tiled instance of it closed.
        const bool fifoRestored =
            store
                .peekForReclaim(windowId, currentAppIdFor(windowId),
                                [&](const PhosphorEngine::WindowPlacement& p) {
                                    if (!p.screenId.isEmpty() && p.screenId != screenId) {
                                        return false;
                                    }
                                    const auto slot = p.slotFor(PhosphorEngine::WindowPlacement::autotileEngineId());
                                    if (slot.state != PhosphorEngine::WindowPlacement::stateFloating()) {
                                        return false;
                                    }
                                    const bool sameInstance =
                                        PhosphorIdentity::WindowId::sameWindowInstance(p.windowId, windowId);
                                    // insertWindow's reopen refuses another
                                    // window's engine float (fallbackUserFloatsOnly).
                                    if (!sameInstance && slot.engineDecided) {
                                        return false;
                                    }
                                    return sameInstance
                                        || p.floatsAnotherWindow(PhosphorEngine::WindowPlacement::autotileEngineId());
                                })
                .has_value();
        query.restored = exactRestored || fifoRestored;
    }
    query.alreadyMoved = m_overflowMovedWindows.contains(windowId);

    const auto pendingCountFor = [&](const QString& candScreen, int candDesktop) -> int {
        int count = 0;
        for (const PendingOverflowMove& pending : std::as_const(m_pendingOverflowMoves)) {
            if (pending.targetScreenId == candScreen && pending.targetDesktop == candDesktop) {
                ++count;
            }
        }
        return count;
    };

    const auto modeFor = [&](const QString& candScreen, int candDesktop) -> PhosphorEngine::OverflowSurfaceMode {
        const TilingStateKey candKey{candScreen, candDesktop, sourceKey.activity};
        if (contextRunsAutotile(candKey)) {
            return PhosphorEngine::OverflowSurfaceMode::Autotile;
        }
        if (m_layoutManager) {
            const auto m = m_layoutManager->modeForScreen(candScreen, candDesktop, sourceKey.activity);
            if (m == PhosphorZones::AssignmentEntry::Mode::Scrolling) {
                return PhosphorEngine::OverflowSurfaceMode::Scrolling;
            }
            if (m == PhosphorZones::AssignmentEntry::Mode::Autotile && !m_contextModeResolver) {
                return PhosphorEngine::OverflowSurfaceMode::Autotile;
            }
        }
        return PhosphorEngine::OverflowSurfaceMode::Snapping;
    };

    const auto capForContext = [&](const QString& candScreen, int candDesktop) -> int {
        int cap = effectiveMaxWindows(candScreen);
        if (m_layoutManager && candDesktop != currentKeyForScreen(candScreen).desktop
            && cap != PhosphorTiles::AutotileDefaults::UnlimitedMaxWindowsSentinel
            && (!m_configResolver
                || !m_configResolver->hasPerScreenOverride(candScreen, PhosphorEngine::PerScreenKeys::MaxWindows))) {
            const QString desktopAlgo =
                m_layoutManager->tilingAlgorithmForScreen(candScreen, candDesktop, sourceKey.activity);
            if (!desktopAlgo.isEmpty()) {
                if (desktopAlgo == m_algorithmId) {
                    cap = m_config->maxWindows;
                } else if (const auto saved = savedMaxWindowsForAlgorithm(desktopAlgo)) {
                    cap = qBound(PhosphorTiles::AutotileDefaults::MinMaxWindows, *saved,
                                 PhosphorTiles::AutotileDefaults::MaxMaxWindows);
                } else if (auto* algo = algorithmRegistry() ? algorithmRegistry()->algorithm(desktopAlgo) : nullptr) {
                    auto* globalAlgo = algorithmRegistry() ? algorithmRegistry()->algorithm(m_algorithmId) : nullptr;
                    if (!globalAlgo || m_config->maxWindows == globalAlgo->defaultMaxWindows()) {
                        cap = algo->defaultMaxWindows();
                    } else {
                        cap = m_config->maxWindows;
                    }
                }
            }
        }
        return std::min(cap, PhosphorTiles::AutotileDefaults::MaxZones);
    };

    if (moveMode == PhosphorEngine::OverflowMoveMode::NextScreen
        || moveMode == PhosphorEngine::OverflowMoveMode::NextScreenThenDesktop) {
        const QStringList otherScreens =
            PhosphorEngine::wrappedScreensAfter(m_crossSurfaceResolver->orderedScreens(), screenId);
        query.screenCandidates.reserve(otherScreens.size());
        for (const QString& candScreen : otherScreens) {
            const TilingStateKey candKey = currentKeyForScreen(candScreen);
            const PhosphorTiles::TilingState* candState = m_states.stateForKey(candKey);
            const int candCap = capForContext(candScreen, candKey.desktop);
            const int candCount =
                (candState ? candState->tiledWindowCount() : 0) + pendingCountFor(candScreen, candKey.desktop);
            query.screenCandidates.append(PhosphorEngine::OverflowCandidate{
                .screenId = candScreen,
                .desktop = candKey.desktop,
                .activity = candKey.activity,
                .mode = modeFor(candScreen, candKey.desktop),
                .hasRoom = candCount < candCap,
                .excluded = isOverflowTargetExcluded(windowId, candScreen, candKey.desktop, candKey.activity),
            });
        }
    }

    if ((moveMode == PhosphorEngine::OverflowMoveMode::NextDesktop
         || moveMode == PhosphorEngine::OverflowMoveMode::NextScreenThenDesktop)
        && !m_context.hasStickyPin(screenId)) {
        const QList<int> otherDesktops = PhosphorEngine::wrappedDesktopsAfter(
            m_crossSurfaceResolver->orderedDesktopsForScreen(screenId), sourceKey.desktop);
        query.desktopCandidates.reserve(otherDesktops.size());
        for (int candDesktop : otherDesktops) {
            const TilingStateKey candKey{screenId, candDesktop, sourceKey.activity};
            const PhosphorTiles::TilingState* candState = m_states.stateForKey(candKey);
            const int candCap = capForContext(screenId, candDesktop);
            const int candCount =
                (candState ? candState->tiledWindowCount() : 0) + pendingCountFor(screenId, candDesktop);
            query.desktopCandidates.append(PhosphorEngine::OverflowCandidate{
                .screenId = screenId,
                .desktop = candDesktop,
                .activity = sourceKey.activity,
                .mode = modeFor(screenId, candDesktop),
                .hasRoom = candCount < candCap,
                .excluded = isOverflowTargetExcluded(windowId, screenId, candDesktop, sourceKey.activity),
            });
        }
    }

    const PhosphorEngine::OverflowDecision decision = PhosphorEngine::resolveOverflowTarget(query);
    if (!decision.shouldMove) {
        qCInfo(PhosphorTileEngine::lcTileEngine) << "onWindowAdded: overflow move found no free target for" << windowId
                                                 << "on" << screenId << "— floating on source";
        return false;
    }

    // Capture minimum size before sweepPhantomTracking clears m_windowMinSizes,
    // so same-physical virtual-screen arrivals and re-opens keep their constraint.
    const QSize preservedMinSize = m_windowMinSizes.value(windowId);

    // Remove the temporary reverse-map membership windowOpened added so the
    // source surface stays completely untouched and OverflowManager records nothing.
    sweepPhantomTracking(windowId);

    m_pendingOverflowMoves.insert(windowId,
                                  PendingOverflowMove{
                                      .sourceScreenId = screenId,
                                      .sourceDesktop = sourceKey.desktop,
                                      .targetScreenId = decision.targetScreenId,
                                      .targetDesktop = decision.targetDesktop,
                                      .isDesktopMove = decision.isDesktopMove,
                                      .minSize = preservedMinSize,
                                  });
    m_overflowMovedWindows.insert(windowId);

    const bool followWindow = autotileSettings() ? autotileSettings()->autotileOverflowFollowWindow() : false;
    qCInfo(PhosphorTileEngine::lcTileEngine)
        << "onWindowAdded: overflow move" << windowId << "from" << screenId << "desktop" << sourceKey.desktop << "to"
        << decision.targetScreenId << "desktop" << decision.targetDesktop << "desktopMove=" << decision.isDesktopMove
        << "follow=" << followWindow;
    Q_EMIT overflowMoveRequested(windowId, screenId, decision.targetScreenId, decision.targetDesktop,
                                 decision.isDesktopMove, followWindow);
    return true;
}

void AutotileEngine::clearOverflowTracking(const QString& windowId)
{
    if (windowId.isEmpty()) {
        return;
    }
    const QString canonical = canonicalizeForLookup(windowId);
    m_pendingOverflowMoves.remove(canonical);
    m_overflowMovedWindows.remove(canonical);
    m_pendingOverflowMoves.remove(windowId);
    m_overflowMovedWindows.remove(windowId);
}

void AutotileEngine::cancelPendingOverflowMoveToFloat(const QString& windowId, const PendingOverflowMove& pending)
{
    if (windowId.isEmpty() || pending.sourceScreenId.isEmpty()) {
        return;
    }
    const int srcDesktop =
        pending.sourceDesktop >= 1 ? pending.sourceDesktop : currentKeyForScreen(pending.sourceScreenId).desktop;
    const TilingStateKey srcKey{pending.sourceScreenId, srcDesktop, currentActivity()};
    if (!contextRunsAutotile(srcKey)) {
        return;
    }
    PhosphorTiles::TilingState* state = tilingStateForKey(srcKey);
    if (!state) {
        return;
    }
    m_states.addMembership(windowId, srcKey);
    if (!state->containsWindow(windowId)) {
        state->addWindow(windowId);
    }
    state->setFloating(windowId, true);
    // It floats because it does not fit, not because the user asked. The mark
    // brings it back when room opens, and its record says tiled.
    m_overflow.markOverflow(windowId, srcKey);
    m_autotileFloatedWindows.insert(windowId);
    Q_EMIT windowFloatingStateSynced(windowId, true, pending.sourceScreenId);
}

void AutotileEngine::cancelPendingOverflowMovesForRemovedScreens(const QSet<QString>& removedScreens)
{
    if (removedScreens.isEmpty() || m_pendingOverflowMoves.isEmpty()) {
        return;
    }
    const auto matchesAny = [&removedScreens](const QString& screenId) {
        if (removedScreens.contains(screenId)) {
            return true;
        }
        for (const QString& removed : removedScreens) {
            if (!removed.isEmpty() && !PhosphorIdentity::VirtualScreenId::isVirtual(removed)
                && PhosphorIdentity::VirtualScreenId::samePhysical(screenId, removed)) {
                return true;
            }
        }
        return false;
    };
    QList<std::pair<QString, PendingOverflowMove>> canceled;
    for (auto it = m_pendingOverflowMoves.begin(); it != m_pendingOverflowMoves.end();) {
        if (matchesAny(it.value().sourceScreenId)) {
            it = m_pendingOverflowMoves.erase(it);
        } else if (matchesAny(it.value().targetScreenId)) {
            canceled.append({it.key(), it.value()});
            it = m_pendingOverflowMoves.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& [wid, pending] : std::as_const(canceled)) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "cancelPendingOverflowMovesForRemovedScreens: target screen" << pending.targetScreenId
            << "removed, floating" << wid << "on" << pending.sourceScreenId;
        cancelPendingOverflowMoveToFloat(wid, pending);
    }
}

void AutotileEngine::cancelPendingOverflowMovesForDesktop(int removedDesktop)
{
    if (removedDesktop <= 0 || m_pendingOverflowMoves.isEmpty()) {
        return;
    }
    QList<std::pair<QString, PendingOverflowMove>> canceled;
    for (auto it = m_pendingOverflowMoves.begin(); it != m_pendingOverflowMoves.end();) {
        if (it.value().sourceDesktop == removedDesktop) {
            it = m_pendingOverflowMoves.erase(it);
        } else if (it.value().targetDesktop == removedDesktop) {
            canceled.append({it.key(), it.value()});
            it = m_pendingOverflowMoves.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& [wid, pending] : std::as_const(canceled)) {
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "cancelPendingOverflowMovesForDesktop: target desktop" << pending.targetDesktop << "removed, floating"
            << wid << "on" << pending.sourceScreenId;
        cancelPendingOverflowMoveToFloat(wid, pending);
    }
}

void AutotileEngine::remapPendingOverflowMoves(const PhosphorEngine::DesktopRemap& remap)
{
    if (m_pendingOverflowMoves.isEmpty()) {
        return;
    }
    QList<std::pair<QString, PendingOverflowMove>> canceled;
    for (auto it = m_pendingOverflowMoves.begin(); it != m_pendingOverflowMoves.end();) {
        const int mappedTarget = remap.map(it.value().targetDesktop);
        if (mappedTarget <= 0) {
            const int mappedSource = remap.map(it.value().sourceDesktop);
            it.value().sourceDesktop = mappedSource > 0 ? mappedSource : remap.successor(it.value().sourceDesktop);
            canceled.append({it.key(), it.value()});
            it = m_pendingOverflowMoves.erase(it);
        } else {
            it.value().targetDesktop = mappedTarget;
            const int mappedSource = remap.map(it.value().sourceDesktop);
            if (mappedSource > 0) {
                it.value().sourceDesktop = mappedSource;
            } else {
                const int succ = remap.successor(it.value().sourceDesktop);
                if (succ > 0) {
                    it.value().sourceDesktop = succ;
                } else {
                    it = m_pendingOverflowMoves.erase(it);
                    continue;
                }
            }
            ++it;
        }
    }
    for (const auto& [wid, pending] : std::as_const(canceled)) {
        qCInfo(PhosphorTileEngine::lcTileEngine) << "remapPendingOverflowMoves: target desktop" << pending.targetDesktop
                                                 << "removed, floating" << wid << "on" << pending.sourceScreenId;
        cancelPendingOverflowMoveToFloat(wid, pending);
    }
}

QString AutotileEngine::removeTrackedWindowNoRetile(const QString& windowId)
{
    const QString screenId = m_states.keyForWindow(windowId).screenId;
    if (screenId.isEmpty()) {
        // A minimized strict-order placeholder is intentionally absent from
        // m_states, but its close still has to remove the pending-order entry.
        // DELIBERATELY no release/retile signaling on this path: the window
        // never occupied a tile, so there is nothing for subscribers to
        // reflow — the pending-order purge is the whole cleanup.
        removeWindow(windowId);
        return {};
    }
    // removeWindow runs the algorithm's remove hook on EVERY state holding
    // the window, resolved through its stored memberships (not
    // tilingStateForScreen, which keys on the CURRENT context and would miss
    // a background owner AND lazily create a spurious empty state).
    removeWindow(windowId);
    return screenId;
}

void AutotileEngine::onWindowRemoved(const QString& windowId)
{
    // Captured BEFORE the removal: removeWindow drops every membership, so
    // by the time the retile decision is made the keys are gone. A window
    // this engine never tracked yields no keys.
    const QList<PhosphorEngine::PlacementStateKey> removedKeys = m_states.membershipsForWindow(windowId);
    const QString screenId = removeTrackedWindowNoRetile(windowId);
    if (screenId.isEmpty()) {
        return;
    }
    qCInfo(PhosphorTileEngine::lcTileEngine) << "onWindowRemoved:" << windowId << "screen=" << screenId;
    // Background-context guard, matching ScrollEngine::windowClosed's:
    // retileAfterOperation resolves the screen's CURRENT context, so a
    // removal from another desktop's state would relayout the wrong screen's
    // stack and leave the mutated one untouched. A background context is
    // remembered as dirty and retiled when it comes back on screen; the
    // retile below runs when ANY of the window's contexts is the one in view.
    bool currentTouched = false;
    for (const PhosphorEngine::PlacementStateKey& removedKey : removedKeys) {
        if (removedKey == currentKeyForScreen(removedKey.screenId)) {
            currentTouched = true;
        } else {
            noteBackgroundChange(removedKey);
        }
    }
    if (!currentTouched) {
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "onWindowRemoved:" << windowId << "was held on background context(s) only"
            << "— skipping the current-context retile";
        return;
    }
    // Retile immediately (not deferred like onWindowAdded). Removals need instant
    // layout recalculation to avoid visible holes. Unlike additions, removals don't
    // arrive in bursts, so coalescing provides no benefit. (The batch prune path
    // in pruneStaleWindows is the exception — it retiles each affected screen once.)
    retileAfterOperation(screenId, true);
}

void AutotileEngine::onWindowFocused(const QString& windowId, const QString& screenId)
{
    PhosphorTiles::TilingState* state = stateForWindow(windowId);
    if (!state) {
        // Not an error — non-autotiled windows (dialogs, floating, etc.) report
        // focus changes too, so this is the normal case for most window activations.
        // Stash the id so that if this window is a tiled window whose tracking just
        // hasn't landed yet (daemon-restart re-announce ordering: the effect
        // re-notifies the active window during bring-up, before windowsOpenedBatch),
        // onWindowAdded can replay the focus once the window is tracked. A stash for a
        // window that never gets tiled (a genuine dialog) is inert — it only replays
        // on an exact-id add — and is overwritten by the next such notification.
        qCDebug(PhosphorTileEngine::lcTileEngine)
            << "onWindowFocused: window not tracked, stashing for reseed" << windowId;
        m_pendingFocusReseed = {windowId, screenId};
        return;
    }

    // A tracked window took focus through the normal path — any earlier stash for a
    // yet-untracked window is stale now, so drop it rather than let it replay later.
    m_pendingFocusReseed = {};

    // Track which screen has the active focus (used by tiledWindowsForFocusedScreen
    // to avoid non-deterministic QHash iteration when multiple screens have focused windows)
    const TilingStateKey windowKey = m_states.keyForWindow(windowId);
    m_activeScreen = windowKey.screenId;
    m_pendingInitialFocus.remove(windowKey.screenId);

    const QString previousFocus = state->focusedWindow();
    state->setFocusedWindow(windowId);

    // Most layouts place a window by its tiled index, so a focus change moves
    // nothing and there is no reason to recompute. Focus-driven layouts (e.g.
    // Theater) opt in via retilesOnFocusChange(): reflow when focus actually
    // moves to a different tiled window so the layout can follow it. The checks
    // are ordered cheap-first: the capability bool short-circuits before the
    // tiled membership lookup, which would otherwise run on every focus
    // change for every layout. Reflow only when the focused window is on this
    // screen's current context (retileAfterOperation keys on m_activeScreen's
    // current state, so an off-context focus event must not reflow a different
    // desktop's state) and only when the target is actually tiled (focusing a
    // floating window must not disturb the layout).
    if (previousFocus != windowId) {
        PhosphorTiles::TilingAlgorithm* algo = effectiveAlgorithm(m_activeScreen);
        if (algo && algo->retilesOnFocusChange() && windowKey == currentKeyForScreen(m_activeScreen)
            && state->tiledWindowIndex(windowId) >= 0) {
            retileAfterOperation(m_activeScreen, true);
        }
    }
}

} // namespace PhosphorTileEngine
