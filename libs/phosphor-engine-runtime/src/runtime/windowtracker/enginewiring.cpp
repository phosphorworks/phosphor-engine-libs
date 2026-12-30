// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ═══════════════════════════════════════════════════════════════════════════════
// WindowTracker — engine cross-wiring
//
// Holds setEngines(), which wires cross-engine references, the disabled-context
// restore predicates, and the shared OSD navigation path.
// ═══════════════════════════════════════════════════════════════════════════════

#include <PhosphorEngineRuntime/WindowTracker.h>

// ScrollOpenKeys lives in internal.h; the open-params resolver below reads every
// key through it, and unity batching must not be what supplies the declaration.
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include "runtime/windowtracker/rules_admission.h"
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleEvaluator.h>
#include <PhosphorRules/WindowQuery.h>
#include <PhosphorRules/RuleStore.h>

#include <QJsonArray>

namespace PhosphorEngineRuntime {

// ═══════════════════════════════════════════════════════════════════════════════
// Engine wiring — cross-references and shared navigation feedback
//
// Signal relay is handled by dedicated adaptors (SnapService, TilingService).
// This method only wires cross-engine references and the shared OSD path.
// ═══════════════════════════════════════════════════════════════════════════════

void WindowTracker::disconnectEngines()
{
    // Disconnect previous autotile engine nav feedback (its other seven
    // signals get their own targeted disconnect blocks below)
    if (m_autotileEngine) {
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::navigationFeedback, this, nullptr);
    }
    // Disconnect every previously wired custom engine using m_wiredCustomEngines
    // so teardown does not depend on m_modeRegistry still being non-null.
    for (const QPointer<PhosphorEngine::PlacementEngineBase>& engine : std::as_const(m_wiredCustomEngines)) {
        if (!engine) {
            continue;
        }
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::navigationFeedback, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::windowOutputMoveExpected, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::overflowMoveRequested, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateMoved, this, nullptr);
        disconnect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateCopied, this, nullptr);
        engine->setRuleRoutedPredicate({});
        engine->setTargetExcludedPredicate({});
    }
    m_wiredCustomEngines.clear();

    if (m_scrollEngine) {
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::navigationFeedback, this, nullptr);
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this, nullptr);
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::windowOutputMoveExpected, this, nullptr);
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this, nullptr);
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this, nullptr);
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this, nullptr);
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this, nullptr);
        disconnect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::sizeRestoreRequested, this, nullptr);
    }
    // Drop the cross-desktop move relay from BOTH outgoing engines before
    // reassigning (same anti-duplicate-connection reason as the float relay).
    if (m_snapEngine) {
        disconnect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this, nullptr);
    }
    if (m_autotileEngine) {
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this, nullptr);
        // The cross-output expected-move relay is autotile-only (snap never
        // does a daemon-side cross-output tiling migration); drop it on the
        // same anti-duplicate-connection rewire.
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::windowOutputMoveExpected, this, nullptr);
    }
    // Drop the common float-restore geometry relay from BOTH outgoing engines
    // before reassigning, so a re-wire (mode toggle / daemon teardown) can't
    // accumulate duplicate connections.
    // The size-only twin is dropped on the same rewire, so a same-pointer
    // setEngines cannot deliver two size applies per emit.
    if (m_snapEngine) {
        disconnect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this, nullptr);
        disconnect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::sizeRestoreRequested, this, nullptr);
    }
    if (m_autotileEngine) {
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this, nullptr);
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::sizeRestoreRequested, this, nullptr);
    }
    // Drop the cross-mode handoff slots (move + swap) from BOTH outgoing engines —
    // same anti-duplicate-connection rule. Without this, a rewire with the same
    // engine pointers would double-connect and fire handleCrossModeMove/Swap twice
    // per signal (double windowOutputMoveExpected, a second handoffReceive on
    // already-moved state).
    if (m_snapEngine) {
        disconnect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this, nullptr);
        disconnect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this, nullptr);
        // All three engines emit cross-mode focus; dropped like the other two
        // so a rewire cannot double-fire handleCrossModeFocus.
        disconnect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this, nullptr);
        disconnect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::overflowMoveRequested, this, nullptr);
        m_snapEngine->setRuleRoutedPredicate({});
        m_snapEngine->setTargetExcludedPredicate({});
    }
    if (m_autotileEngine) {
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this, nullptr);
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this, nullptr);
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this, nullptr);
        disconnect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::overflowMoveRequested, this, nullptr);
        m_autotileEngine->setRuleRoutedPredicate({});
        m_autotileEngine->setTargetExcludedPredicate({});
    }
    // Drop the snap-specific state signals (snap-mode-only types, connected below
    // on the typed engine) from the outgoing snap engine — same rule. Uses the
    // cached typed pointer, still valid here (reassigned further down).
    if (m_cachedSnapEngine) {
        disconnect(m_cachedSnapEngine, &PhosphorSnapEngine::SnapEngine::windowSnapStateChanged, this, nullptr);
        disconnect(m_cachedSnapEngine, &PhosphorSnapEngine::SnapEngine::windowFloatingClearedForSnap, this, nullptr);
    }

    // Detach the snap restore predicate from the outgoing engine before dropping
    // the reference. The predicate captures `this`; clearing it honors the engine
    // header's detach contract ("clear via setShouldRestorePredicate({}) before
    // destroying the captured object") instead of relying on daemon destruction
    // order.
    if (m_cachedSnapEngine) {
        m_cachedSnapEngine->setShouldRestorePredicate({});
        m_cachedSnapEngine->setRestorePositionPredicate({});
        m_cachedSnapEngine->setManagedRestorePredicate({});
        m_cachedSnapEngine->setLoginPhasePredicate({});
        m_cachedSnapEngine->setLeftScreenPredicate({});
        m_cachedSnapEngine->setExclusionQueryProvider({});
        m_cachedSnapEngine->setExclusionAdmission({});
        m_cachedSnapEngine->setFloatPredicate({});
        m_cachedSnapEngine->setUnfloatFallbackPredicate({});
        m_cachedSnapEngine->setPlacementZonesResolver({});
        m_cachedSnapEngine->setZoneAdjacencyResolver(nullptr);
    }
    if (m_cachedAutotileEngine) {
        m_cachedAutotileEngine->setRestorePositionPredicate({});
        m_cachedAutotileEngine->setFloatPredicate({});
    }
    // Scroll twin: all three closures capture `this` (WTA) and ScrollEngine.h
    // documents the clear-before-destroy contract they must honor.
    if (m_cachedScrollEngine) {
        m_cachedScrollEngine->setFloatPredicate({});
        m_cachedScrollEngine->setRestorePositionPredicate({});
        m_cachedScrollEngine->setOpenParamsResolver({});
    }

    for (PhosphorEngine::PlacementEngineBase* const engine : {m_autotileEngine.data(), m_scrollEngine.data()}) {
        if (engine) {
            disconnect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateMoved, this, nullptr);
            disconnect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateCopied, this, nullptr);
        }
    }

    clearEvacueeTouches();
    m_snapEngine = nullptr;
    m_autotileEngine = nullptr;
    m_scrollEngine = nullptr;
    m_cachedSnapEngine = nullptr;
    m_cachedAutotileEngine = nullptr;
    m_cachedScrollEngine = nullptr;
}

void WindowTracker::clearEngines()
{
    disconnectEngines();
    m_modeRegistry = nullptr;
    if (m_service) {
        m_service->setManagedFramePredicate({});
    }
}

void WindowTracker::setEngines(PhosphorEngine::PlacementEngineBase* snapEngine,
                               PhosphorEngine::PlacementEngineBase* autotileEngine,
                               PhosphorEngine::PlacementEngineBase* scrollEngine)
{
    disconnectEngines();

    m_snapEngine = snapEngine;
    m_autotileEngine = autotileEngine;
    m_scrollEngine = scrollEngine;
    if (!m_snapEngine && !m_autotileEngine && !m_scrollEngine && !m_modeRegistry) {
        if (m_service) {
            m_service->setManagedFramePredicate({});
        }
        return;
    }
    for (PhosphorEngine::PlacementEngineBase* const engine : {autotileEngine, scrollEngine}) {
        if (engine) {
            connect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateMoved, this,
                    [this, engine](const PhosphorEngine::PlacementStateKey& oldKey,
                                   const PhosphorEngine::PlacementStateKey& newKey) {
                        moveSuspendedPlaces(engine, oldKey, newKey);
                    });
            connect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateCopied, this,
                    [this, engine](const PhosphorEngine::PlacementStateKey& key,
                                   const PhosphorEngine::PlacementStateKey& newKey) {
                        copySuspendedPlaces(engine, key, newKey);
                    });
        }
    }
    m_cachedSnapEngine = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine);
    m_cachedAutotileEngine = qobject_cast<PhosphorTileEngine::AutotileEngine*>(autotileEngine);
    m_cachedScrollEngine = qobject_cast<PhosphorScrollEngine::ScrollEngine*>(scrollEngine);

    // The float-back refusal's (M) arm for frames the tiling engines manage:
    // the rect each last emitted for the window, which they keep past a float,
    // a handoff and their own close, a rect that no report followed yet, the
    // frame the window settled at under management, and the frame of a
    // maximize or full screen that it did not leave yet. The service is this
    // adaptor's child, so the capture cannot outlive it.
    if (m_service) {
        m_service->setManagedFramePredicate([this](const QString& windowId, const QRect& frame) {
            const QString shadowId = shadowWindowId(windowId);
            for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
                if (engine && engine != m_snapEngine.data() && engine->lastManagedRect(windowId) == frame) {
                    return true;
                }
            }
            return m_lastManagedFrame.value(shadowId) == frame || m_outputFrames.value(shadowId).frame == frame
                || m_awaitedRects.value(shadowId).unanswered.contains(frame);
        });
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // Cross-engine references — SnapEngine needs AutotileEngine for
    // isActiveOnScreen() routing and the zone adjacency resolver.
    // These are wired only when a live SnapEngine is supplied; the OUTGOING
    // engine's copies are dropped in the detach block above, so a teardown call
    // (nullptr, nullptr, nullptr) still releases them.
    // ═══════════════════════════════════════════════════════════════════════════
    if (auto* snap = m_cachedSnapEngine.data()) {
        snap->setZoneAdjacencyResolver(m_zoneAdjacencyResolver);

        // Disabled-context gate for snap auto-restore (discussion #461 item 7).
        // A placement record saved before the user toggled the disable (or
        // before the disable propagated through settingsChanged) would still
        // restore the window when it reopens. This gate fires on the open
        // path, so the same isPersistedContextDisabled rule that filters saves
        // also covers the window-arrives-during-running-session case.
        // Resolves the user-visible "windows tracked even on disabled monitor
        // — restarting the service fixes it" symptom: a restart re-loaded
        // from disk, where the save-time filter had dropped the same entries;
        // this gate makes the running session match.
        //
        // Activity: the current one, because every restore lands in the
        // activity in view.
        //
        // Desktop: the engine passes the desktop the window is being restored
        // ONTO (the registry's answer, else the record's), so a session
        // restore onto a background desktop is gated by that desktop's
        // disable state, not by whatever the screen is showing.
        snap->setShouldRestorePredicate([this](const QString& screenId, int desktop, const QString& activity) -> bool {
            return !isPersistedContextDisabled(screenId, desktop >= 1 ? desktop : currentDesktopForScreen(screenId),
                                               activity);
        });

        // Floated-position restore gate (snap-floated windows). On open the engine
        // asks whether THIS window should return to its recorded global position —
        // which, being in compositor-global coords, brings it back to its original
        // monitor even when KWin's session restore reopened it on another output.
        // shouldRestoreFloatedPosition resolves the per-window RestorePosition rule
        // when one matches, otherwise the per-engine
        // `snappingRestoreFloatedWindowsOnLogin` setting (Mode::Snapping here).
        snap->setRestorePositionPredicate([this](const QString& windowId) -> bool {
            return shouldRestoreFloatedPosition(windowId, PhosphorZones::AssignmentEntry::Mode::Snapping);
        });

        // Managed (snapped-to-zone) restore gate. The snapped-to-zone analogue of
        // the floated-position predicate above: when the user disables
        // `restoreWindowsToZonesOnLogin`, a window that was snapped at logout is
        // not auto-restored to its recorded zone on reopen. A matched
        // SetRestoreToZoneOnLogin rule overrides that per window; otherwise the
        // global setting decides. Engine stays settings-agnostic.
        snap->setManagedRestorePredicate([this](const QString& windowId) -> bool {
            return shouldRestoreToZoneOnLogin(windowId);
        });

        // Both paths check the host screen resolver first before falling back to
        // strip place or frame geometry. A desktop that shows asks only until the
        // first prune, which judges and releases such records. After it, the output
        // of the record can have come back while its windows still stand elsewhere.
        // A change of the window asks at all times. Without a frame, a guessed
        // split-monitor answer or a missing host answer fails closed so restore
        // decides. A center on no output says nothing about the screen.
        snap->setLeftScreenPredicate([this](const QString& windowId, bool isVisit) {
            const QString shadowId = shadowWindowId(windowId);
            if (isVisit) {
                return !m_startupLeaveSweepDone && hasLeftRecordedScreen(shadowId);
            }
            const auto own = m_service ? m_service->placementStore().peekExact(shadowId) : std::nullopt;
            if (!own) {
                return false;
            }
            bool guessed = false;
            if (const QString ofHost = hostScreenForWindow(shadowId, own->screenId, &guessed); !ofHost.isEmpty()) {
                if (guessed && !m_frameGeometry.value(shadowId).isValid()) {
                    return true;
                }
                if (ofHost == own->screenId) {
                    return false;
                }
                return !(m_windowRegistry && m_windowRegistry->fillsOutputState(shadowId).value_or(false)
                         && PhosphorIdentity::VirtualScreenId::samePhysical(own->screenId, ofHost));
            }
            const QRect frame = m_frameGeometry.value(shadowId);
            if (!frame.isValid()) {
                return true;
            }
            // A column past the edge of its strip is still on that screen.
            const QString ofStrip = screenOfStripPlace(shadowId);
            const QString frameScreen = !ofStrip.isEmpty()
                ? ofStrip
                : WindowTrackingInternal::screenContaining(m_service->screenManager(), frame.center());
            return !frameScreen.isEmpty() && frameScreen != own->screenId;
        });

        // The login phase (#1381), read from the service so the engine's
        // accept and the open claim give the same answer.
        snap->setLoginPhasePredicate([this]() -> bool {
            return m_service && m_service->inLoginPhase();
        });

        // Full-query exclusion provider. The snap engine owns the Exclude rule
        // set + evaluator but, without this, could only build an appId-only
        // query, so rules on window class / title / size and the minimum-size
        // thresholds were silently ignored on snap. This is
        // buildContextualRuleQuery's only caller: it stamps the screen-derived
        // fields, Mode and the live frame for the screen the engine passes (the
        // open path's landing screen, the screen a navigation verb acts on), and
        // the admission below skips rules on fields left unstamped (F881) and
        // rules negating a shape field the screen cannot answer yet.
        snap->setExclusionQueryProvider(
            [this](const QString& windowId, const QString& screenHint) -> std::optional<PhosphorRules::WindowQuery> {
                return buildContextualRuleQuery(windowId, screenHint);
            });
        snap->setExclusionAdmission([](const PhosphorRules::WindowQuery& query) {
            return RuleAdmission::admitWith(RuleAdmission::admissionForStamped(query), query);
        });

        // Open-floating gate (snap). A matched "Float this app" rule opens the
        // window floating instead of auto-snapping it. Purely rule-driven (no
        // global default), so the same resolver serves both engines.
        snap->setFloatPredicate([this](const QString& windowId, const QString& screenId) -> bool {
            return shouldFloatByRule(windowId, screenId);
        });

        // Unfloat-fallback gate. When an unfloat has no remembered pre-float
        // zone, a matched SetUnfloatFallbackToZone rule (else the global
        // setting) decides whether the window falls back into a zone anyway.
        // The engine hands the RESOLVED restore screen so ScreenId/Mode
        // scoped rules are judged where the fallback zone would land.
        snap->setUnfloatFallbackPredicate([this](const QString& windowId, const QString& screenId) -> bool {
            return shouldUnfloatFallbackToZone(windowId, screenId);
        });

        // Open-placement resolver (snap). A matched "Snap this app to zone(s)"
        // rule snaps the opening window into the resolved zones, addressed by
        // ordinal and/or by name (the highest-priority restore-chain level),
        // superseding the retired
        // per-layout Layout::appRules. Snap-only — autotile owns placement on
        // its screens, so no resolver is wired into the autotile engine.
        snap->setPlacementZonesResolver(
            [this](const QString& windowId, const QString& screenId) -> PhosphorSnapEngine::PlacementDirective {
                return placementZonesByRule(windowId, screenId);
            });

        // Snap-specific signal: carries PhosphorProtocol::WindowStateEntry which is snap-mode-only.
        // Connected via qobject_cast since the member type is PlacementEngineBase.
        connect(snap, &PhosphorSnapEngine::SnapEngine::windowSnapStateChanged, this,
                &WindowTracker::windowStateChanged);
        connect(snap, &PhosphorSnapEngine::SnapEngine::windowFloatingClearedForSnap, this,
                [this](const QString& windowId, const QString& screenId) {
                    // Through the relay chokepoint so m_broadcastFloating
                    // tracks this emission too (see relayWindowFloatingChanged).
                    relayWindowFloatingChanged(windowId, false, screenId);
                });
        // Unified model: keep the live placement record current on every snap
        // state change (commit / uncommit) so the persisted state always matches
        // the window's actual state — including for daemon-restart-window-open.
        connect(snap, &PhosphorSnapEngine::SnapEngine::windowSnapStateChanged, this,
                [this](const QString& windowId, const PhosphorProtocol::WindowStateEntry&) {
                    // fromStateChange: a snap commit/uncommit is authoritative
                    // even for a minimized window (resnap sweeps re-zone
                    // minimized-but-assigned windows), so it must not be
                    // silenced by the minimize capture guard.
                    captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
                });
    } else if (snapEngine) {
        // Snap-mode window state signals are critical for WTS correctness.
        // A non-SnapEngine in the snap slot means state notifications are
        // lost — silently in release builds if we only Q_ASSERT here. The
        // construction-time pattern in snapservice.cpp uses qFatal for the
        // same class of misconfiguration; mirror it so debug AND release
        // both halt loudly instead of corrupting state propagation.
        qFatal(
            "WindowTracker::setEngines: snapEngine (%p) is not a SnapEngine — "
            "snap-specific signal wiring would silently drop window-state notifications",
            static_cast<void*>(snapEngine));
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // AutotileEngine navigation feedback — shared OSD path
    //
    // Both engines' navigation feedback routes through
    // WindowTracker::navigationFeedback, because EngineRuntime shows the OSD
    // from that one signal (signals.cpp) regardless of engine mode.
    //
    // SnapEngine's navigation feedback is connected by SnapService (mirrors
    // TilingService's constructor pattern). The tile requests, the float
    // changes and the screen set of autotile go through TilingService. The
    // desktop, output, cross-mode and restore requests connect to
    // WindowTracker below.
    //
    // NOTE: AutotileEngine::windowFloatingChanged is NOT relayed here.
    // The daemon intercepts it with a lambda (signals.cpp) for cross-mode
    // state management (autotile-float markers, snap-float preservation,
    // geometry application). See ADR docs/adr-snapengine-migration.md.
    // ═══════════════════════════════════════════════════════════════════════════
    if (m_autotileEngine) {
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::navigationFeedback, this,
                &WindowTracker::navigationFeedback);
        // Autotile's disabled-context gate is applied centrally at save time by the
        // WindowPlacementStore serialize keep-predicate (isPersistedContextDisabled),
        // so no engine-side disabled-context predicate injection is needed.
        //
        // Floated-position restore IS gated per-engine, mirroring snap: an
        // autotile-floated (untiled) window only returns to its recorded position
        // when the autotile `restoreFloatedWindowsOnLogin` setting (or a per-window
        // RestorePosition rule) opts it in. Same closure shape as the snap wiring
        // above, with Mode::Autotile selecting the autotile default.
        //
        // Both autotile predicates ask UNCACHED (useCache=false). Unlike the snap
        // engine, which consults them once on the open path, the autotile engine
        // reaches both from insertWindow, which backfillWindows drives mid-session
        // on an algorithm switch, a maxWindows increase and an overflow-behavior
        // change. The memoized entry carries the ScreenId / ActiveLayout the window
        // opened with, so a cached answer there would depend on which resolver
        // happened to seed the entry rather than on the layout assigned now.
        //
        // Going uncached costs the free ride the memoized entry gave these
        // predicates on the screen context, so the engine hands its insert screen
        // over as the hint and both forward it into buildContextualRuleQuery. The
        // hint is what keeps the fresh query pointed at the RIGHT screen:
        // resolveScreenForWindow consults the service and the snap engine before
        // the autotile engine, so a window carrying stale snap state would
        // resolve to the snap screen rather than the one it is landing on, and
        // the consults reached from context seeding can run before the engine
        // has keyed the window at all. The engine passes an empty hint where it
        // genuinely knows no screen, and resolveScreenForWindow's engine
        // fallbacks answer for tracked windows.
        if (m_cachedAutotileEngine) {
            m_cachedAutotileEngine->setRestorePositionPredicate(
                [this](const QString& windowId, const QString& screenHint) -> bool {
                    return shouldRestoreFloatedPosition(windowId, PhosphorZones::AssignmentEntry::Mode::Autotile,
                                                        /*useCache=*/false, screenHint);
                });
            // Open-floating gate (autotile). Same rule-driven resolver as snap; the
            // window is inserted then marked floating so it stays managed.
            m_cachedAutotileEngine->setFloatPredicate([this](const QString& windowId, const QString& screenId) -> bool {
                return shouldFloatByRule(windowId, screenId);
            });
        } else {
            // Same failure shape the scroll slot warns about below: a
            // non-AutotileEngine leaves m_cachedAutotileEngine null, so the
            // float predicate and the float-position restore predicate are
            // skipped while the generic signals stay wired. The snap slot
            // qFatals; this is at least loud.
            qCWarning(lcDbusWindow) << "setEngines: the autotile slot holds a non-AutotileEngine — autotile Float "
                                       "rules and floated-position restore will not be applied";
        }
    }

    // Cross-desktop directional move: every pipeline engine emits
    // windowDesktopMoveRequested when it re-keys a window onto another
    // virtual desktop; relay it to the KWin effect (which performs the real
    // windowToDesktops) over the mode-agnostic WindowTracking interface. The
    // engine emits it as it decides, and this direct connection resolves the
    // desktop's id in that same call, before any renumber can move the
    // number (requestDesktopMove).
    if (m_autotileEngine) {
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this,
                &WindowTracker::requestDesktopMove);
    }
    if (m_snapEngine) {
        connect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this,
                &WindowTracker::requestDesktopMove);
    }

    // Daemon-initiated cross-output directional move: a tiling-family
    // engine migrates its own state and reflows both outputs, then asks the
    // effect to treat the window's resulting outputChanged as expected (skip
    // the reactive close/open re-issue). Snap mode never performs a
    // daemon-side cross-output tiling migration; BOTH tiling engines are
    // wired (the scroll connect follows below with the rest of its block).
    //
    // The relayed marker carries no source screen: an engine arms it BEFORE it
    // migrates state or retiles either output, so the compositor's own
    // notified-screen record still names the pre-move screen and is the
    // correct source. Only the cross-mode paths, which arm after the handoff,
    // have to put the source on the wire.
    if (m_autotileEngine) {
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::windowOutputMoveExpected, this,
                [this](const QString& windowId, const QString& targetScreenId) {
                    announceOutputMove(windowId, targetScreenId, QString(), m_autotileEngine.data());
                });
    }

    // Cross-MODE directional move: a source engine reached a boundary whose
    // target context is a different tiling mode and cannot place the window
    // itself. Every pipeline engine defers here; handleCrossModeMove relinquishes from the
    // source and hands the window to the target engine (autotile insert / snap
    // zone). DirectConnection so the handoff completes synchronously within the
    // navigation call (the engine returns true expecting the window has moved).
    if (m_autotileEngine) {
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this,
                &WindowTracker::handleCrossModeMove, Qt::DirectConnection);
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::overflowMoveRequested, this,
                &WindowTracker::handleOverflowMove, Qt::DirectConnection);
        m_autotileEngine->setRuleRoutedPredicate([this](const QString& windowId, const QString& screenId) -> bool {
            return isWindowRuleRouted(windowId, screenId);
        });
        m_autotileEngine->setTargetExcludedPredicate(
            [this](const QString& windowId, const QString& screenId, int desktop, const QString& activity) -> bool {
                return isPersistedContextDisabled(screenId, desktop, activity)
                    || isWindowExcludedAt(windowId, screenId, desktop, activity);
            });
    }
    if (m_snapEngine) {
        connect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this,
                &WindowTracker::handleCrossModeMove, Qt::DirectConnection);
        connect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::overflowMoveRequested, this,
                &WindowTracker::handleOverflowMove, Qt::DirectConnection);
        m_snapEngine->setRuleRoutedPredicate([this](const QString& windowId, const QString& screenId) -> bool {
            return isWindowRuleRouted(windowId, screenId);
        });
        m_snapEngine->setTargetExcludedPredicate(
            [this](const QString& windowId, const QString& screenId, int desktop, const QString& activity) -> bool {
                return isPersistedContextDisabled(screenId, desktop, activity)
                    || isWindowExcludedAt(windowId, screenId, desktop, activity);
            });
    }

    // Cross-MODE directional swap: like the move above, but a two-way exchange —
    // handleCrossModeSwap also relinquishes the target's entry-edge partner and
    // sends it back to the focused window's vacated slot. DirectConnection for the
    // same synchronous-handoff reason.
    if (m_autotileEngine) {
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this,
                &WindowTracker::handleCrossModeSwap, Qt::DirectConnection);
    }
    if (m_snapEngine) {
        connect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this,
                &WindowTracker::handleCrossModeSwap, Qt::DirectConnection);
    }

    // Cross-MODE directional focus from an autotile boundary: autotile's plain
    // focus probes its own same-mode neighbor first and defers here only when
    // the neighbor context runs a different mode. DirectConnection so the
    // handler's out-param verdict is readable on return (see the scroll twin
    // below).
    if (m_autotileEngine) {
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this,
                &WindowTracker::handleCrossModeFocus, Qt::DirectConnection);
    }
    // Snap's focus toward a tiling monitor goes to that monitor's engine too (F422).
    if (m_snapEngine) {
        connect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this,
                &WindowTracker::handleCrossModeFocus, Qt::DirectConnection);
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // Common float-restore geometry channel
    //
    // Every pipeline engine emits the base-class geometryRestoreRequested when it
    // restore a floated window (consuming a floated WindowPlacement from the
    // unified store on reopen). Relay it to applyGeometryRequested
    // with an EMPTY zoneId: the effect places the window and treats it as
    // unmanaged (empty zoneId → clearWindowSnapped, no snap border). The engine
    // separately emits windowFloatingChanged(true) so the effect marks it
    // floating. This single relay gives every engine — current and future —
    // float-restore geometry application for free.
    // ═══════════════════════════════════════════════════════════════════════════
    const auto floatRestoreRelay = [this](const QString& windowId, const QRect& geometry, const QString& screenId) {
        if (!geometry.isValid() || fillsOutputForRestore(windowId, "float-back")) {
            return;
        }
        // The RouteToScreen translation that can follow inside this same
        // resolve reads the window's frame NEXT, and the effect's own flush
        // of the applied frame arrives only after the configure lands.
        // Remembered beside the shadow rather than written into it: the
        // shadow is the effect's account of where the window IS, and a
        // client that refuses the apply would otherwise leave a fabricated
        // rect there for the next placement capture to persist.
        m_pendingOpenGeometry.insert(shadowWindowId(windowId), geometry);
        Q_EMIT applyGeometryRequested(windowId, geometry.x(), geometry.y(), geometry.width(), geometry.height(),
                                      QString(), screenId, false,
                                      static_cast<int>(PhosphorProtocol::PlacementPurpose::Restatement));
    };
    // Gated on the MEMBERS, like every sibling connect in this method: they were
    // assigned from these same parameters above, and being QPointers they also
    // read null for an engine destroyed between assignment and here.
    // Size-only twin: every engine gives a window it leaves floating at open
    // its remembered free size back (a second instance that inherited a
    // managed sibling's zone, tile or column size from the app's own config,
    // #1106). relaySizeRestore answers it, each engine naming its own mode so
    // the restore setting of that mode decides.
    if (m_snapEngine) {
        connect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this, floatRestoreRelay);
        connect(m_snapEngine, &PhosphorEngine::PlacementEngineBase::sizeRestoreRequested, this,
                [this](const QString& windowId, const QSize& size, const QString& screenId) {
                    relaySizeRestore(PhosphorZones::AssignmentEntry::Mode::Snapping, windowId, size, screenId);
                });
    }
    if (m_autotileEngine) {
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this,
                floatRestoreRelay);
        connect(m_autotileEngine, &PhosphorEngine::PlacementEngineBase::sizeRestoreRequested, this,
                [this](const QString& windowId, const QSize& size, const QString& screenId) {
                    relaySizeRestore(PhosphorZones::AssignmentEntry::Mode::Autotile, windowId, size, screenId);
                });
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // Scrolling engine — the same generic base-class wiring the two engines
    // above receive: OSD feedback, cross-desktop moves, cross-mode handoff,
    // float-restore geometry, and the rule-driven open-floating gate.
    // Tile-request / floating / screens relays live on TilingService,
    // which the scroll engine shares.
    // ═══════════════════════════════════════════════════════════════════════════
    // Wire base-class signals for custom plugin engines registered in m_modeRegistry.
    if (m_modeRegistry) {
        for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
            if (!engine || engine == m_snapEngine.data() || engine == m_autotileEngine.data()
                || engine == m_scrollEngine.data()) {
                continue;
            }
            const QString id = engine->modeId();
            if (id == PhosphorLayout::ModeId::Snapping || id == PhosphorLayout::ModeId::Autotile
                || id == PhosphorLayout::ModeId::Scrolling) {
                continue;
            }
            connect(engine, &PhosphorEngine::PlacementEngineBase::navigationFeedback, this,
                    &WindowTracker::navigationFeedback);
            connect(engine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this,
                    &WindowTracker::requestDesktopMove);
            connect(engine, &PhosphorEngine::PlacementEngineBase::windowOutputMoveExpected, this,
                    [this, eng = QPointer(engine)](const QString& windowId, const QString& targetScreenId) {
                        announceOutputMove(windowId, targetScreenId, QString(), eng.data());
                    });
            connect(engine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this,
                    &WindowTracker::handleCrossModeMove, Qt::DirectConnection);
            connect(engine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this,
                    &WindowTracker::handleCrossModeSwap, Qt::DirectConnection);
            connect(engine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this,
                    &WindowTracker::handleCrossModeFocus, Qt::DirectConnection);
            connect(engine, &PhosphorEngine::PlacementEngineBase::overflowMoveRequested, this,
                    &WindowTracker::handleOverflowMove, Qt::DirectConnection);
            connect(engine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this, floatRestoreRelay);
            connect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateMoved, this,
                    [this, engine](const PhosphorEngine::PlacementStateKey& oldKey,
                                   const PhosphorEngine::PlacementStateKey& newKey) {
                        moveSuspendedPlaces(engine, oldKey, newKey);
                    });
            connect(engine, &PhosphorEngine::PlacementEngineBase::pinnedStateCopied, this,
                    [this, engine](const PhosphorEngine::PlacementStateKey& key,
                                   const PhosphorEngine::PlacementStateKey& newKey) {
                        copySuspendedPlaces(engine, key, newKey);
                    });
            engine->setRuleRoutedPredicate([this](const QString& windowId, const QString& screenId) -> bool {
                return isWindowRuleRouted(windowId, screenId);
            });
            engine->setTargetExcludedPredicate(
                [this](const QString& windowId, const QString& screenId, int desktop, const QString& activity) -> bool {
                    return isPersistedContextDisabled(screenId, desktop, activity)
                        || isWindowExcludedAt(windowId, screenId, desktop, activity);
                });
            m_wiredCustomEngines.append(engine);
        }
    }

    if (m_scrollEngine) {
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::navigationFeedback, this,
                &WindowTracker::navigationFeedback);
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::windowDesktopMoveRequested, this,
                &WindowTracker::requestDesktopMove);
        // Empty source screen, same reasoning as the autotile relay above.
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::windowOutputMoveExpected, this,
                [this](const QString& windowId, const QString& targetScreenId) {
                    announceOutputMove(windowId, targetScreenId, QString(), m_scrollEngine.data());
                });
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::crossModeMoveRequested, this,
                &WindowTracker::handleCrossModeMove, Qt::DirectConnection);
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::crossModeSwapRequested, this,
                &WindowTracker::handleCrossModeSwap, Qt::DirectConnection);
        // Cross-MODE directional FOCUS: emitted by scroll (here), autotile and
        // snap (above); each probes its own same-mode neighbor first and
        // defers only for a different-mode one. DirectConnection so the
        // activation lands within the navigation call, like the move/swap.
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::crossModeFocusRequested, this,
                &WindowTracker::handleCrossModeFocus, Qt::DirectConnection);
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::geometryRestoreRequested, this,
                floatRestoreRelay);
        connect(m_scrollEngine, &PhosphorEngine::PlacementEngineBase::sizeRestoreRequested, this,
                [this](const QString& windowId, const QSize& size, const QString& screenId) {
                    relaySizeRestore(PhosphorZones::AssignmentEntry::Mode::Scrolling, windowId, size, screenId);
                });
        if (auto* scroll = m_cachedScrollEngine.data()) {
            // DELIBERATE SCOPE NOTE: of the injections the scroll engine
            // takes, THIS seam owns three — the float predicate, the
            // open-params resolver, and the float-position restore predicate.
            // The engine also takes setScrollingModeResolver and
            // setContextGapProvider, but those are wired (and cleared) by the
            // daemon composition root in init_engines.cpp / lifecycle.cpp
            // because they close over daemon-owned state, not the adaptor.
            // There are no setManagedRestorePredicate /
            // setExclusionQueryProvider twins BY DESIGN. Scroll floats ride
            // the shared WTS float model (free geometry lives in the unified
            // placement record), with the engine's own gated geometry move
            // on the floating-reopen branch, and window exclusion is
            // enforced effect-side before a scroll screen ever sees the
            // open.
            scroll->setFloatPredicate([this](const QString& windowId, const QString& screenId) -> bool {
                return shouldFloatByRule(windowId, screenId);
            });
            // Float-position restore gate, the autotile shape: resolves the
            // scrollingRestoreFloatedWindowsOnLogin global plus the
            // per-window RestorePosition rule override.
            scroll->setRestorePositionPredicate([this](const QString& windowId) -> bool {
                return shouldRestoreFloatedPosition(windowId, PhosphorZones::AssignmentEntry::Mode::Scrolling);
            });
            scroll->setOpenParamsResolver(
                [this](const QString& windowId, const QString& screenId) -> PhosphorScrollEngine::ScrollOpenParams {
                    PhosphorScrollEngine::ScrollOpenParams params;
                    const QVariantMap raw = scrollOpenRuleParams(windowId, screenId);
                    if (const auto it = raw.constFind(ScrollOpenKeys::widthFraction()); it != raw.constEnd()) {
                        params.widthFraction = it->toDouble();
                    }
                    if (const auto it = raw.constFind(ScrollOpenKeys::heightFraction()); it != raw.constEnd()) {
                        params.heightFraction = it->toDouble();
                    }
                    if (const auto it = raw.constFind(ScrollOpenKeys::tabbed()); it != raw.constEnd()) {
                        params.tabbed = it->toBool();
                    }
                    if (const auto it = raw.constFind(ScrollOpenKeys::consume()); it != raw.constEnd()) {
                        params.consume = it->toBool();
                    }
                    if (const auto it = raw.constFind(ScrollOpenKeys::link()); it != raw.constEnd()) {
                        params.link = it->toBool();
                    }
                    if (const auto it = raw.constFind(ScrollOpenKeys::maximized()); it != raw.constEnd()) {
                        params.maximized = it->toBool();
                    }
                    if (const auto it = raw.constFind(ScrollOpenKeys::focused()); it != raw.constEnd()) {
                        params.focused = it->toBool();
                    }
                    if (const auto it = raw.constFind(ScrollOpenKeys::tabGroup()); it != raw.constEnd()) {
                        params.tabGroup = it->toString();
                    }
                    return params;
                });
            // Plain else: this whole block is already inside `if (m_scrollEngine)`,
            // so re-testing it read as a second condition that could fail.
        } else {
            // A non-ScrollEngine in the scroll slot leaves m_cachedScrollEngine
            // null, so the float predicate and the open-params resolver are
            // silently skipped while all eight generic signals stay wired —
            // every scrolling Float rule and every open-behavior rule becomes
            // inert with nothing in the log to say why. The snap slot qFatals
            // on the same mistake; this is at least loud.
            qCWarning(lcDbusWindow) << "setEngines: the scroll slot holds a non-ScrollEngine — scrolling Float and "
                                       "open-behavior rules will not be applied";
        }
    }

    // The evacuee park's touch watches, rewired on the new engines.
    wireEvacueeTouches();
}

void WindowTracker::relaySizeRestore(PhosphorZones::AssignmentEntry::Mode mode, const QString& windowId,
                                     const QSize& size, const QString& screenId)
{
    if (size.isEmpty() || fillsOutputForRestore(windowId, "free size")) {
        return;
    }
    // A remembered size is half of a reopen restore, and the move back to the
    // old position is the other half. Both answer to the same policy: the
    // mode's Restore...OnLogin setting and any RestorePosition rule. Asked the
    // way that mode's engine asks its own restore predicate (setEngines):
    // autotile without the memo and with the screen as hint, because it gets
    // here from insertWindow at any time in the session, and snapping and
    // scrolling through the open path's memo, which routing has stamped by
    // then. Without this, a window reopened at its old size with the setting
    // turned off.
    const bool autotile = mode == PhosphorZones::AssignmentEntry::Mode::Autotile;
    if (!shouldRestoreFloatedPosition(windowId, mode, /*useCache=*/!autotile, autotile ? screenId : QString())) {
        return;
    }
    // Same reasoning as the float relay in setEngines: the open-time
    // RouteToScreen translation reads the frame NEXT, and without this a
    // routed window carried the un-restored managed size onto its target
    // monitor. Only the size is restored here, and the position stays the
    // effect's to decide (it keeps the top-left for a drag-out and recenters a
    // fresh open), so only the size is remembered. The shadow stays what the
    // effect last reported. sizeOnly=true keeps the window where KWin put it.
    m_pendingOpenSize.insert(shadowWindowId(windowId), size);
    Q_EMIT applyGeometryRequested(windowId, 0, 0, size.width(), size.height(), QString(), screenId, true,
                                  static_cast<int>(PhosphorProtocol::PlacementPurpose::UserVerb));
}

bool WindowTracker::fillsOutputForRestore(const QString& windowId, const char* what) const
{
    // The frame of a maximized window (on both axes or on one) or of a
    // fullscreen window belongs to the compositor, so a remembered free spot
    // or size must not replace it. A
    // floating window that the user maximizes on a screen whose engine
    // releases it (a move to its own workspace) opens again in the engine of
    // the destination, and that open takes its floating record. A float-back
    // applied then moved the window off the output while the compositor still
    // reported it maximized. The capture side refuses such a frame for the
    // same reason (recordFloatingClose).
    if (!m_windowRegistry || !m_windowRegistry->fillsOutputState(windowId).value_or(false)) {
        return false;
    }
    qCInfo(lcDbusWindow) << "restore of the" << what << "of" << windowId
                         << "declined because the window is maximized or fullscreen";
    return true;
}

void WindowTracker::setRuleStore(PhosphorRules::RuleStore* store)
{
    if (m_ruleStore == store) {
        return;
    }
    m_ruleStore = store;
    // Drop the evaluator bound to the previous set; it rebuilds lazily against
    // the new one on the next per-window resolve.
    m_ruleEvaluator.reset();
}

} // namespace PhosphorEngineRuntime
