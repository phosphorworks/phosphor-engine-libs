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
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorIdentity/VirtualScreenId.h>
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
#include <utility>
#include <vector>

namespace PhosphorTileEngine {

bool AutotileEngine::isEnabled() const noexcept
{
    return !m_autotileScreens.isEmpty();
}

bool AutotileEngine::isAutotileScreen(const QString& screenId) const
{
    return m_autotileScreens.contains(screenId);
}

bool AutotileEngine::contextRunsAutotile(const TilingStateKey& key) const
{
    if (m_contextModeResolver) {
        return m_contextModeResolver(key.screenId, key.desktop, key.activity);
    }
    return !m_layoutManager
        || m_layoutManager->modeForScreen(key.screenId, key.desktop, key.activity)
        == PhosphorZones::AssignmentEntry::Mode::Autotile;
}

bool AutotileEngine::isActiveOnScreen(const QString& screenId) const
{
    return isAutotileScreen(screenId);
}

bool AutotileEngine::isWindowTiled(const QString& rawWindowId) const
{
    // Canonicalize for the lookup, symmetric with isWindowFloatingInAutotile() — both
    // are consulted from the same daemon mode-resolution path with the same id.
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const auto key = m_states.windowKey(windowId);
    if (!key) {
        return false;
    }
    const PhosphorTiles::TilingState* state = m_states.stateForKey(*key);
    // Membership is required, not just a live key: windowOpened keys the
    // window BEFORE onWindowAdded can refuse it (shouldTileWindow false,
    // max-windows cap), and isFloating() answers false for a window the
    // state does not hold — without the containsWindow check a refused
    // window reads as "tiled" forever and the engine-tiled predicate then
    // refuses to record its free geometry (fails closed on a free window).
    return state && state->containsWindow(windowId) && !state->isFloating(windowId);
}

bool AutotileEngine::isWindowFloatingInAutotile(const QString& rawWindowId) const
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const auto key = m_states.windowKey(windowId);
    if (!key) {
        return false;
    }
    // containsWindow for the same phantom-key reason as isWindowTiled.
    const PhosphorTiles::TilingState* state = m_states.stateForKey(*key);
    return state && state->containsWindow(windowId) && state->isFloating(windowId);
}

bool AutotileEngine::isUserFloat(const QString& rawWindowId) const
{
    const QString windowId = canonicalizeForLookup(rawWindowId);
    const auto key = m_states.windowKey(windowId);
    const PhosphorTiles::TilingState* const state = key ? m_states.stateForKey(*key) : nullptr;
    return state && state->isFloating(windowId) && !state->isEngineFloat(windowId)
        && !m_overflow.isOverflowIn(windowId, *key);
}

QStringList AutotileEngine::allFloatingWindows() const
{
    QStringList result;
    for (auto it = m_states.states().constBegin(); it != m_states.states().constEnd(); ++it) {
        if (it.value()) {
            result += it.value()->floatingWindows();
        }
    }
    return result;
}

void AutotileEngine::rotateWindows(bool clockwise, const QString& screenId)
{
    // Prefer the caller's screen: the internal m_activeScreen tracker can
    // drift when focus moves through floating, snapped, or never-tracked
    // windows (the same reason the other NavigationContext overrides pass
    // the daemon-authoritative context through). An empty id keeps the
    // tracker-resolved behavior.
    setActiveScreenHint(screenId);
    rotateWindowOrder(clockwise);
}

void AutotileEngine::setCurrentDesktop(int desktop)
{
    // The daemon pushes the initial desktop in start() BEFORE the first
    // updateEngineScreens(); that first push must NOT read as a switch — or
    // login with autotile enabled suppresses enabledChanged and the effect
    // treats the first autotileScreensChanged as a "desktop return", skipping
    // window notification to the daemon entirely. The tracker owns that
    // established-vs-switch arming; here we only log the actual change and OR the
    // armed flag into m_isDesktopContextSwitch (|= so a simultaneous activity
    // change's flag is not lost).
    const int previous = m_context.currentDesktop();
    const QList<TilingStateKey> waiting = contextsWithPendingRetile();
    const PhosphorEngine::ContextChange change = m_context.setCurrentDesktop(desktop);
    if (change.changed) {
        noteLeftWithPendingRetile(waiting);
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "Switching autotile context: desktop" << previous << "->" << desktop;
        m_isDesktopContextSwitch |= change.armSwitch;
        for (const QString& screenId : std::as_const(m_autotileScreens)) {
            retileIfDirtyBackground(screenId);
        }
    }
}

void AutotileEngine::setCurrentDesktopForScreen(const QString& screenId, int desktop)
{
    // PURE context swap — no state migration. The other desktop's TilingState for
    // this screen stays put and reappears when the screen returns to it; migrating
    // would destroy the per-desktop isolation that the (screen, desktop) keying
    // exists to provide. Arm the (global) desktop-switch flag exactly like
    // setCurrentDesktop so the effect's desktop-switch pass runs.
    const int previous = m_context.screenDesktop(screenId);
    const QList<TilingStateKey> waiting = contextsWithPendingRetile();
    const PhosphorEngine::ContextChange change = m_context.setCurrentDesktopForScreen(screenId, desktop);
    if (change.changed) {
        noteLeftWithPendingRetile(waiting);
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "Switching autotile context for screen" << screenId << "desktop" << previous << "->" << desktop;
        m_isDesktopContextSwitch |= change.armSwitch;
        retileIfDirtyBackground(screenId);
        // A pending initial order is keyed by bare SCREEN id but was probed —
        // and is consumed — against the screen's CONTEXT. A context change
        // between those two points would apply one desktop's saved order to
        // another desktop's layout, placing a window at a slot index that means
        // nothing there. Nothing else invalidates it: the seed survives its own
        // pass whenever one of its windows is still minimized, and its reaper
        // re-arms indefinitely for exactly that case, so it is not time-bounded
        // either.
        //
        // Dropped rather than re-keyed: the consumption sites resolve the
        // context themselves, so re-keying would mean re-deciding screen-vs-
        // context intent at seven call sites for the same outcome. Safe against
        // eating a live mode-transition seed, because the daemon seeds inside
        // updateEngineScreens, which runs strictly after this in the same
        // handler.
        clearPendingInitialOrder(screenId);
        // The report can name an output whose virtual screens have the seeds.
        if (!PhosphorIdentity::VirtualScreenId::isVirtual(screenId)) {
            const QStringList seeded = m_pendingInitialOrders.keys() + m_pendingInitialFocus.keys();
            for (const QString& key : seeded) {
                if (PhosphorIdentity::VirtualScreenId::samePhysical(key, screenId)) {
                    clearPendingInitialOrder(key);
                }
            }
        }
        // A window on its way back from its own workspace takes its place with
        // the switch, before the context is retiled. Every autotile screen is
        // asked, since the report can name the output of several virtual
        // screens, and only one whose context is the window's origin places it.
        if (!m_ownWorkspaceHolds.isEmpty()) {
            for (const QString& autotiled : QStringList(m_autotileScreens.cbegin(), m_autotileScreens.cend())) {
                placeReturningWindows(autotiled);
            }
        }
    }
}

void AutotileEngine::clearCurrentDesktopForScreen(const QString& screenId)
{
    m_context.clearCurrentDesktopForScreen(screenId);
}

void AutotileEngine::clearScreenScheduling(const QString& screenId)
{
    m_pendingRetileScreens.remove(screenId);
    m_retileRetryScreens.remove(screenId);
    m_retileRetryCount.remove(screenId);
    dropMinFitCapsForScreen(screenId);
    // A deferred focus request stranded by a no-op retile must not survive
    // the screen's removal: if the same screenId reconnects (re-subdivision
    // recreates vs:N ids), its first applyTiling would consume the stale
    // entry and activate a window from the previous session of that screen.
    m_pendingFocusByScreen.remove(screenId);
    // The initial-order seed, for the same reason and one the state teardown
    // cannot cover. That teardown only visits screens that HAVE a state at the
    // current key, and a screen seeded before any of its windows arrived never
    // built one — the seed probe is deliberately non-creating. So its seed used
    // to outlive its removal, and a strict order is consumed on re-entry as if
    // it were fresh.
    //
    // The reaper is not a backstop here: it re-arms itself indefinitely while
    // any seeded window still reads as minimized, so a removed screen could
    // hold a live timer chain as well as the stale order.
    clearPendingInitialOrder(screenId);
}

void AutotileEngine::clearPendingInitialOrder(const QString& screenId)
{
    m_pendingInitialOrders.remove(screenId);
    m_pendingOrderGeneration.remove(screenId);
    m_strictInitialOrderScreens.remove(screenId);
    m_pendingInitialFocus.remove(screenId);
}

void AutotileEngine::setCurrentActivity(const QString& activity)
{
    // The established-flag (owned by the tracker, not a bare empty-string
    // sentinel on the previous value) keeps the "a" -> "" -> "b" sequence — an
    // activities-service restart hiccup — armed on the "" -> "b" leg. Here we
    // only log the actual change and OR the armed flag (|= so a simultaneous
    // desktop change's flag is not lost).
    const QString previous = m_context.currentActivity();
    const QList<TilingStateKey> waiting = contextsWithPendingRetile();
    const PhosphorEngine::ContextChange change = m_context.setCurrentActivity(activity);
    if (change.changed) {
        noteLeftWithPendingRetile(waiting);
        qCInfo(PhosphorTileEngine::lcTileEngine)
            << "Switching autotile context: activity" << previous << "->" << activity;
        m_isDesktopContextSwitch |= change.armSwitch;
        for (const QString& screenId : std::as_const(m_autotileScreens)) {
            retileIfDirtyBackground(screenId);
            placeReturningWindows(screenId);
        }
        // Every screen's seed, for the reason the per-screen desktop switch
        // gives: activity is the other half of the context key, so this moves
        // every screen's context at once.
        const QStringList seeded = m_pendingInitialOrders.keys();
        for (const QString& screenId : seeded) {
            clearPendingInitialOrder(screenId);
        }
        m_pendingInitialFocus.clear();
    }
}

namespace {
// Whether `screenId` holds a non-empty state on any desktop but `desktop`. A
// screen under "virtualdesktopsonlyonprimary" has no desktop dimension, so it
// never does — which separates it from a screen the user merely happens to be
// viewing with sticky windows on it. Only the former may be pinned: the pin
// outranks the per-output desktop in currentKeyForScreen, so while it is held
// every other desktop's state on that screen is unreachable. Placeholders a
// transient lookup minted are empty, so they are not evidence.
bool hasStateOnOtherDesktop(const QHash<PhosphorEngine::PlacementStateKey, PhosphorTiles::TilingState*>& states,
                            const QString& screenId, int desktop)
{
    for (auto it = states.cbegin(); it != states.cend(); ++it) {
        if (it.key().screenId == screenId && it.key().desktop != desktop && it.value()
            && it.value()->windowCount() > 0) {
            return true;
        }
    }
    return false;
}
} // namespace

void AutotileEngine::updateStickyScreenPins(const PhosphorEngine::StickyPredicate& isSticky,
                                            PhosphorEngine::StickyPinPhase phase)
{
    // From a copy, as in retile(). The windows that a migration displaces are
    // reported after the loop: windowsReleased reaches its slots at once, and
    // one that calls setAutotileScreens replaces the set and the states.
    QStringList displacedWindows;
    QSet<QString> displacedScreens;
    const QSet<QString> screens = m_autotileScreens;
    for (const QString& screenId : screens) {
        if (!isAutotileScreen(screenId)) {
            continue;
        }
        // The host ends the drag preview of a screen that switches. On another screen, the windows of a preview are not
        // in their places, so that screen keeps its pin until the next switch.
        if (phase == PhosphorEngine::StickyPinPhase::Release && m_context.hasStickyPin(screenId) && m_dragInsertPreview
            && (m_dragInsertPreview->targetScreenId == screenId
                || (m_dragInsertPreview->hadPriorState && m_dragInsertPreview->priorKey.screenId == screenId))) {
            continue;
        }
        const auto key = currentKeyForScreen(screenId);
        const PhosphorTiles::TilingState* state = m_states.stateForKey(key);
        if (!state) {
            continue;
        }

        const QStringList tiled = state->tiledWindows();
        const QStringList floating = state->floatingWindows();

        if (tiled.isEmpty() && floating.isEmpty()) {
            // A pinned state that has been emptied (its last sticky window
            // left the desktop, or closed) has nothing to keep the pin for,
            // and left standing the pin would key every later open on this
            // screen under a desktop the user is not on. Take it; there is
            // nothing to migrate.
            if (phase == PhosphorEngine::StickyPinPhase::Release && m_context.hasStickyPin(screenId)) {
                const int pinnedDesktop = m_context.takeStickyPin(screenId);
                qCInfo(PhosphorTileEngine::lcTileEngine)
                    << "Unpinning screen" << screenId << "from desktop" << pinnedDesktop << "(pinned state is empty)";
            }
            continue;
        }

        bool allSticky = true;
        for (const QString& wid : tiled) {
            if (!isSticky(wid)) {
                allSticky = false;
                break;
            }
        }
        if (allSticky) {
            for (const QString& wid : floating) {
                if (!isSticky(wid)) {
                    allSticky = false;
                    break;
                }
            }
        }

        if (allSticky) {
            if (phase == PhosphorEngine::StickyPinPhase::Acquire && !m_context.hasStickyPin(screenId)
                && !hasStateOnOtherDesktop(m_states.states(), screenId, key.desktop)
                && !m_states.hasOtherUserFloat(key, [this](const QString& wid, const auto& held) {
                       return userFloatIn(wid, held);
                   })) {
                // Pin to current effective desktop (which is the desktop where
                // the PhosphorTiles::TilingState actually lives).
                m_context.setStickyPin(screenId, key.desktop);
                // This desktop tells for all of them from now on.
                for (const QString& wid : tiled + floating) {
                    const auto isOther = [&key](const PhosphorEngine::PlacementStateKey& other) {
                        return other.screenId == key.screenId && other.desktop != key.desktop;
                    };
                    m_states.forgetUserFloats(wid, isOther);
                    forgetRecordedUserFloats(m_windowTracker, wid, engineId(), isOther);
                }
                // Every other desktop has the tiles of the pinned one now.
                queuePlacementChanged(screenId);
                qCInfo(PhosphorTileEngine::lcTileEngine)
                    << "Pinning screen" << screenId << "to desktop" << key.desktop << "(all"
                    << (tiled.size() + floating.size()) << "windows sticky)";
            }
        } else {
            if (phase == PhosphorEngine::StickyPinPhase::Release && m_context.hasStickyPin(screenId)) {
                int pinnedDesktop = m_context.takeStickyPin(screenId);
                queuePlacementChanged(screenId);
                qCInfo(PhosphorTileEngine::lcTileEngine)
                    << "Unpinning screen" << screenId << "from desktop" << pinnedDesktop;

                // Migrate PhosphorTiles::TilingState from the pinned key to this
                // screen's CURRENT desktop key. The sticky-pin override was just
                // removed above, so currentKeyForScreen now resolves the screen's
                // effective desktop — its per-output virtual desktop under Plasma
                // 6.7 (#648), else the global current desktop. Identical to the
                // global current desktop when per-output desktops aren't in use.
                //
                // Correct only because the Release phase runs AFTER the caller
                // has moved the context. Before the move this resolves to the
                // desktop being LEFT, and the migration then lands the pinned
                // state on that desktop's live state.
                const int targetDesktop = currentKeyForScreen(screenId).desktop;
                if (pinnedDesktop != targetDesktop) {
                    const TilingStateKey oldKey{screenId, pinnedDesktop, m_context.currentActivity()};
                    const TilingStateKey newKey{screenId, targetDesktop, m_context.currentActivity()};
                    const qsizetype displacedBefore = displacedWindows.size();
                    const bool migrated = migrateStateKey(oldKey, newKey, &displacedWindows);
                    if (displacedWindows.size() > displacedBefore) {
                        displacedScreens.insert(screenId);
                    }
                    if (migrated) {
                        Q_EMIT pinnedStateMoved(oldKey, newKey);
                        qCInfo(PhosphorTileEngine::lcTileEngine)
                            << "Migrated screen" << screenId << "state from desktop" << pinnedDesktop << "to"
                            << targetDesktop;
                    }
                }
                copyPinnedStateToOwnDesktops(currentKeyForScreen(screenId));
            }
        }
    }
    if (!displacedWindows.isEmpty()) {
        Q_EMIT windowsReleased(displacedWindows, displacedScreens);
    }
}

void AutotileEngine::copyPinnedStateToOwnDesktops(const TilingStateKey& key)
{
    const PhosphorTiles::TilingState* const pinned = m_states.stateForKey(key);
    if (!pinned) {
        return;
    }
    const QStringList windows = pinned->tiledWindows() + pinned->floatingWindows();
    QHash<QString, PhosphorEngine::DesktopSpan> spans;
    QSet<int> desktops;
    for (const QString& windowId : windows) {
        const PhosphorEngine::DesktopSpan span = reportedSpan(windowId);
        if (span.known && !span.sticky && span.coversActivity(key.activity)) {
            desktops.unite(span.desktops);
        }
        spans.insert(windowId, span);
    }
    desktops.remove(key.desktop);
    QSet<QString> placed;
    for (const int desktop : std::as_const(desktops)) {
        const TilingStateKey own{key.screenId, desktop, key.activity};
        const PhosphorTiles::TilingState* const existing = m_states.stateForKey(own);
        if (existing && existing->windowCount() > 0) {
            continue;
        }
        PhosphorTiles::TilingState* const copy = pinned->clone().release();
        copy->setParent(this);
        PhosphorTiles::TilingAlgorithm* const algorithm = effectiveAlgorithm(key.screenId);
        for (const QString& windowId : windows) {
            const PhosphorEngine::DesktopSpan span = spans.value(windowId);
            if (!span.coversKey(own)) {
                const int index = copy->tiledWindowIndex(windowId);
                if (algorithm && algorithm->supportsLifecycleHooks() && index >= 0) {
                    algorithm->onWindowRemoved(copy, index);
                }
                copy->removeWindow(windowId);
            }
        }
        // A rule on the count of the tiles can choose the mode, so the copy is there before the question.
        PhosphorTiles::TilingState* const empty = m_states.takeState(own);
        m_states.insertState(own, copy);
        if (!contextRunsAutotile(own)) {
            m_states.takeState(own)->deleteLater();
            if (empty) {
                m_states.insertState(own, empty);
            }
            continue;
        }
        if (empty) {
            empty->deleteLater();
        }
        // The copy is newer than the split tree and the values from the last time that this desktop stopped tiling.
        m_scriptStateStash.erase(own);
        for (const QString& windowId : windows) {
            const PhosphorEngine::DesktopSpan span = spans.value(windowId);
            if (!span.coversKey(own)) {
                continue;
            }
            m_states.addMembership(windowId, own);
            placed.insert(windowId);
            if (m_overflow.isOverflowIn(windowId, key)) {
                m_overflow.markOverflow(windowId, own);
            } else if (copy->isFloating(windowId) && !copy->isEngineFloat(windowId) && !span.coversKey(key)) {
                // The record of the desktop that the window leaves goes below.
                recordUserFloat(windowId, own);
            }
        }
        copyContextTuning(key, own);
        noteBackgroundChange(own);
        Q_EMIT pinnedStateCopied(key, own);
        qCInfo(PhosphorTileEngine::lcTileEngine) << "Desktop" << desktop << "of" << key.screenId << "gets its"
                                                 << copy->windowCount() << "window(s) from the pinned desktop";
    }
    // The windows that are not on this desktop leave it here. When the desktop runs another mode, its state goes before
    // the membership pass, and a window that is still in it would leave each desktop.
    bool hasLeft = false;
    for (const QString& windowId : windows) {
        if (!placed.contains(windowId) || spans.value(windowId).coversKey(key)) {
            continue;
        }
        releaseMembership(windowId, key);
        forgetRecordedUserFloats(m_windowTracker, windowId, engineId(),
                                 [&key](const PhosphorEngine::PlacementStateKey& other) {
                                     return other == key;
                                 });
        hasLeft = true;
    }
    if (hasLeft) {
        scheduleRetileForScreen(key.screenId);
    }
}

void AutotileEngine::copyContextTuning(const TilingStateKey& key, const TilingStateKey& newKey)
{
    for (QSet<TilingStateKey>* const tuned : {&m_userTunedSplitRatio, &m_userTunedMasterCount}) {
        if (tuned->contains(key)) {
            tuned->insert(newKey);
        } else {
            tuned->remove(newKey);
        }
    }
    // The inputs of the cap name no desktop, so it is right for the copy of the state too.
    if (const auto cap = m_minFitCaps.constFind(key); cap != m_minFitCaps.cend()) {
        const MinFitCap copied = *cap;
        m_minFitCaps.insert(newKey, copied);
    } else {
        m_minFitCaps.remove(newKey);
    }
}

bool AutotileEngine::isWindowOnContexts(const QString& windowId, std::initializer_list<TilingStateKey> keys) const
{
    const PhosphorEngine::DesktopSpan span = reportedSpan(windowId);
    return std::ranges::all_of(keys, [&span](const TilingStateKey& key) {
        return span.coversKey(key);
    });
}

bool AutotileEngine::hasPlaceOnlyOnAnotherDesktop(const QString& windowId, const TilingStateKey& key) const
{
    // The primary key is the one in view when the window has a place there.
    const auto held = m_states.windowKey(windowId);
    return held && *held != key && held->screenId == key.screenId && isWindowOnContexts(windowId, {*held, key});
}

PhosphorEngine::DesktopSpan AutotileEngine::reportedSpan(const QString& windowId) const
{
    PhosphorEngine::DesktopSpan span;
    const auto reported = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    if (!reported) {
        return span;
    }
    // The report of the service stands in for one that has no sticky value.
    span.sticky = reported->sticky ? *reported->sticky : m_windowTracker && m_windowTracker->isWindowSticky(windowId);
    span.desktops = reported->desktopSet().value_or(QSet<int>{});
    span.known = span.sticky || !span.desktops.isEmpty();
    span.activity = reported->activity;
    span.activities = reported->activities;
    return span;
}

void AutotileEngine::setAutotileScreens(const QSet<QString>& screens)
{
    // The overrides are now those of the current desktop. An assignment can have changed while another one showed.
    for (const QString& screenId : screens) {
        m_configResolver->settleCurrentState(screenId);
        settleStash(currentKeyForScreen(screenId), m_configResolver->tuningSource(screenId));
    }
    if (m_autotileScreens == screens) {
        // Must consume the desktop-context-switch flag even on early return.
        // Without this, a desktop switch between two desktops with the same
        // autotile screen set leaves the flag set. The NEXT setAutotileScreens
        // call (e.g. from a toggle OFF) then incorrectly reports isDesktopSwitch=true,
        // causing the effect to skip geometry/border restore on toggle OFF.
        const bool wasDesktopSwitch = m_isDesktopContextSwitch;
        m_isDesktopContextSwitch = false;
        // Discussion #219: a desktop/activity switch between two contexts with
        // an IDENTICAL autotile set still needs the compositor effect's
        // desktop-switch pass — its catch-scan re-adds windows that were moved
        // to this desktop while the user was away (the move untracked them on
        // the source desktop). Re-emit the unchanged set flagged as a desktop
        // switch. An empty set means no screen autotiles anywhere — nothing to
        // catch, skip the wakeup.
        //
        // Deliberately NO retile here, unlike the changed-set path's
        // returning-screen retile: the early return exists to keep
        // identical-set switches cheap, and re-entrant receivers rely on the
        // second call terminating without side effects. The cost is that
        // screen-geometry drift that happened while the user was on the other
        // desktop (panel added/removed) is not reconciled until the next
        // retile trigger on this desktop — availableGeometryChanged only
        // retiles the CURRENT desktop's state at change time. Accepted: the
        // drift window is panel changes made on another desktop, and the
        // first insert/close/float on this desktop heals it.
        if (wasDesktopSwitch && !m_autotileScreens.isEmpty()) {
            Q_EMIT autotileScreensChanged(QStringList(m_autotileScreens.begin(), m_autotileScreens.end()), true);
        }
        return;
    }

    const bool wasEnabled = !m_autotileScreens.isEmpty();
    const QSet<QString> added = screens - m_autotileScreens;
    const QSet<QString> removed = m_autotileScreens - screens;

    // If an active drag-insert preview touches any screen being removed (or
    // its prior screen), cancel it before states get torn down below. The
    // cancel path restores the window to its prior location; otherwise the
    // dangling preview would reference a PhosphorTiles::TilingState about to be deleted.
    if (m_dragInsertPreview) {
        const QString targetScreen = m_dragInsertPreview->targetScreenId;
        const QString priorScreen =
            m_dragInsertPreview->hadPriorState ? m_dragInsertPreview->priorKey.screenId : QString();
        if (removed.contains(targetScreen) || (!priorScreen.isEmpty() && removed.contains(priorScreen))) {
            cancelDragInsertPreview();
        }
    }

    m_autotileScreens = screens;

    // A pinned key does not follow the switch. The desktop that was left would
    // count as the one in view, and its windows would lose their places.
    if (m_isDesktopContextSwitch) {
        for (const QString& screenId : removed) {
            m_context.releaseScreenOwnership(screenId);
        }
    }

    if (!removed.isEmpty()) {
        cancelPendingOverflowMovesForRemovedScreens(removed);
    }

    // R1 fix: Retile newly-added screens without requiring pre-existing state.
    // tilingStateForScreen() creates the PhosphorTiles::TilingState lazily, so windows that arrive
    // shortly after (via KWin effect re-notification) have a state ready.
    for (const QString& screenId : added) {
        PhosphorTiles::TilingState* const addedState = tilingStateForScreen(screenId);
        // Hand back what the toggle-off of this screen kept. The state factory
        // attempts this too, but a caller can make the state before the runtime
        // gives the screen its overrides again, and then the factory refuses.
        restoreStashedScriptState(currentKeyForScreen(screenId), addedState);
        // A screen that enters autotile on the origin of a window coming back
        // from an own workspace that does not autotile.
        placeReturningWindows(screenId);
        // Skip retile if windows are expected to arrive shortly (pending initial
        // order from seedAutotileOrderForScreen). The KWin effect sends windowOpened
        // D-Bus calls after receiving autotileScreensChanged, and each insertWindow
        // schedules its own retile. Retiling an empty screen here produces a wasted
        // empty windowsTiled signal + stagger generation increment, which can interfere
        // with the first real retile's animation timing.
        // For screen hotplug (no pending order), windows are already in the PhosphorTiles::TilingState
        // and the retile is needed to reflow them on the new screen.
        //
        // Skip retile when pending initial order exists (windows arriving shortly
        // via D-Bus). For desktop return with existing tiled windows, still retile
        // to ensure geometry is up-to-date (screen geometry may have changed while
        // on another desktop, e.g., panel added/removed). The effect-side borderless
        // re-application handles the visual state; the retile ensures positions match
        // the current screen geometry.
        // Only consume the pending order eagerly for STRICT entries (mode
        // transition seeded by setInitialWindowOrder — windows are already
        // open in KWin and need to be added to the autotile state with the
        // computed order BEFORE the effect's windowOpened re-announce lands,
        // so the first retile uses the seeded order; the later windowOpened
        // for an already-present window is a tracked no-op insert).
        // Advisory entries would describe historical positions for windows that
        // aren't open yet — pre-seeding the state would create ghost entries the
        // user can't close, and would also override the user's insertPosition
        // preference when the windows actually do open, so an advisory order is
        // left in pendingInitialOrders for insertWindow() to consult on arrival.
        // No producer of advisory orders exists today (setInitialWindowOrder is
        // the sole writer and always marks strict); the branch below is a
        // retained forward contract, which is why it reads as unreachable.
        // The focus seed is read before that: a handoff there purges the window
        // from every seed.
        const QString seededFocus = m_pendingInitialFocus.value(screenId);
        if (m_pendingInitialOrders.contains(screenId) && m_strictInitialOrderScreens.contains(screenId)) {
            const QStringList order = m_pendingInitialOrders.value(screenId);
            if (!m_windowRegistry) {
                // Without a registry the seed cannot distinguish minimized
                // windows and will tile every seeded entry — visible in
                // production as a hidden window holding a layout slot. Warn
                // loudly; headless/test engines legitimately run without one.
                qCWarning(PhosphorTileEngine::lcTileEngine)
                    << "setAutotileScreens: strict seed for" << screenId
                    << "has no window registry — minimized windows cannot be deferred";
            }
            bool hasDeferredMinimizedWindow = false;
            PhosphorTiles::TilingState* ts = tilingStateForScreen(screenId);
            if (ts) {
                const TilingStateKey stateKey = currentKeyForScreen(screenId);
                QStringList notTileable;
                for (const QString& windowId : order) {
                    // Defer on engaged-true AND on unknown (record missing):
                    // a window the registry cannot vouch for must not claim a
                    // tile — the deferral self-heals when the effect's
                    // windowOpened re-announce (sent only for visible
                    // windows) consumes the pending slot at its seeded index.
                    if (m_windowRegistry && m_windowRegistry->minimizedState(windowId).value_or(true)) {
                        hasDeferredMinimizedWindow = true;
                        continue;
                    }
                    // Same admission gate windowOpened applies: a window the
                    // daemon's order names but that must not tile (excluded
                    // app, special window type) would otherwise be seeded
                    // into the layout and — containsWindow short-circuiting
                    // its later re-announce — could never self-heal. Dropped
                    // from the pending order below so a retained order (a
                    // deferred minimized sibling) cannot wedge on it.
                    if (!shouldTileWindow(windowId)) {
                        notTileable.append(windowId);
                        continue;
                    }
                    if (!ts->containsWindow(windowId)) {
                        // Single-owner guard: a mode transition can seed a
                        // window that another context's state still owns
                        // (e.g. tracked on a different desktop by a
                        // catch-scan race). Release the old owner first —
                        // same primitive handoffReceive uses — or
                        // setKeyForWindow below re-points the reverse map
                        // and leaves a permanent ghost in the old state.
                        // A window that is on the other desktop too keeps its
                        // place there.
                        const TilingStateKey oldKey = m_states.keyForWindow(windowId);
                        const bool hasOldPlace = !oldKey.screenId.isEmpty() && oldKey != stateKey;
                        const bool keepsOldPlace = hasOldPlace && oldKey.screenId == screenId
                            && isWindowOnContexts(windowId, {oldKey, stateKey});
                        if (hasOldPlace && !keepsOldPlace) {
                            handoffRelease(windowId);
                            if (oldKey.screenId != screenId) {
                                scheduleRetileForScreen(oldKey.screenId);
                            }
                        }
                        const auto place = takeGrantedParkedPlace(windowId, stateKey, ts);
                        const bool cameBackAsTile = place && !place->isFloating;
                        ts->addWindow(windowId);
                        if (!place) {
                            stageStashedSplitShare(stateKey, windowId, *ts);
                        }
                        // Register engine tracking immediately — without the
                        // key entry, a window closing before the effect's
                        // windowOpened round-trip hits onWindowRemoved's
                        // empty-stored-key early return and stays a permanent
                        // ghost the layout retiles around. ADD: a window that
                        // holds a place on other desktops keeps it.
                        m_states.addMembership(windowId, stateKey);
                        if (place && place->isFloating) {
                            ts->setFloating(windowId, true);
                            if (place->isEngineFloat) {
                                ts->markEngineFloat(windowId);
                            }
                        }
                        // Restore floating state from the unified record (single source
                        // of truth). Without this, windows added from pending orders lose
                        // their floating state because windowOpened's floating restore is
                        // skipped when the window already exists in the PhosphorTiles::TilingState.
                        // Same-instance record only: pending orders are built from LIVE session
                        // ids, so a same-app sibling's floating record must not float
                        // this window (relogin restores go through insertWindow's take()).
                        // The record of a window that floats on another desktop
                        // can be the one of that float.
                        const std::optional<bool> userFloat =
                            takeUserFloat(windowId, stateKey, decltype(m_states)::Arrival::NewPlace);
                        if (userFloat.value_or(false)) {
                            if (!ts->isFloating(windowId)) {
                                ts->setFloating(windowId, true);
                            }
                        } else if (!ts->isFloating(windowId) && !cameBackAsTile && m_windowTracker
                                   && userFloat.value_or(!floatsOnOtherContext(windowId, stateKey))) {
                            const auto rec = m_windowTracker->placementStore().peekExact(windowId);
                            if (rec
                                && rec->slotFor(engineId()).state == PhosphorEngine::WindowPlacement::stateFloating()) {
                                ts->setFloating(windowId, true);
                                if (rec->slotFor(engineId()).engineDecided) {
                                    ts->markEngineFloat(windowId);
                                }
                            }
                        }
                        // Same "Float this app" admission insertWindow applies
                        // (insert.cpp): a float-ruled window seeded tiled would
                        // hold a tile its open-time rule says it must not, and
                        // the containsWindow short-circuit on its re-announce
                        // means nothing later corrects it.
                        if (!cameBackAsTile && !ts->isFloating(windowId) && insertShouldFloat(windowId, screenId)) {
                            ts->setFloating(windowId, true);
                            ts->markEngineFloat(windowId);
                        }
                        if (!ts->isFloating(windowId)) {
                            applySplitShareOnInsert(stateKey, ts, windowId);
                        } else {
                            dropWaitingSplitShare(stateKey, windowId);
                        }
                        // Same lifecycle hook every other insert site runs — a
                        // memory algorithm (dwindle-memory's split tree) must
                        // see seeded arrivals or its bookkeeping goes blind to
                        // them.
                        notifyAlgorithmWindowAdded(ts, screenId, windowId);
                        // Announce on the passive channel via the canonical
                        // insert-time sync (floating only: it announces a
                        // restored-floating seed and says nothing for a tiled
                        // one). The later windowOpened for this already-present window
                        // is a tracked no-op insert whose float sync is
                        // skipped, so without this the seed's float state is
                        // never broadcast — subscribers (and the adaptor's
                        // last-broadcast gate) stay stale until a daemon
                        // reconnect. The gate dedups when they already agree.
                        emitInsertFloatStateSync(windowId, screenId);
                    }
                }
                for (const QString& windowId : std::as_const(notTileable)) {
                    m_pendingInitialOrders[screenId].removeAll(windowId);
                }
                if (!hasDeferredMinimizedWindow) {
                    m_pendingInitialOrders.remove(screenId);
                    m_pendingOrderGeneration.remove(screenId);
                    m_strictInitialOrderScreens.remove(screenId);
                }
            } else {
                // Null state — the screen is known to autotile but the state
                // factory refused (virtual-screen teardown race). RETAIN the
                // pending order rather than silently discarding the computed
                // seed: insertWindow consumes it entry-by-entry when the
                // effect's windowOpened announcements land.
                qCWarning(PhosphorTileEngine::lcTileEngine) << "setAutotileScreens: no tiling state for" << screenId
                                                            << "— strict seed retained for insert-time consumption";
            }
        }
        // Also for a state that kept its windows from an earlier time.
        if (!seededFocus.isEmpty()) {
            if (PhosphorTiles::TilingState* const held = m_states.stateForKey(currentKeyForScreen(screenId));
                held && held->containsWindow(seededFocus)) {
                m_pendingInitialFocus.insert(screenId, seededFocus);
                applyInitialFocus(held, screenId, seededFocus);
            }
        }
        scheduleRetileForScreen(screenId);
    }

    // Only prune states for the CURRENT desktop/activity. States belonging to
    // other desktops are preserved so desktop switching is a fast state swap
    // (no window release/re-add). windowsReleased MUST NOT fire
    // for desktop/activity transitions — only for true autotile disable.
    QStringList releasedWindows;
    QSet<QString> placementChangedScreens;
    struct ReleasedPlace
    {
        TilingStateKey key;
        bool isTile = false;
        std::optional<bool> isUserFloat;
    };
    QHash<QString, ReleasedPlace> releasedPlaces;
    // Only prune states that match the current desktop/activity AND whose screen
    // is no longer in the autotile set. States for other contexts are left
    // untouched here — by the time their desktop becomes current the screen is
    // already absent from m_autotileScreens, so this loop never sees them again;
    // they are healed per-window (windowFocused / windowOpened migration),
    // released by releaseHiddenContext when their desktop gets another mode,
    // reaped wholesale by pruneStatesForDesktop / pruneStatesForActivities when
    // their desktop or activity is destroyed, and by
    // pruneStatesForRemovedScreen when the OUTPUT itself is unplugged (the
    // daemon calls it for all three engines; this sweep alone would leak
    // sibling-context states for a removed monitor).
    m_states.removeStatesIf(
        [&](const TilingStateKey& key, PhosphorTiles::TilingState*) {
            return key.desktop == currentKeyForScreen(key.screenId).desktop
                && key.activity == m_context.currentActivity() && removed.contains(key.screenId);
        },
        [&](const TilingStateKey& key, PhosphorTiles::TilingState* state) {
            // Rescue the script-state bag and the tuning BEFORE the state dies
            // and before the tuned flags go. A
            // re-enable recreates this key and picks the bag back up, so a
            // toggle-off/on round trip keeps the user's manual tile adjustments
            // instead of laying out from scratch.
            stashScriptState(key, state);
            const auto userFloats = userFloatsOfContext(key);
            for (auto it = userFloats.constBegin(); it != userFloats.constEnd(); ++it) {
                releasedPlaces.insert(it.key(), {key, !state->isFloating(it.key()), it.value()});
            }
            if (releaseScreenStateForTeardown(key, state, releasedWindows)) {
                placementChangedScreens.insert(key.screenId);
            }
            // Toggle-off drops only the resolver's IN-MEMORY overrides (they are
            // re-derived from settings on re-enable); the persisted per-screen
            // settings deliberately survive — a user toggling autotile off must
            // not lose their per-monitor configuration. The orphaned-virtual-
            // screen teardown follows the same rule: vs:N ids are recreated by
            // a later re-subdivision, so its persisted layer survives too.
            m_configResolver->removeOverridesForScreen(key.screenId);
            m_userTunedSplitRatio.remove(key);
            m_userTunedMasterCount.remove(key);
            clearWaitingSplitShares(key);
        });
    // A desktop out of view keeps its state, and with it the marks of its
    // floats past the limit. Without them they would count as the user's.
    m_overflow.dropContexts([this](const TilingStateKey& key) {
        return !m_autotileScreens.contains(key.screenId) && !m_states.stateForKey(key);
    });

    // Clean up reverse-map entries for released windows BEFORE emitting the
    // signal. Signal handlers (the daemon's handleEngineWindowsReleased) check zone
    // assignments and floating state — stale mappings would cause them to see
    // phantom candidates. A window that is on several desktops keeps its place
    // on the others. Any other window leaves this engine, so the screen's
    // OTHER desktops' states give it up too (with the hook pairing); dropping
    // the memberships alone would leave those states holding a tile nothing
    // reaps.
    for (const QString& windowId : std::as_const(releasedWindows)) {
        const ReleasedPlace place = releasedPlaces.value(windowId);
        dropFromReleasedContext(windowId, place.key);
        if (!m_states.hasWindow(windowId)) {
            forgetReleasedWindowValues(windowId, place.isTile);
        } else {
            m_states.keepUserFloat(windowId, place.key, place.isUserFloat);
        }
    }

    if (!releasedWindows.isEmpty()) {
        Q_EMIT windowsReleased(releasedWindows, removed);
    }

    // Clear the sticky-pin override for removed screens. The per-output-VD map
    // (#648) deliberately STAYS: these screens are leaving autotile, not going
    // away, and their desktop is compositor truth this engine cannot re-derive.
    // Dropping it fell back to the global desktop, which is set once at startup
    // — see ScreenContextTracker::releaseScreenOwnership.
    for (const QString& screenId : removed) {
        m_context.releaseScreenOwnership(screenId);
    }

    // Drop stashed bags belonging to screens that are no longer connected. They
    // can never be harvested or matched again, so without this a monitor
    // unplugged for good leaves its bag behind for the session. Gated on
    // isKnownScreen and deliberately NOT on autotile membership: a screen the
    // user merely toggled OUT of autotile is still connected and keeping its bag
    // is the entire point of the stash.
    std::erase_if(m_scriptStateStash, [this](const auto& entry) {
        return !isKnownScreen(entry.first.screenId);
    });
    if (m_evacueePark) {
        m_evacueePark->stashedShares.removeIf([this](const auto& entry) {
            return !isKnownScreen(entry.key().screenId);
        });
    }

    // Clear any pending deferred retiles and retry state for removed screens
    for (auto pit = m_pendingRetileScreens.begin(); pit != m_pendingRetileScreens.end();) {
        if (!m_autotileScreens.contains(*pit)) {
            pit = m_pendingRetileScreens.erase(pit);
        } else {
            ++pit;
        }
    }
    for (const QString& screenId : removed) {
        clearScreenScheduling(screenId);
    }

    const bool nowEnabled = !m_autotileScreens.isEmpty();
    // Capture before clearing — the emit below needs the original value.
    const bool wasDesktopSwitch = m_isDesktopContextSwitch;
    m_isDesktopContextSwitch = false;

    if (wasEnabled != nowEnabled && !wasDesktopSwitch) {
        // Only emit enabledChanged for actual mode toggles, not desktop/activity
        // switch. On desktop switch the effect must NOT clear borderless/monocle/
        // stacking tracking (enabledChanged false) or re-process windows (true).
        Q_EMIT enabledChanged(nowEnabled);
    }

    // DELIBERATE ORDER: autotileScreensChanged first, placementChanged after.
    // The screens signal drives the effect's mode-transition pass; the
    // placement signals only schedule the daemon's debounced save, which must
    // snapshot state AFTER the transition's releases are all in place.
    Q_EMIT autotileScreensChanged(QStringList(m_autotileScreens.begin(), m_autotileScreens.end()), wasDesktopSwitch);
    for (const QString& screenId : std::as_const(placementChangedScreens)) {
        Q_EMIT placementChanged(screenId);
    }
}

// ═══════════════════════════════════════════════════════════════════════════════
// Algorithm selection
// ═══════════════════════════════════════════════════════════════════════════════

bool AutotileEngine::migrateStateKey(const PhosphorEngine::PlacementStateKey& oldKey,
                                     const PhosphorEngine::PlacementStateKey& newKey, QStringList* displaced)
{
    if (oldKey == newKey) {
        return false;
    }
    PhosphorTiles::TilingState* migratedState = m_states.stateForKey(oldKey);
    if (!migratedState) {
        return false;
    }
    // A state already sitting at the target key is displaced. Usually it is an
    // empty placeholder minted by a transient tilingStateForScreen lookup, but
    // it does not have to be, and a bare delete would leave its windows'
    // reverse-map entries pointing at newKey — which rekeyWindows below then
    // makes resolve to the MIGRATED state, one that does not contain them.
    // Release them properly first, on the same terms pruneStatesForDesktop
    // uses: the screen survives, only this context is going away, so the
    // overflow marks of the other contexts and the screen order maps stay.
    if (PhosphorTiles::TilingState* existing = m_states.stateForKey(newKey)) {
        // RELEASE FIRST, then unhook, exactly as the scroll twin does and as
        // removeStatesIf documents for its callers. The teardown's placement
        // capture resolves each window through the reverse map and then looks
        // THAT key up in the forward map, so taking the state out first makes
        // every one of those lookups miss and not one record is written — a
        // silent loss no test would see, since the release list and the emit
        // come from the state's own window lists either way.
        QStringList releasedWindows;
        releaseScreenStateForTeardown(newKey, existing, releasedWindows,
                                      /*clearScreenOrderMaps=*/false);
        // A rename of the screen gives the marks of the migrated windows this key before the call.
        for (const QString& windowId : std::as_const(releasedWindows)) {
            if (!migratedState->containsWindow(windowId)) {
                m_overflow.clearOverflowIn(windowId, newKey);
            }
        }
        m_states.takeState(newKey);
        m_states.removeWindowsIf([&](const QString&, const PhosphorEngine::PlacementStateKey& key) {
            return key == newKey;
        });
        if (!releasedWindows.isEmpty()) {
            qCWarning(PhosphorTileEngine::lcTileEngine)
                << "migrateStateKey: displaced a NON-EMPTY state at" << newKey.screenId << "desktop" << newKey.desktop
                << "— released" << releasedWindows.size() << "window(s)";
            if (displaced) {
                displaced->append(releasedWindows);
            } else {
                Q_EMIT windowsReleased(releasedWindows, QSet<QString>{newKey.screenId});
            }
        }
        // No deleteLater here: releaseScreenStateForTeardown already posts one.
    }
    m_states.takeState(oldKey);
    m_states.insertState(newKey, migratedState);

    // The migrated state keeps its split ratio / master count, so carry its
    // per-key user-tuned flags across; if it wasn't tuned, make sure newKey is
    // not left tuned by the state displaced above.
    if (m_userTunedSplitRatio.remove(oldKey)) {
        m_userTunedSplitRatio.insert(newKey);
    } else {
        m_userTunedSplitRatio.remove(newKey);
    }
    if (m_userTunedMasterCount.remove(oldKey)) {
        m_userTunedMasterCount.insert(newKey);
    } else {
        m_userTunedMasterCount.remove(newKey);
    }
    // The overflow cap describes the migrated state, and its inputs name no
    // desktop, so it moves with the state on the same terms.
    if (const auto capIt = m_minFitCaps.constFind(oldKey); capIt != m_minFitCaps.cend()) {
        const MinFitCap cap = *capIt;
        m_minFitCaps.erase(capIt);
        m_minFitCaps.insert(newKey, cap);
    } else {
        m_minFitCaps.remove(newKey);
    }
    // So do the overflow marks of the state's windows.
    m_overflow.moveContext(oldKey, newKey);
    // A bag stashed under oldKey belongs to the layout that is moving, so it
    // moves too, on the same terms as the tuned flags above. Leaving it behind
    // would mean the layout and its script state part ways: restore never
    // consumes an entry, so oldKey would keep a bag describing windows that now
    // live at newKey, ready to be handed to whatever state is built there next.
    // Safe to move because the entry carries the source of its own tuning.
    if (auto oldIt = m_scriptStateStash.find(oldKey); oldIt != m_scriptStateStash.end()) {
        StashedScriptState moved = std::move(oldIt->second);
        m_scriptStateStash.erase(oldIt);
        m_scriptStateStash.insert_or_assign(newKey, std::move(moved));
    } else {
        m_scriptStateStash.erase(newKey);
    }
    if (m_evacueePark) {
        if (auto waitIt = m_evacueePark->waitingShares.find(oldKey); waitIt != m_evacueePark->waitingShares.end()) {
            auto moved = std::move(waitIt.value());
            m_evacueePark->waitingShares.erase(waitIt);
            m_evacueePark->waitingShares.insert(newKey, std::move(moved));
        } else {
            m_evacueePark->waitingShares.remove(newKey);
        }
        if (auto depthIt = m_evacueePark->appliedDepths.find(oldKey); depthIt != m_evacueePark->appliedDepths.end()) {
            auto moved = std::move(depthIt.value());
            m_evacueePark->appliedDepths.erase(depthIt);
            m_evacueePark->appliedDepths.insert(newKey, std::move(moved));
        } else {
            m_evacueePark->appliedDepths.remove(newKey);
        }
        if (auto stashIt = m_evacueePark->stashedShares.find(oldKey); stashIt != m_evacueePark->stashedShares.end()) {
            auto moved = std::move(stashIt.value());
            m_evacueePark->stashedShares.erase(stashIt);
            m_evacueePark->stashedShares.insert(newKey, std::move(moved));
        } else {
            m_evacueePark->stashedShares.remove(newKey);
        }
        if (const auto epIt = m_evacueePark->memoryResetEpoch.constFind(oldKey);
            epIt != m_evacueePark->memoryResetEpoch.cend()) {
            const quint64 ep = *epIt;
            m_evacueePark->memoryResetEpoch.erase(epIt);
            m_evacueePark->memoryResetEpoch.insert(newKey, ep);
        } else {
            m_evacueePark->memoryResetEpoch.remove(newKey);
        }
    }
    m_states.rekeyWindows(oldKey, newKey);
    return true;
}

// renumberDesktopsAfterRemoval and remapDesktops are in desktopremap.cpp.

} // namespace PhosphorTileEngine
