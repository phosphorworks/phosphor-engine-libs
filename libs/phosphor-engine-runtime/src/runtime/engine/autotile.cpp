// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutComputeService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorEngine/ScrollEngineBase.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <QScopeGuard>

#include <PhosphorEngineRuntime/SeedOrderFilter.h>
#include "helpers.h"
#include <QGuiApplication>
#include <QScopedValueRollback>
#include <QScreen>
#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace PhosphorEngineRuntime {

namespace {
// Follow-up panel geometry requery delay (ms): after the debounced geometry update
// completes, re-query panel geometry once so we pick up settled state (e.g. panel editor close).
// Conceptually distinct from GEOMETRY_UPDATE_DEBOUNCE_MS in daemon.cpp (which coalesces
// rapid geometry change events into a single update).
constexpr int DELAYED_PANEL_REQUERY_MS = 400;
// Upper bound (ms) on how long processPendingGeometryUpdates holds a pass back for a live
// drag. Far longer than any real drag, so the deferral is never cut short in practice; it
// only stops a stranded drag flag freezing zone geometry for the session.
constexpr int GEOMETRY_DRAG_DEFERRAL_CAP_MS = 30000;
// Reapply requested on next event loop (0); daemon state is already updated when we start the timer.
constexpr int REAPPLY_DELAY_MS = 0;
// Watchdog for the geometry-recalc completion barrier: a screen removed
// (hot-unplug, VS teardown) after its recalc was requested never delivers a
// result, which would leave the barrier's pending set non-empty forever and
// the overlay refresh lost. Generous relative to a worker-thread recalc
// (single-digit ms per layout).
constexpr int COMPUTE_BARRIER_TIMEOUT_MS = 3000;
} // anonymous namespace

bool EngineRuntime::isAnyScreenAutotile() const
{
    if (!m_layoutManager || !m_screenManager) {
        return false;
    }
    const QString activity = currentActivity();
    const QStringList effectiveIds = m_screenManager->effectiveScreenIds();
    for (const QString& screenId : effectiveIds) {
        const QString assignmentId =
            m_layoutManager->assignmentIdForScreen(screenId, currentDesktopForScreen(screenId), activity);
        // Two screens are in Autotile MODE but tile nothing, and this
        // predicate gates announcements about the algorithm in USE (the
        // algorithm-changed OSD): the explicit opt-out, and a screen the
        // router has downgraded because the tiling engine does not own it
        // (master switch off, Autotile axis context-disabled). Counting
        // either meant showing an algorithm card for a change that rearranged
        // nothing. The router answer already folds in the downgrade, so it is
        // the same question osd.cpp's filter asks.
        if (PhosphorLayout::LayoutId::isAutotile(assignmentId)
            && PhosphorLayout::LayoutId::extractAlgorithmId(assignmentId) != PhosphorZones::NoTilingAlgorithm
            && currentModeFor(screenId) == PhosphorZones::AssignmentEntry::Autotile) {
            return true;
        }
    }
    return false;
}

bool EngineRuntime::intersectsAnyLiveScreen(const QRect& geometry) const
{
    if (!geometry.isValid() || !m_screenManager) {
        return false;
    }
    const QStringList effectiveIds = m_screenManager->effectiveScreenIds();
    for (const QString& screenId : effectiveIds) {
        const QRect geom = m_screenManager->screenGeometry(screenId);
        if (geom.isValid() && geom.intersects(geometry)) {
            return true;
        }
    }
    return false;
}

QString EngineRuntime::runningModeIdForContext(const QString& screenId, int desktop, const QString& activity,
                                               QString* algorithmId, bool* routerOptOut) const
{
    if (routerOptOut) {
        *routerOptOut = false;
    }
    const QString fallbackModeId = m_modeRegistry ? m_modeRegistry->fallbackModeId() : QString();
    if (!m_layoutManager || !m_modeRegistry) {
        return fallbackModeId;
    }

    const PhosphorZones::AssignmentEntry entry = m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity);
    const QString assignedModeId = entry.effectiveModeId();
    const QString assignmentId = m_layoutManager->assignmentIdForScreen(screenId, desktop, activity);
    if (routerOptOut) {
        *routerOptOut = (assignedModeId == PhosphorLayout::ModeId::Autotile
                         && entry.tilingAlgorithm == PhosphorZones::NoTilingAlgorithm);
    }

    if (assignedModeId.isEmpty() || assignedModeId == fallbackModeId) {
        return fallbackModeId;
    }

    const PhosphorEngine::PlacementEngineBase* targetEngine = m_modeRegistry->engine(assignedModeId);
    if (!targetEngine) {
        return fallbackModeId;
    }

    PhosphorEngine::ContextClaimQuery query;
    query.screenId = screenId;
    query.desktop = desktop;
    query.activity = activity;
    query.assignedModeId = assignedModeId;
    if (const auto parsed = targetEngine->parseLayoutId(assignmentId)) {
        query.assignedPayload = *parsed;
    }
    query.defaultSuppressed = m_layoutManager->isDefaultAssignmentSuppressedForContext(screenId, desktop, activity);
    if (m_contextResolver) {
        PhosphorContext::ContextHandle handle;
        handle.screenId = screenId;
        handle.virtualDesktop = desktop;
        handle.activity = activity;
        handle.setModeId(assignedModeId);
        query.contextDisabled = m_contextResolver->isDisabled(handle);
    }

    if (!targetEngine->shouldClaimContext(query)) {
        return fallbackModeId;
    }

    if (algorithmId && assignedModeId == PhosphorLayout::ModeId::Autotile) {
        *algorithmId = PhosphorLayout::LayoutId::extractAlgorithmId(assignmentId);
    }
    return targetEngine->modeId();
}

QString EngineRuntime::routedModeIdForContext(const QString& screenId, int desktop, const QString& activity) const
{
    bool optOut = false;
    const QString running = runningModeIdForContext(screenId, desktop, activity, nullptr, &optOut);
    if (optOut && engine(PhosphorLayout::ModeId::Autotile)) {
        return PhosphorLayout::ModeId::Autotile;
    }
    return running;
}

PhosphorZones::AssignmentEntry::Mode EngineRuntime::runningModeForContext(const QString& screenId, int desktop,
                                                                          const QString& activity, QString* algorithmId,
                                                                          bool* routerOptOut) const
{
    const QString id = runningModeIdForContext(screenId, desktop, activity, algorithmId, routerOptOut);
    return PhosphorZones::AssignmentEntry::modeForWireString(id).value_or(PhosphorZones::AssignmentEntry::Snapping);
}

PhosphorZones::AssignmentEntry::Mode EngineRuntime::routedModeForContext(const QString& screenId, int desktop,
                                                                         const QString& activity) const
{
    const QString id = routedModeIdForContext(screenId, desktop, activity);
    return PhosphorZones::AssignmentEntry::modeForWireString(id).value_or(PhosphorZones::AssignmentEntry::Snapping);
}

void EngineRuntime::updateEngineScreens()
{
    if (!m_modeRegistry || !m_layoutManager || !m_screenManager) {
        return;
    }
    if (m_updateEngineScreensInProgress) {
        if (!m_updateEngineScreensQueued) {
            m_updateEngineScreensQueued = true;
            QMetaObject::invokeMethod(
                this,
                [this]() {
                    m_updateEngineScreensQueued = false;
                    updateEngineScreens();
                    flushPendingSnapZoneRestores();
                },
                Qt::QueuedConnection);
        }
        return;
    }
    m_updateEngineScreensInProgress = true;
    const auto latchReset = qScopeGuard([this]() {
        m_updateEngineScreensInProgress = false;
        m_floatsBeforeRelease.clear();
        m_screensWithSameContext.clear();
    });
    if (!m_contextResolver) {
        return;
    }

    const QSet<QString> tiledBefore = m_reshapeTracker.isEmpty() ? QSet<QString>() : tilingScreens();
    const auto noteLeftTiling = qScopeGuard([this, &tiledBefore]() {
        if (!tiledBefore.isEmpty()) {
            m_reshapeTracker.noteLeftTiling(tiledBefore - tilingScreens());
        }
    });

    const QString activity = currentActivity();
    const QString fallbackModeId = m_modeRegistry->fallbackModeId();
    auto* const tileEngine = autotileEngine();
    auto* const sEngine = scrollEngine();
    const QList<PhosphorEngine::PlacementEngineBase*> managedEngines = nonFallbackEngines();

    m_pendingSnapFloatRestores.clear();

    QHash<QString, QSet<QString>> screensByModeId;
    QHash<QString, QString> screenAlgorithms;
    const QStringList effectiveIds = m_screenManager->effectiveScreenIds();
    const auto contextsBefore = std::exchange(m_contextsInView, {});
    m_screensWithSameContext.clear();
    m_floatsBeforeRelease.clear();

    const auto anyNonFallbackActiveOn = [&managedEngines](const QString& screenId) {
        for (const PhosphorEngine::PlacementEngineBase* eng : managedEngines) {
            if (eng->isActiveOnScreen(screenId)) {
                return true;
            }
        }
        return false;
    };

    for (const QString& screenId : effectiveIds) {
        const int desktop = currentDesktopForScreen(screenId);
        const PhosphorEngine::DesktopContext shown{desktop, activity};
        m_contextsInView.insert(screenId, shown);
        if (const auto before = contextsBefore.constFind(screenId);
            before != contextsBefore.constEnd() && *before == shown) {
            m_screensWithSameContext.insert(screenId);
        }
        QString algoId;
        const QString runningModeId = runningModeIdForContext(screenId, desktop, activity, &algoId);
        if (!runningModeId.isEmpty() && runningModeId != fallbackModeId) {
            screensByModeId[runningModeId].insert(screenId);
            if (!anyNonFallbackActiveOn(screenId)) {
                presaveSnapFloats(screenId);
            }
            if (runningModeId == PhosphorLayout::ModeId::Autotile && !algoId.isEmpty()) {
                screenAlgorithms[screenId] = algoId;
            }
        }
    }
    // A split or its end replaces a screen id on the same physical monitor
    // without switching desktops: mark the replaced screen as staying on the
    // same context so a released tile restores its free geometry when the new
    // screen snaps.
    for (auto it = contextsBefore.constBegin(); it != contextsBefore.constEnd(); ++it) {
        if (m_contextsInView.contains(it.key())) {
            continue;
        }
        const bool samePhysicalContext = std::ranges::any_of(effectiveIds, [&](const QString& screenId) {
            return PhosphorIdentity::VirtualScreenId::samePhysical(screenId, it.key())
                && m_contextsInView.value(screenId) == it.value();
        });
        if (samePhysicalContext) {
            m_screensWithSameContext.insert(it.key());
        }
    }

    const QSet<QString> autotileScreens = screensByModeId.value(PhosphorLayout::ModeId::Autotile);
    const QSet<QString> scrollingScreens = screensByModeId.value(PhosphorLayout::ModeId::Scrolling);
    m_derivedScreensByModeId = screensByModeId;

    m_transitionFocusSeed.clear();

    // Capture phase for autotile.
    QSet<QString> currentAutotileScreens;
    if (tileEngine) {
        currentAutotileScreens = tileEngine->activeScreens();
        const QSet<QString> removedScreens = currentAutotileScreens - autotileScreens;
        if (tileEngine->hasDragInsertPreview()
            && (removedScreens.contains(tileEngine->dragInsertPreviewScreenId())
                || removedScreens.contains(tileEngine->dragInsertPreviewPriorScreenId()))) {
            tileEngine->cancelDragInsertPreview();
        }
        for (const QString& screenId : removedScreens) {
            const auto* const leaving = std::as_const(*tileEngine).stateForScreen(screenId);
            if (!leaving) {
                continue;
            }
            const QStringList floats = leaving->floatingWindows();
            for (const QString& window : floats) {
                const auto key = tileEngine->heldKeyForWindow(window);
                if (!key || !m_windowTracker
                    || !m_windowTracker->isSuspendedPlace(window, tileEngine->engineId(), *key)) {
                    m_floatsBeforeRelease.insert(window);
                }
            }
            const int desktop = currentDesktopForScreen(screenId);
            if (const int pinned = tileEngine->stickyPinnedDesktopForScreen(screenId);
                pinned != 0 && pinned != desktop) {
                m_lastEngineOrders[TilingStateKey{screenId, pinned, activity}] =
                    tileEngine->managedWindowOrder(screenId);
                continue;
            }
            m_lastEngineOrders[TilingStateKey{screenId, desktop, activity}] = tileEngine->managedWindowOrder(screenId);
            m_transitionFocusSeed.insert(screenId, tileEngine->managedFocusedWindow(screenId));
        }
    }

    // Capture phase for scrolling.
    captureScrollingOrders(scrollingScreens);

    // Capture phase for custom non-fallback engines.
    for (PhosphorEngine::PlacementEngineBase* eng : managedEngines) {
        if (eng == tileEngine || eng == sEngine) {
            continue;
        }
        const QSet<QString> targetScreens = screensByModeId.value(eng->modeId());
        const QSet<QString> removedScreens = eng->activeScreens() - targetScreens;
        if (eng->hasDragInsertPreview()
            && (removedScreens.contains(eng->dragInsertPreviewScreenId())
                || removedScreens.contains(eng->dragInsertPreviewPriorScreenId()))) {
            eng->cancelDragInsertPreview();
        }
        for (const QString& screenId : removedScreens) {
            const auto* const leaving = std::as_const(*eng).stateForScreen(screenId);
            if (!leaving) {
                continue;
            }
            const int desktop = currentDesktopForScreen(screenId);
            m_lastEngineOrders[TilingStateKey{screenId, desktop, activity}] = eng->managedWindowOrder(screenId);
            m_transitionFocusSeed.insert(screenId, eng->managedFocusedWindow(screenId));
        }
    }

    // Focus seed for screens entering scrolling from fallback mode.
    if (m_windowTracker && sEngine) {
        const QString focusedId = m_windowTracker->lastActiveWindowId();
        if (!focusedId.isEmpty()) {
            const QString focusedScreen = m_windowTracker->lastActiveScreenName();
            for (const QString& screenId : scrollingScreens) {
                if (anyNonFallbackActiveOn(screenId) || m_transitionFocusSeed.contains(screenId)) {
                    continue;
                }
                if (!focusedScreen.isEmpty()
                    && PhosphorScreens::ScreenIdentity::screensMatch(focusedScreen, screenId)) {
                    m_transitionFocusSeed.insert(screenId, focusedId);
                }
            }
        }
    }

    // Seed and apply autotile screens when the autotile engine is registered.
    if (tileEngine) {
        const QSet<QString> addedScreens = autotileScreens - currentAutotileScreens;
        for (const QString& screenId : addedScreens) {
            seedAutotileOrderForScreen(screenId);
            const QString captured = m_transitionFocusSeed.take(screenId);
            const QString focusedScreen = m_windowTracker ? m_windowTracker->lastActiveScreenName() : QString();
            const bool focusIsHere =
                !focusedScreen.isEmpty() && PhosphorScreens::ScreenIdentity::screensMatch(focusedScreen, screenId);
            const QString focusedId = focusIsHere ? m_windowTracker->lastActiveWindowId() : QString();
            tileEngine->setInitialFocusedWindow(screenId, focusedId.isEmpty() ? captured : focusedId);
        }
        for (const QString& screenId : autotileScreens& currentAutotileScreens) {
            const TilingStateKey key{screenId, currentDesktopForScreen(screenId), activity};
            if (!tileEngine->stateForScreen(screenId) && !m_lastEngineOrders.value(key).isEmpty()) {
                seedAutotileOrderForScreen(screenId);
            }
        }

        if (m_algorithmRegistry) {
            for (const QString& screenId : effectiveIds) {
                if (!autotileScreens.contains(screenId))
                    continue;
                QVariantMap overrides = m_settings ? m_settings->getPerScreenAutotileSettings(screenId) : QVariantMap();
                if (overrides.isEmpty() && m_settings && PhosphorIdentity::VirtualScreenId::isVirtual(screenId)) {
                    overrides = m_settings->getPerScreenAutotileSettings(
                        PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId));
                }
                const int ctxDesktop = currentDesktopForScreen(screenId);
                const QString& ctxActivity = activity;
                const PhosphorZones::ContextTilingParams tilingParams =
                    m_layoutManager->resolveContextTilingParams(screenId, ctxDesktop, ctxActivity);
                const int rawOverflow = tilingParams.overflowBehavior.value_or(
                    overrides.contains(PerScreenKeys::OverflowBehavior)
                        ? overrides.value(PerScreenKeys::OverflowBehavior).toInt()
                        : (m_settings ? m_settings->autotileOverflowBehaviorInt()
                                      : PhosphorTiles::AutotileDefaults::MinOverflowBehavior));
                const int effectiveOverflow = (rawOverflow >= PhosphorTiles::AutotileDefaults::MinOverflowBehavior
                                               && rawOverflow <= PhosphorTiles::AutotileDefaults::MaxOverflowBehavior)
                    ? rawOverflow
                    : static_cast<int>(PhosphorTiles::AutotileOverflowBehavior::Float);
                const bool contextUnlimited =
                    effectiveOverflow == static_cast<int>(PhosphorTiles::AutotileOverflowBehavior::Unlimited);
                if (screenAlgorithms.contains(screenId)) {
                    const QString screenAlgo = screenAlgorithms.value(screenId);
                    overrides[PerScreenKeys::Algorithm] = screenAlgo;
                    const QString globalAlgo = tileEngine->algorithmId();
                    if (screenAlgo != globalAlgo && !overrides.contains(PerScreenKeys::MaxWindows)
                        && !contextUnlimited) {
                        if (const auto saved = tileEngine->savedMaxWindowsForAlgorithm(screenAlgo)) {
                            overrides[PerScreenKeys::MaxWindows] = *saved;
                        } else if (auto* screenAlgoPtr = m_algorithmRegistry->algorithm(screenAlgo)) {
                            auto* globalAlgoPtr = m_algorithmRegistry->algorithm(globalAlgo);
                            if (!globalAlgoPtr) {
                                qCDebug(lcDaemon) << "updateEngineScreens: global algorithm" << globalAlgo
                                                  << "not found - injecting per-screen default MaxWindows";
                            }
                            const int runtimeMaxWindows = tileEngine->runtimeMaxWindows();
                            if (!globalAlgoPtr || runtimeMaxWindows == globalAlgoPtr->defaultMaxWindows()) {
                                overrides[PerScreenKeys::MaxWindows] = screenAlgoPtr->defaultMaxWindows();
                            }
                        } else {
                            qCWarning(lcDaemon) << "updateEngineScreens: unknown per-screen algorithm" << screenAlgo
                                                << "for screen" << screenId;
                        }
                    }
                }
                if (tilingParams.maxWindows) {
                    overrides[PerScreenKeys::MaxWindows] = *tilingParams.maxWindows;
                }
                if (tilingParams.splitRatio) {
                    overrides[PerScreenKeys::SplitRatio] = *tilingParams.splitRatio;
                }
                if (tilingParams.masterCount) {
                    overrides[PerScreenKeys::MasterCount] = *tilingParams.masterCount;
                }
                if (tilingParams.insertPosition) {
                    overrides[PerScreenKeys::InsertPosition] = *tilingParams.insertPosition;
                }
                if (tilingParams.overflowBehavior) {
                    overrides[PerScreenKeys::OverflowBehavior] = *tilingParams.overflowBehavior;
                }
                const QString effectiveAlgo = screenAlgorithms.value(screenId, tileEngine->algorithmId());
                if (!tilingParams.algorithmParamTarget.isEmpty()
                    && tilingParams.algorithmParamTarget == effectiveAlgo) {
                    overrides[PerScreenKeys::CustomParams] = tilingParams.algorithmParams;
                }

                QVariantMap current = tileEngine->perScreenOverrides(screenId);
                if (overrides != current) {
                    if (!overrides.isEmpty()) {
                        tileEngine->applyPerScreenConfig(screenId, overrides);
                    } else {
                        tileEngine->clearPerScreenConfig(screenId);
                    }
                }
            }
        }

        tileEngine->setActiveScreens(autotileScreens);

        for (const QString& screenId : autotileScreens) {
            if (!addedScreens.contains(screenId)) {
                tileEngine->scheduleRetileForScreen(screenId);
            }
        }
    }

    // Apply scrolling screens when scrolling engine is registered.
    updateScrollingScreens(scrollingScreens);

    // Apply active screens for custom non-fallback engines.
    for (PhosphorEngine::PlacementEngineBase* eng : managedEngines) {
        if (eng == tileEngine || eng == sEngine) {
            continue;
        }
        const QSet<QString> beforeScreens = eng->activeScreens();
        const QSet<QString> targetScreens = screensByModeId.value(eng->modeId());
        for (const QString& screenId : targetScreens - beforeScreens) {
            const TilingStateKey key{screenId, currentDesktopForScreen(screenId), activity};
            const QStringList order = m_lastEngineOrders.value(key);
            if (!order.isEmpty()) {
                eng->setInitialWindowOrder(screenId, order);
            }
            eng->setInitialFocusedWindow(screenId, m_transitionFocusSeed.take(screenId));
        }
        eng->setActiveScreens(targetScreens);
        if (targetScreens != beforeScreens && m_tilingService) {
            m_tilingService->notifyEngineScreensChanged(/*isDesktopSwitch=*/false);
        }
    }

    // Exclude every non-fallback engine's screens from the manual drag overlay.
    if (m_overlayService) {
        QSet<QString> allManagedScreens;
        for (auto it = screensByModeId.constBegin(); it != screensByModeId.constEnd(); ++it) {
            allManagedScreens.unite(it.value());
        }
        m_overlayService->setExcludedScreens(allManagedScreens);
    }

    qCDebug(lcDaemon) << "Updated engine screens=" << screensByModeId;

    // Drain the FLOAT half of the restore batch at the tail, for every caller — the leak class was "some caller has
    // no downstream consumer, and the stale batch teleports windows when the NEXT consumer runs". Floats are excluded
    // from every downstream resnap, so this batch is window-disjoint from whatever a consumer emits later. The zone
    // of a window that is new to snapping goes out here too, and a consumer can only repeat it. The
    // snap-ZONE half is PRESERVED: the mode-toggle and autotile-disable consumers run after this recompute and feed it
    // into preClaimedZoneIds and the batched restore — consuming it here strands previously-floated windows off their
    // zones (found the hard way).
    emitPendingSnapFloatRestoresForResnapBuffer(/*preserveZoneEntries=*/true);
    // After a restart, snapping does not hold a window on a desktop that tiled since the start. The record gives it
    // the place there, before a caller lays out what snapping holds.
    const QSet<QString> toAdoptOn = std::exchange(m_screensToAdoptOn, {});
    reconcileMembershipsForScreens(m_tilingService, QStringList(toAdoptOn.cbegin(), toAdoptOn.cend()));
    // A desktop just given the tiling opt-out drops the floats snap held there (autotile_none_float_owner).
    WindowTrackingInternal::dropOptOutFloats(m_windowTracker);
    // Mark live snapping floats on contexts that no longer run snapping as frozen,
    // and drop stale tiling/scrolling grants on contexts that left those modes.
    if (auto* const snap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine())) {
        snap->syncFrozenFloats();
    }
    if (auto* const concreteAutotile = qobject_cast<PhosphorTileEngine::AutotileEngine*>(tileEngine)) {
        concreteAutotile->dropGrantsOutsideMode();
    }
    if (auto* const concreteScroll = qobject_cast<PhosphorEngine::ScrollEngineBase*>(sEngine)) {
        concreteScroll->dropGrantsOutsideMode();
    }

    // Push the per-screen RULES-VISIBLE active layout map to the effect so
    // window-domain (appearance/animation) rules can match PhosphorEngineRules::MatchField::ActiveLayout
    // with the same vocabulary the daemon's context rules see (snapping UUID,
    // "autotile:<algo>", "scrolling:<templateUuid>", bare sentinel). Runs
    // UNCONDITIONALLY at this tail and must never move behind a
    // sets-unchanged short-circuit: a desktop switch changes the map while
    // both engines' screen sets stay identical. The adaptor owns the
    // emit-on-change dedup, so the unconditional push costs one map compare.
    if (m_tilingService) {
        QVariantMap activeLayouts;
        for (const QString& screenId : effectiveIds) {
            activeLayouts.insert(
                screenId,
                m_layoutManager->rulesVisibleActiveLayoutId(screenId, currentDesktopForScreen(screenId), activity));
        }
        m_tilingService->setActiveLayouts(activeLayouts);
    }
}

QSet<QString> EngineRuntime::diffActiveAssignments()
{
    QSet<QString> changed;
    if (!m_screenManager || !m_layoutManager) {
        return changed;
    }
    const QString activity = currentActivity();
    QHash<QString, ActiveAssignmentSnapshot> next;
    const QStringList effectiveIds = m_screenManager->effectiveScreenIds();
    next.reserve(effectiveIds.size());
    for (const QString& screenId : effectiveIds) {
        // Per-output virtual desktops (#648): each screen resolves its own desktop.
        const int desktop = currentDesktopForScreen(screenId);
        // assignmentIdForScreen returns the ACTIVE id (snapping layout uuid, or
        // "autotile:<algo>"), so this fires only when the visible layout changes
        // — e.g. a tiling-algorithm edit while the screen is in snapping mode
        // resolves to the same snapping id and is correctly ignored.
        ActiveAssignmentSnapshot snapshot;
        snapshot.assignmentId = m_layoutManager->assignmentIdForScreen(screenId, desktop, activity);
        // The shape the verdict above was resolved under, for the shape
        // handlers to compare against (ScreenReshapeTracker::noteReshaped).
        snapshot.shapeToken = screenShapeToken(screenId);
        if (const PhosphorZones::Layout* const layout = m_layoutManager->layoutForScreen(screenId, desktop, activity)) {
            snapshot.layoutId = layout->id();
        }
        next.insert(screenId, snapshot);
        if (m_activeAssignmentByScreen.value(screenId).assignmentId != snapshot.assignmentId) {
            changed.insert(screenId);
        }
    }
    // A screen that went away is a change too: it drops out of `next`, so the
    // loop above never visits it and it would otherwise vanish silently. The
    // effect caches these ids per screen and stamps them onto its window-rule
    // queries, so a dropped screen has to be announced or its last layout id
    // lingers in that cache for the rest of the session.
    //
    // Only when it HAD a layout: a screen that was already resolving to nothing
    // and then went away is an empty-to-empty transition, and broadcasting it
    // would emit a signal for a value that did not change (the effect's handler
    // would remove an entry that is not there). A removed screen that DID have a
    // layout is in the returned set, which reconcileActiveAssignments feeds to
    // the resnap and OSD paths — see the tolerance note on
    // diffActiveAssignments in daemon.h.
    for (auto it = m_activeAssignmentByScreen.constBegin(); it != m_activeAssignmentByScreen.constEnd(); ++it) {
        if (!next.contains(it.key()) && !it.value().assignmentId.isEmpty()) {
            changed.insert(it.key());
        }
    }
    // Replace wholesale so screens that went away drop out of the snapshot.
    m_activeAssignmentByScreen = std::move(next);
    // Every screen add and removal and every desktop or activity switch ends in
    // this diff, so the gap verdicts follow the same screen set and contexts
    // here. A rebase reports nothing and leaves a same-context verdict as it
    // was recorded, so a move stays for restateSnapGapChanges to find.
    m_snapGapTracker.rebase(effectiveIds, [this](const QString& screenId) {
        return snapGapVerdict(screenId);
    });
    // A context that just became the tiling opt-out frees its snapped windows in place (autotile_none_float_owner).
    WindowTrackingInternal::releaseOptOutZones(m_windowTracker, changed);
    // Mirror the fresh snapshot onto the bus-facing adaptor and broadcast the
    // screens that moved. This is the ONE resolution of "which layout is active
    // on which screen" in the daemon, and every edge that can move that value
    // already routes through here, so publishing from this spot is what keeps a
    // remote ActiveLayout matcher (the KWin effect's window-rule queries) from
    // needing to re-derive the cascade itself.
    if (m_layoutService) {
        QHash<QString, QString> activeIds;
        activeIds.reserve(m_activeAssignmentByScreen.size());
        for (auto it = m_activeAssignmentByScreen.constBegin(); it != m_activeAssignmentByScreen.constEnd(); ++it) {
            activeIds.insert(it.key(), it.value().assignmentId);
        }
        m_layoutService->publishActiveAssignments(activeIds, changed);
        // Every edge that moves a getScreenStates field other than the tiled
        // count (a desktop or activity switch, a screen add or removal, an
        // assignment apply, a rule reconcile) ends in a diff here, including
        // the ones that leave every assignment id where it was, so the
        // screen-states check is queued from this one place. The tiled count
        // queues its own (init_engines.cpp). Not once stop() has begun,
        // which cancels a queued one.
        if (!m_shuttingDown) {
            m_layoutService->scheduleScreenStatesCheck();
        }
    }
    return changed;
}

QSet<QString> EngineRuntime::tilingScreens() const
{
    if (!m_screenModeRouter || !m_screenManager) {
        return {};
    }
    const QString fallbackModeId = m_modeRegistry ? m_modeRegistry->fallbackModeId() : QString();
    const auto byMode = m_screenModeRouter->partitionByModeId(m_screenManager->effectiveScreenIds());
    QSet<QString> result;
    for (auto it = byMode.constBegin(); it != byMode.constEnd(); ++it) {
        if (!it.key().isEmpty() && it.key() != fallbackModeId) {
            result.unite(QSet<QString>(it.value().begin(), it.value().end()));
        }
    }
    return result;
}

void EngineRuntime::putBackOnZones(const QSet<QString>& screenIds)
{
    // An empty list would mean every screen.
    const QSet<QString> onZones = screenIds - tilingScreens();
    if (!onZones.isEmpty() && m_snapService) {
        m_snapService->reapplySnapZones(QStringList(onZones.begin(), onZones.end()));
    }
}

void EngineRuntime::reconcileActiveAssignments()
{
    // The screens onCompositorPixelSizeChanged and the screenGeometryChanged
    // handler marked silent are for this pass only, whichever way it ends, the suppressed early return below included:
    // a later reconcile that applies the same verdict was not asked to keep
    // quiet.
    const auto silentScope = qScopeGuard([this] {
        m_reshapeTracker.clearSilent();
    });
    // Bulk-write suppression (m_suppressAssignmentReconcile, daemon.h). The
    // assignment writers in this file flip N rules in a row and each write emits
    // RuleStore::rulesChanged synchronously; reconciling per rule would run a
    // full updateEngineScreens + resnap + OSD pass over a half-written set.
    // They used to blanket-block the whole rule store for that, which also cut
    // off rulesChanged's OTHER consumers (exclude refilter, overlay refresh, the
    // tab-color broadcast, Settings::onRuleStoreChanged, the RuleAdaptor relay
    // the effect invalidates its rule cache on). Suppressing only this one consumer
    // keeps the writers' invariant and lets the rest see the edit. Each writer
    // drives one explicit diffActiveAssignments (via its caller) once the set is
    // whole.
    if (m_suppressAssignmentReconcile) {
        return;
    }
    // If config.json has a pending or concurrent on-disk update (for example a
    // settings save that wrote config.json and rules.json back-to-back while
    // the config watcher debounce is still ticking), reload config.json first
    // so new virtual screens or setting changes are in place before rules
    // reconcile.
    syncConfigBeforeRuleReconcile();
    // A screen whose shape changed, or that an outside rule edit changed, since
    // the last reconcile counts when its verdict differs from the one it had
    // before the change, even if a diff between the two (a screen add, a layout
    // list change, a settings save) already folded the new verdict into the
    // snapshot and the diff comes back empty for it. A screen whose verdict is
    // the one of before again does not count, whatever the diff says.
    //
    // The first of two edits can have put a screen on tiling already, and the
    // screen can have left it again since.
    const QSet<QString> tiledBefore = tilingScreens() + m_reshapeTracker.leftTiling();
    const QSet<QString> changed = m_reshapeTracker.takeVerdictChanges(diffActiveAssignments());
    // Per-context tiling rules change a screen's resolved layout WITHOUT changing
    // its assignment id, so they never appear in `changed` (diffActiveAssignments
    // only tracks the active snapping-layout uuid / "autotile:<algo>" id). These
    // families need updateEngineScreens() to apply them live: tiling-PARAM rules
    // (SetMaxWindows / SetSplitRatio / SetMasterCount / SetInsertPosition /
    // SetOverflowBehavior / SetAlgorithmParam), which land in the per-screen overrides
    // map and self-retile via applyPerScreenConfig; GAP rules, which resolve
    // through the context-gap provider at retile time and rely on the force-retile
    // inside updateEngineScreens (see the comment there); SCROLLING TEMPLATE
    // rules (SetScrollingTemplate), whose id stays the bare "scrolling:" sentinel
    // while the resolved template — and so the pushed preset vocabulary — changes;
    // and the per-context SCROLLING BEHAVIOR and STRIP AXIS rules, which
    // updateScrollingScreens resolves into the same per-screen override map
    // plus the effect-owned focus-follows-mouse / crop-straddlers / vertical-
    // axis membership pushes. SetDragBehavior needs no retile — it is read
    // live by the drag adaptor.
    updateEngineScreens();
    // A rule edit that demotes a screen from tiling to snapping releases its
    // windows in the recompute above, and nothing on this path consumes the
    // preserved snap-ZONE half (the KCM apply below drains it without
    // applying). Put those windows back on their recorded zones.
    flushPendingSnapZoneRestores();
    // A desktop out of view can have left its tiling engine too.
    layOutHiddenAssignmentChanges();
    // A screen that is back on the zones of before, after tiling in between, is
    // not in `changed`, and its windows sit where the tiling put them.
    putBackOnZones(tiledBefore - changed);
    // Snapping screens resnap through the same assignmentChangesApplied handler
    // the KCM batch uses, so rule-driven and assignment-driven changes run
    // identical code. Gated on `changed` (applyChangedAssignments is a no-op for
    // an empty set) because only an assignment-id change moves windows to new
    // zones.
    //
    // Emitted for THIS set explicitly rather than staged into the adaptor's
    // m_changedScreenIds: that buffer is the bus client's save batch, and every
    // assignment write reaches here synchronously via RuleStore::rulesChanged,
    // so staging would drain the client's batch mid-save and leave its closing
    // apply with an empty set (which downstream means every screen).
    //
    // applyAssignmentChangesFor also deliberately skips the clearSaveBatchMode()
    // that applyAssignmentChanges() performs, so a rule edit landing in the
    // middle of a KCM batch does not release that client's screenLayoutChanged
    // suppression out from under it.
    applyChangedAssignments(changed);
    // The lists of what is off are rules too. The assignment stays the same when one changes.
    layOutZonesOfAnotherLayout(takeScreensOnAgain());
    reclaimWaitingZonesForLayoutChanges();
    // A gap rule edit, a color-scheme flip or a reshape under a shape-keyed gap
    // rule can move a snapping screen's gaps with no assignment change, and its
    // snapped windows keep the gaps they were placed with until restated. The
    // apply above records the screens it laid out (handleAssignmentChangesApplied),
    // so they are not restated a second time.
    restateSnapGapChanges();
}

void EngineRuntime::restateSnapGapChanges(const QSet<QString>& alreadyPlaced)
{
    // Nothing is recorded when nothing can restate: the move stays in the
    // tracker for the next pass instead of being taken and lost.
    if (!m_snapService || !m_screenManager || !m_layoutManager || m_shuttingDown) {
        return;
    }
    const QStringList moved =
        m_snapGapTracker.takeChanges(m_screenManager->effectiveScreenIds(), [this](const QString& screenId) {
            return snapGapVerdict(screenId);
        });
    QStringList toRestate;
    for (const QString& screenId : moved) {
        if (!alreadyPlaced.contains(screenId)) {
            toRestate.append(screenId);
        }
    }
    if (toRestate.isEmpty()) {
        return;
    }
    qCInfo(lcDaemon) << "Snapping gap rule verdict moved, restating screens=" << toRestate;
    // A re-statement batch like the settings gap path (m_gapResnapTimer): no OSD,
    // no Snap Assist. reapplySnapZones keeps it to the screens snapping runs on,
    // so a tiled screen's frozen snap zones are left as memory (F469).
    m_snapService->reapplySnapZones(toRestate);
}

SnapGapTracker::Verdict EngineRuntime::snapGapVerdict(const QString& screenId) const
{
    SnapGapTracker::Verdict verdict;
    verdict.desktop = currentDesktopForScreen(screenId);
    verdict.activity = currentActivity();
    if (m_layoutManager) {
        // The snapping mode and the screen's current context, as
        // DaemonGeometryResolver::contextGapOverrideFor resolves it for a snap
        // commit. The config per-monitor gaps it merges underneath are left
        // out: their changes restate through m_gapResnapTimer.
        verdict.gaps = GeometryUtils::contextGapOverrideMap(m_layoutManager->resolveContextGaps(
            screenId, verdict.desktop, verdict.activity, QStringLiteral("snapping")));
    }
    return verdict;
}

void EngineRuntime::applyChangedAssignments(const QSet<QString>& changed)
{
    if (changed.isEmpty() || !m_layoutService) {
        return;
    }
    m_layoutService->applyAssignmentChangesFor(changed);
    // The apply resnaps and announces, but the controller's current layout,
    // the global active layout and the layout filter still describe the old
    // verdict, so the cycle shortcut, zone detection and an open cheatsheet's
    // mode filter would act on it. The context-switch handlers resync through
    // the same call; the activeLayoutChanged it could fire is blocked inside.
    syncModeFromAssignments();
}

QString EngineRuntime::screenShapeToken(const QString& screenId) const
{
    if (!m_layoutManager) {
        return QString();
    }
    return PhosphorZones::LayoutRegistry::screenShapeKeyToken(m_layoutManager->screenShape(screenId));
}

ScreenReshapeTracker::Lookups EngineRuntime::reshapeTrackerLookups()
{
    ScreenReshapeTracker::Lookups lookups;
    lookups.snapshot = [this](const QString& screenId) -> std::optional<ScreenReshapeTracker::SnapshotEntry> {
        const auto snapshot = m_activeAssignmentByScreen.constFind(screenId);
        if (snapshot == m_activeAssignmentByScreen.constEnd()) {
            return std::nullopt;
        }
        return ScreenReshapeTracker::SnapshotEntry{snapshot->assignmentId, snapshot->shapeToken,
                                                   currentDesktopForScreen(screenId)};
    };
    lookups.shapeToken = [this](const QString& screenId) {
        return screenShapeToken(screenId);
    };
    lookups.assignmentId = [this](const QString& screenId) {
        return m_layoutManager
            ? m_layoutManager->assignmentIdForScreen(screenId, currentDesktopForScreen(screenId), currentActivity())
            : QString();
    };
    return lookups;
}

QSet<QString> EngineRuntime::diffSurvivingAssignments(const QSet<QString>& knownBefore)
{
    const QSet<QString> leftTiling = m_reshapeTracker.leftTiling();
    QSet<QString> changed = m_reshapeTracker.takeVerdictChanges(diffActiveAssignments());
    // The records are taken here, so the reconcile no longer does this.
    putBackOnZones(leftTiling - changed);
    for (auto it = changed.begin(); it != changed.end();) {
        it = knownBefore.contains(*it) && m_activeAssignmentByScreen.contains(*it) ? std::next(it) : changed.erase(it);
    }
    return changed;
}

std::optional<int> EngineRuntime::tiledWindowCountForScreen(const QString& screenId) const
{
    for (const PhosphorEngine::PlacementEngineBase* eng : nonFallbackEngines()) {
        if (eng->isActiveOnScreen(screenId)) {
            if (const PhosphorEngine::IPlacementState* state = std::as_const(*eng).stateForScreen(screenId)) {
                return state->tiledWindowCount();
            }
        }
    }
    return std::nullopt;
}

std::optional<int> EngineRuntime::tiledWindowCountForContext(const QString& screenId, int desktop,
                                                             const QString& activity) const
{
    if (m_resolvingTiledCountMode) {
        return std::nullopt;
    }
    const int shownDesktop = currentDesktopForScreen(screenId);
    const QString shownActivity = currentActivity();
    const int contextDesktop = desktop > 0 ? desktop : shownDesktop;
    const QString contextActivity = activity.isEmpty() ? shownActivity : activity;
    if (const auto released = m_releasedTiledCounts.constFind({screenId, contextDesktop, contextActivity});
        released != m_releasedTiledCounts.constEnd()) {
        return *released;
    }

    const QList<PhosphorEngine::PlacementEngineBase*> managed = nonFallbackEngines();
    QHash<QString, const PhosphorEngine::IPlacementState*> statesByMode;
    const PhosphorEngine::IPlacementState* anyState = nullptr;
    for (const PhosphorEngine::PlacementEngineBase* eng : managed) {
        if (const auto* state = eng->stateForContext(screenId, contextDesktop, contextActivity)) {
            statesByMode.insert(eng->modeId(), state);
            if (!anyState) {
                anyState = state;
            }
        }
    }
    if (!anyState) {
        return std::nullopt;
    }

    if (contextDesktop == shownDesktop && contextActivity == shownActivity) {
        for (const PhosphorEngine::PlacementEngineBase* eng : managed) {
            if (eng->isActiveOnScreen(screenId)) {
                if (const auto* state = statesByMode.value(eng->modeId())) {
                    return state->tiledWindowCount();
                }
            }
        }
    }

    QString modeId;
    {
        const QScopedValueRollback<bool> guard(m_resolvingTiledCountMode, true);
        modeId = runningModeIdForContext(screenId, contextDesktop, contextActivity);
    }
    const QString fallbackModeId = m_modeRegistry ? m_modeRegistry->fallbackModeId() : QString();
    if (modeId.isEmpty() || modeId == fallbackModeId) {
        return std::nullopt;
    }
    if (const auto* state = statesByMode.value(modeId)) {
        return state->tiledWindowCount();
    }
    return anyState->tiledWindowCount();
}

void EngineRuntime::scheduleReconcileActiveAssignments()
{
    if (m_reconcileAssignmentsPending) {
        return;
    }
    m_reconcileAssignmentsPending = true;
    QTimer::singleShot(0, this, [this]() {
        m_reconcileAssignmentsPending = false;
        // A trigger landing in the same event-loop turn as stop() leaves this
        // single-shot queued past teardown; without the gate a non-empty diff
        // would drive a full assignment-apply pass on a stopped daemon
        // (m_layoutService is Qt-parented and outlives the per-sender
        // connection sweep).
        if (m_shuttingDown) {
            return;
        }
        reconcileActiveAssignments();
    });
}

// Defined beside scheduleReconcileActiveAssignments rather than with the overlay
// wiring because the callers treat the two as one pair: the color-scheme flip
// and the screen-shape handlers re-drive the overlay's context verdicts with
// the assignment ones. (rulesChanged refreshes the overlay through its own
// connection in init_engines.cpp.)
void EngineRuntime::scheduleContextOverlayRefresh()
{
    if (m_contextOverlayRefreshPending) {
        return;
    }
    m_contextOverlayRefreshPending = true;
    QTimer::singleShot(0, this, [this]() {
        m_contextOverlayRefreshPending = false;
        if (m_shuttingDown || !m_overlayService) {
            return;
        }
        m_overlayService->refreshContextLockState();
        m_overlayService->refreshOverlayPropertiesIfShown();
    });
}

/**
 * @brief Deactivate autotile: flip every autotile assignment to Snapping,
 *        keeping each context's snapping layout and tiling algorithm, and set
 *        an active layout when there is none. It resnaps nothing.
 *
 * @note Callers MUST call updateEngineScreens() + updateLayoutFilter()
 *       afterward to derive per-screen state and update the layout model, and
 *       resnap the screens that left tiling themselves.
 */
void EngineRuntime::handleAutotileDisabled()
{
    // Feature disabled: flip every autotile assignment's mode to Snapping.
    // clearAutotileAssignments() preserves each screen's saved snappingLayout
    // and tilingAlgorithm fields, so a screen that was previously autotile
    // reverts to the snap layout it had before entering autotile. Screens
    // already in Snapping mode are untouched — this is what makes mixed-mode
    // setups (screen A snap + screen B autotile) recover correctly.
    if (m_layoutManager) {
        QSignalBlocker blocker(m_layoutManager.get());
        // Suppress the RECONCILE consumer of rulesChanged, not the whole store.
        // Every assignment write goes through upsertAssignmentRule and emits
        // RuleStore::rulesChanged synchronously, which drives
        // reconcileActiveAssignments — so blocking the registry alone still ran a
        // full reconcile (updateEngineScreens, resnap apply, OSD) per iteration
        // over a half-written assignment set. The store itself stays live so the
        // exclude refilter, overlay refresh, Settings and the RuleAdaptor D-Bus
        // relay still see the edit. The caller's own diffActiveAssignments()
        // republishes the snapshot once the set is whole.
        QScopedValueRollback<bool> reconcileGuard(m_suppressAssignmentReconcile, true);
        m_layoutManager->clearAutotileAssignments();
    }

    // A context that entered autotile without ever having a snap layout
    // (a fresh install, an imported config) is left without one. Its flipped
    // entry carries no snapping layout, so layoutForScreen() falls through to
    // the default layout, the same answer any unassigned context gets.
    //
    // This used to write the fallback layout into every such context, and
    // that write was destructive in both of its halves. It deleted the
    // activity-scoped entry first, and with it the tiling algorithm the flip
    // above had just kept for restoreAutotileAssignments, so turning tiling
    // back on could not restore that activity. And the entry it wrote was a
    // new rule for the screen and its current desktop at the top priority,
    // which outranks the flipped entry wherever that one is broader (a
    // screen-wide or activity entry) and kept those contexts in Snapping
    // after the restore flipped their own entry back to Autotile. Nothing
    // needs the write, because assignment resolution is per slot
    // (LayoutRegistry::resolveAssignmentEntry): a broader rule's snapping
    // layout fills the empty slot where one exists, and layoutForScreen()
    // reads a slot still empty as the default layout.
    if (m_layoutManager) {
        PhosphorZones::Layout* fallbackLayout = m_layoutManager->activeLayout();
        if (!fallbackLayout && !m_layoutManager->layouts().isEmpty()) {
            fallbackLayout = m_layoutManager->layouts().first();
        }
        // Set active layout OUTSIDE the blockers so activeLayoutChanged fires
        // and UnifiedLayoutController syncs its internal state.
        if (fallbackLayout && !m_layoutManager->activeLayout()) {
            m_layoutManager->setActiveLayout(fallbackLayout);
        }
    }
    // Deliberately NO reconcile / diff here. The sole caller (the consolidated
    // settings handler in init_services.cpp) ends with its own
    // diffActiveAssignments(), which republishes the snapshot the blocked
    // rulesChanged would otherwise have driven. Calling reconcileActiveAssignments
    // here instead ran updateEngineScreens BEFORE that caller does, which moved
    // the synchronous windowsReleased that populates m_pendingSnapFloatRestores
    // ahead of the caller's own release, and the resnap apply it triggers then
    // cleared that buffer — losing the snap-float restore the caller depends on,
    // and costing a second full resnap plus an unbudgeted OSD burst.
    // No parallel saved-floating sets to clear — each window's cross-mode state
    // lives only in its unified WindowPlacement record (single source of truth).
    // Note: resnap happens at the call site AFTER updateEngineScreens() so that
    // windowsReleased clears floating state before windows are resnapped.
}

int EngineRuntime::restoreTilingAssignments()
{
    if (!m_layoutManager) {
        return 0;
    }
    // Pre-save snap-float state BEFORE anything flips a context to autotile.
    // captureWindowPlacement routes by the window's CURRENT mode (see the
    // contract in presaveSnapFloats), so the snap slot is only recorded while
    // modeForScreen still answers Snapping. The restore below flips whole
    // contexts to Autotile, so running the presave after it would route the
    // capture to the autotile engine and lose exactly the float this exists to
    // preserve.
    presaveSnapFloats();

    // THEN restore every context a previous global disable neutered. The
    // disable walks all desktops and activities, while the conversion in
    // handleSnappingToAutotile only ever writes the current desktop, so without
    // this an off/on round trip left desktops 2..N and every activity-pinned
    // context stranded in Snapping with no way back. Running it ahead of the
    // conversion also means a restored current-desktop screen is already
    // Autotile by the time the conversion runs, so its "skip screens already on
    // autotile" guard preserves the algorithm the restore just put back rather
    // than overwriting it with the global default.
    //
    // Suppressed the same way the conversion is, and for the same reason: each
    // flipped rule emits RuleStore::rulesChanged synchronously, so an
    // unsuppressed restore would drive a full reconcile per rule over a
    // half-restored set.
    QSignalBlocker blocker(m_layoutManager.get());
    QScopedValueRollback<bool> reconcileGuard(m_suppressAssignmentReconcile, true);
    return m_layoutManager->restoreAutotileAssignments();
}

/**
 * @brief Activate autotile with snapping off: presave snap floats, restore
 *        every neutered context, then convert the current-desktop screens
 *        still on snapping.
 *
 * A screen whose resolved assignment is already autotile or scrolling, or the
 * explicit snapping opt-out, is left alone, and so is one with nothing to
 * convert to (the global default is the no-algorithm word and the screen kept
 * no algorithm of its own), and so is one whose rules the user switched off.
 * When only the rule of the desktop is off, the rules of the whole screen change.
 * @note Callers MUST call updateEngineScreens() + updateLayoutFilter() and
 *       diffActiveAssignments() afterward — this function derives no per-screen
 *       state and publishes nothing itself. See the daemon.h docblock.
 */
void EngineRuntime::handleSnappingToAutotile()
{
    if (!m_settings || !m_unifiedLayoutController || !m_layoutManager || !m_screenManager) {
        return;
    }

    // Resolve the FALLBACK algorithm from settings. Per screen, a preserved
    // per-screen algorithm wins over it (see the assignment loop below).
    QString defaultAlgoId = m_settings->defaultAutotileAlgorithm();
    if (defaultAlgoId.isEmpty()) {
        defaultAlgoId = PhosphorTiles::AlgorithmRegistry::staticDefaultAlgorithmId();
    }

    const int restored = restoreTilingAssignments();

    // Determine which screens need to be converted to autotile. Skip screens
    // that already have an autotile assignment so we preserve their per-screen
    // algorithm customization (mixed-mode: screen A snap → autotile, screen B
    // already autotile stays on its configured algorithm).
    const QString activity = currentActivity();
    const auto isSwitchedOff = [this](const QString& screenId, int desktop) {
        return m_layoutManager->hasExplicitAssignment(screenId, desktop, QString())
            && !m_layoutManager->hasEnabledAssignment(screenId, desktop, QString());
    };
    const auto hasActivityRule = [this, &activity](const QString& screenId, int desktop) {
        return !activity.isEmpty() && m_layoutManager->hasEnabledAssignment(screenId, desktop, activity);
    };
    QStringList screensToConvert;
    const QStringList effectiveIds = m_screenManager->effectiveScreenIds();
    for (const QString& screenId : effectiveIds) {
        // Per-output virtual desktops (#648): each screen resolves its own desktop.
        const int desktop = currentDesktopForScreen(screenId);
        const PhosphorZones::AssignmentEntry existingEntry =
            m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity);
        const QString existing = m_layoutManager->assignmentIdForScreen(screenId, desktop, activity);
        // Skip non-snapping screens (autotile, scrolling, or custom modes) and
        // explicit snapping opt-outs so a global autotile enable does not
        // clobber them.
        if (existingEntry.effectiveModeId() != PhosphorLayout::ModeId::Snapping
            || existing == PhosphorZones::NoSnappingLayout) {
            continue;
        }
        // Nothing to convert TO when the global default is the reserved
        // no-algorithm word and this screen has no algorithm of its own that
        // the disable preserved. Converting anyway wrote "autotile:none" as an
        // EXPLICIT per-context entry, which then outranks the global default
        // forever: configuring a default afterwards could never reach the
        // screen again, and every surface stayed silent about it. Leaving the
        // screen in Snapping keeps the enable a no-op for it and leaves no
        // durable pin behind, matching how the suppressed-default sibling
        // avoids stamping a decision the user did not make.
        if (defaultAlgoId == PhosphorZones::NoTilingAlgorithm
            && m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, activity).isEmpty()) {
            continue;
        }
        // The rules that would hold the assignment are all switched off by the user.
        if (isSwitchedOff(screenId, desktop) && isSwitchedOff(screenId, 0) && !hasActivityRule(screenId, desktop)
            && !hasActivityRule(screenId, 0)) {
            continue;
        }
        screensToConvert.append(screenId);
    }

    // The restore above can flip contexts on other desktops and activities even
    // when no current-desktop screen needs converting, so an enable that
    // restored something is not a no-op for the rest of this function (the seed
    // + assignment work below and the caller's own republish still matter).
    // Only an enable that changed nothing at all is a true no-op.
    if (screensToConvert.isEmpty() && restored == 0) {
        return; // No-op enable: do NOT mutate engine algorithm.
    }

    // Engine mutation is gated on there being screens to CONVERT, not on the
    // restore. A restored context never needs the engine's global algorithm:
    // restoreAutotileAssignments only flips entries whose tilingAlgorithm is
    // non-empty (its predicate in layoutregistry_batch.cpp is exactly
    // "Snapping mode AND non-empty tilingAlgorithm"), so no restored context
    // depends on the global id. A restored context carrying a REAL algorithm
    // reaches the engine as a PerScreenKeys::Algorithm override the next time
    // updateEngineScreens resolves it; one carrying the reserved word — the
    // predicate admits it, since the word is non-empty — is skipped by that
    // same pass's opt-out arm instead. Neither route reads the global.
    //
    // Setting the global anyway on a restore-only enable is destructive: the
    // engine's live global algorithm CAN differ from
    // settings->defaultAutotileAlgorithm() — the layout picker
    // (UnifiedLayoutController::applyEntry) and the D-Bus
    // AutotileAdaptor::setAlgorithm both move the engine without writing the
    // setting — and AutotileEngine::setAlgorithm drops m_userTunedSplitRatio /
    // m_userTunedMasterCount for every state without an algorithm of its own
    // whenever the id actually changes.
    //
    // The float presave cannot sit behind this gate: it has to run ahead of the
    // restore (see the top of this function), so it is unconditional. That is
    // safe because captureWindowPlacement is an idempotent record refresh — a
    // content-identical capture writes nothing.
    // The reserved word never reaches the engine (its setAlgorithm coerces
    // unknown ids to the registry default, the opposite of an opt-out, and
    // the coercion also drops per-screen tuning). A "none" default still
    // flows into the per-screen assignment writes below, where
    // updateEngineScreens leaves those screens out of the engine set.
    if (auto* const tileEngine = autotileEngine();
        tileEngine && !screensToConvert.isEmpty() && defaultAlgoId != PhosphorZones::NoTilingAlgorithm) {
        tileEngine->setAlgorithm(defaultAlgoId);
    }

    // Pre-seed autotile engine with zone-ordered windows BEFORE layout switch
    // so we get deterministic window ordering (zone 1 → master, zone 2 → second).
    // Only seed screens that are actually being converted.
    for (const QString& sid : screensToConvert) {
        seedAutotileOrderForScreen(sid);
    }

    // Assign autotile layout to the screens being converted. Block signals to
    // avoid N intermediate updateEngineScreens() from layoutAssigned — one
    // final call from the caller is sufficient. Write with empty activity so
    // the entry is visible to D-Bus/KCM queries that use empty activity for
    // cascading resolution.
    {
        QSignalBlocker blocker(m_layoutManager.get());
        // Suppress the RECONCILE consumer of rulesChanged, not the whole store —
        // same rationale as the restore block above. The caller's own
        // diffActiveAssignments() republishes the snapshot once the set is whole.
        QScopedValueRollback<bool> reconcileGuard(m_suppressAssignmentReconcile, true);
        for (const QString& screenId : screensToConvert) {
            // Per-output virtual desktops (#648): each screen resolves its own desktop.
            const int desktop = currentDesktopForScreen(screenId);
            // Restore this screen's own algorithm where one survives.
            // clearAutotileAssignments deliberately PRESERVES entry.tilingAlgorithm
            // when it flips a screen to Snapping, precisely so re-enabling can put
            // it back — but assignLayoutById overwrites tilingAlgorithm from the id
            // it is handed, so building one id from the global default silently
            // discarded every screen's customization on the disable/enable round
            // trip. (The "skip screens already on autotile" guard above cannot
            // cover this: after a disable, no screen is on autotile.)
            const QString screenAlgo = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, activity);
            const QString autotileId =
                PhosphorLayout::LayoutId::makeAutotileId(screenAlgo.isEmpty() ? defaultAlgoId : screenAlgo);
            // An entry of the current activity's own is converted where it
            // stands rather than deleted: it keeps that activity's snapping
            // layout for when snapping comes back (assignLayoutById carries
            // the stored fields over), and it is the entry that answers the
            // engine mode there whenever it outranks the one written below. One
            // that the user switched off answers nothing and stays off.
            if (hasActivityRule(screenId, desktop)) {
                m_layoutManager->assignLayoutById(screenId, desktop, activity, autotileId);
            }
            // A desktop rule that the user switched off stays off too. The rules
            // of the whole screen that are on change in its place. Without any
            // rule that is on, the whole screen gets a new one.
            if (!isSwitchedOff(screenId, desktop)) {
                m_layoutManager->assignLayoutById(screenId, desktop, QString(), autotileId);
                // The rule of the activity for all desktops can stand above it.
                if (hasActivityRule(screenId, 0)
                    && !PhosphorLayout::LayoutId::isAutotile(
                        m_layoutManager->assignmentIdForScreen(screenId, desktop, activity))) {
                    m_layoutManager->assignLayoutById(screenId, 0, activity, autotileId);
                }
                continue;
            }
            const bool hasScreenActivityRule = hasActivityRule(screenId, 0);
            if (hasScreenActivityRule) {
                m_layoutManager->assignLayoutById(screenId, 0, activity, autotileId);
            }
            if (m_layoutManager->hasEnabledAssignment(screenId, 0, QString())
                || (!isSwitchedOff(screenId, 0) && !hasScreenActivityRule && !hasActivityRule(screenId, desktop))) {
                m_layoutManager->assignLayoutById(screenId, 0, QString(), autotileId);
            }
        }
    }
    // No reconcile here either, for the same reason as handleAutotileDisabled:
    // the sole caller's own diffActiveAssignments() republishes the snapshot, and
    // reconciling here would fire a full resnap and a per-screen OSD burst
    // mid-enable, ahead of the caller's own updateEngineScreens.
}

QHash<TilingStateKey, QStringList> EngineRuntime::captureAutotileOrders() const
{
    QHash<TilingStateKey, QStringList> orders;
    const auto* const tileEngine = autotileEngine();
    if (!tileEngine) {
        return orders;
    }
    const QString activity = currentActivity();
    for (const QString& screenId : tileEngine->activeScreens()) {
        const int desktop = currentDesktopForScreen(screenId);
        if (!tileEngine->stateForScreen(screenId)) {
            continue;
        }
        orders[TilingStateKey{screenId, desktop, activity}] = tileEngine->managedWindowOrder(screenId);
    }
    return orders;
}

QVector<ZoneAssignmentEntry> EngineRuntime::buildAutotileRestoreEntries(const QSet<QString>& excludeWindows,
                                                                        int desktop, const QString& activity,
                                                                        const QString& onlyScreenId)
{
    QVector<ZoneAssignmentEntry> entries;
    if (!m_windowTracker || m_lastEngineOrders.isEmpty()) {
        return entries;
    }
    // No null-check on service(): the adaptor constructs and owns its service
    // (never null once the adaptor exists) — the sibling callers in this file
    // rely on the same invariant.
    PhosphorPlacement::WindowTrackingService* wts = m_windowTracker->service();
    for (auto it = m_lastEngineOrders.constBegin(); it != m_lastEngineOrders.constEnd(); ++it) {
        if (it.key().desktop != desktop) {
            continue;
        }
        if (!activity.isEmpty() && it.key().activity != activity) {
            continue;
        }
        // Scope to the toggled screen when the caller says so. The per-screen
        // mode toggle merges captured orders for EVERY active autotile screen
        // into m_lastEngineOrders, and two screens routinely share a
        // (desktop, activity) pair — without this filter the toggle emits
        // pre-tile restores for windows still happily tiled on OTHER screens
        // and teleports them to their old float positions.
        if (!onlyScreenId.isEmpty() && it.key().screenId != onlyScreenId) {
            continue;
        }
        const QString& screenId = it.key().screenId;
        for (const QString& windowId : it.value()) {
            if (excludeWindows.contains(windowId))
                continue;
            if (wts->isWindowSnapped(windowId))
                continue;
            // Minimize exception, mirroring the seed/order-resnap filters: a
            // minimized window reads as floating (suspension float) but must
            // keep its restore entry — the effect skips the geometry apply
            // for minimized windows and keeps only the bookkeeping, and the
            // unminimize path re-resolves placement.
            const bool minimized =
                wts->windowRegistry() && wts->windowRegistry()->minimizedState(windowId).value_or(false);
            if (wts->isWindowFloating(windowId) && !minimized)
                continue;
            // Strict per-instance lookup, no appId fallback. A window only ever
            // auto-tiled has no authoritative pre-float position: the
            // cross-session appId entry would teleport it to a ghost instance's
            // stale coordinates, so it stays at its tiled position. The entry
            // names the screen the restore is for (L18.S.1).
            auto geo = wts->validatedUnmanagedGeometry(windowId, screenId);
            if (geo) {
                ZoneAssignmentEntry entry;
                entry.windowId = windowId;
                entry.targetZoneId = RestoreSentinel;
                entry.targetGeometry = *geo;
                entry.targetScreenId = screenId;
                entries.append(entry);
                qCInfo(lcDaemon) << "Batched float-restore: windowId=" << windowId << "geo=" << *geo
                                 << "screen=" << screenId;
            } else {
                qCInfo(lcDaemon) << "Batched float-restore: skipping" << windowId
                                 << "— no exact per-instance pre-tile entry";
            }
        }
    }
    return entries;
}

void EngineRuntime::presaveSnapFloats(const QString& screenId)
{
    // Snapshot snap-mode window state (explicit floats AND plain free windows)
    // into the unified record BEFORE a screen leaves snapping for a tiling
    // mode, so the screen's return restores each window from the SINGLE source
    // of truth (the record's snap slot + shared free geometry) — no parallel
    // saved-float set.
    // Runs while the screen is still in snapping mode, so captureWindowPlacement
    // routes to the snap engine and records the snap slot (= floating) plus the
    // shared free geometry from the live frame.
    //
    // MINIMIZED floating windows are a deliberate no-op inside
    // captureWindowPlacement (its minimize guard): their record still holds
    // the PRE-minimize state, which is exactly what the return path restores
    // — windowsReleased's snapSnapped branch qualifies minimized windows via
    // the registry, so a snapped-then-minimized window resnaps to its zone
    // rather than needing a suspension-float slot written here.
    //
    // Reachable from `Settings::settingsChanged` (init_services.cpp) before the
    // engines exist — any synchronous re-entry into settingsChanged during the
    // D-Bus retry loop in init() would hit this path with null engine pointers.
    if (!m_windowTracker || !m_windowTracker->service() || !snapEngine()) {
        return;
    }
    PhosphorPlacement::WindowTrackingService* wts = m_windowTracker->service();
    const QStringList allIds = m_windowTracker->knownWindowIds();
    const QList<PhosphorEngine::PlacementEngineBase*> managed = nonFallbackEngines();
    for (const QString& fid : allIds) {
        bool modeFloated = false;
        for (const PhosphorEngine::PlacementEngineBase* eng : managed) {
            if (eng->isModeSpecificFloated(fid)) {
                modeFloated = true;
                break;
            }
        }
        if (modeFloated) {
            continue;
        }
        // When scoped to a screen, only snapshot windows on that screen.
        // Windows floating on other screens are not entering autotile. A
        // window with NO tracked screen is deliberately INCLUDED on every
        // per-screen toggle: it might be on the toggling screen, and the
        // capture is an idempotent record refresh — skipping on unknown would
        // drop exactly the float this presave exists to preserve.
        if (!screenId.isEmpty()) {
            const QString windowScreen = wts->screenForWindow(fid);
            if (!windowScreen.isEmpty() && windowScreen != screenId) {
                continue;
            }
        }
        m_windowTracker->captureWindowPlacement(fid);
        qCDebug(lcDaemon) << "Captured snap-float to record for" << fid << "screen=" << screenId;
    }
}

void EngineRuntime::seedAutotileOrderForScreen(const QString& screenId)
{
    auto* const tileEngine = autotileEngine();
    if (!tileEngine || !m_windowTracker) {
        return;
    }

    TilingStateKey orderKey{screenId, currentDesktopForScreen(screenId), currentActivity()};
    QStringList order = m_lastEngineOrders.value(orderKey);
    PhosphorPlacement::WindowTrackingService* wts = m_windowTracker->service();
    if (!wts) {
        qCWarning(lcDaemon) << "seedAutotileOrderForScreen: no WindowTrackingService — refusing unfiltered seed for"
                            << screenId;
        return;
    }
    if (order.isEmpty()) {
        order = wts->buildZoneOrderedWindowList(screenId);
    }
    if (!order.isEmpty()) {
        const PhosphorEngine::WindowRegistry* registry = wts->windowRegistry();
        if (!registry) {
            qCWarning(lcDaemon) << "seedAutotileOrderForScreen: no window registry —"
                                << "minimized windows cannot be filtered for" << screenId;
        }
        filterEngineSeedOrder(order, wts, registry, PhosphorEngine::WindowPlacement::autotileEngineId(),
                              seedScopeFor(screenId, orderKey.desktop));
    }

    if (!order.isEmpty()) {
        tileEngine->setInitialWindowOrder(screenId, order);
    }
}

void EngineRuntime::processPendingGeometryUpdates()
{
    if (!m_geometryUpdatePending) {
        return;
    }
    // Timer-driven entry (the geometry debounce fires from the event loop),
    // so unlike the signal-wired paths nothing upstream vouches for these
    // members during a stop() teardown window — and the same shutdown guard
    // the async tails below carry applies to the synchronous body too: a
    // debounce firing after stop() must not retile torn-down engines or
    // restart the reapply timer stop() just stopped.
    if (m_shuttingDown) {
        return;
    }
    if (!m_screenManager || !m_layoutManager || !m_layoutComputeService || !m_overlayService) {
        return;
    }

    // Hold the whole pass while a drag session is live. Plasma's floating
    // panels dock themselves the moment a dragged window touches them and
    // float again when it moves away — stock Plasma behavior, unrelated to
    // our overlay, and not ours to suppress. Every toggle changes the panel's
    // exclusive zone, our sensor reflows, and the work area moves. Running
    // the recompute on that pulls the zone rects out from under the cursor
    // mid-drag, and the drop then resolves against a rect that moved after
    // the user aimed at it.
    //
    // Re-arm rather than wire this to drop: the debounce then flushes one
    // interval after the drag ends, which also lets the panel settle back to
    // whichever state it lands in.
    //
    // BOUNDED, because the polled flag can strand: beginDrag's own note in
    // drag_protocol.cpp records that a drag which never got an endDrag stays
    // set until the NEXT beginDrag resets it, and every other clear
    // (handleWindowClosed, clearForCompositorReconnect, cancelSnap) needs an
    // external event too. Unbounded, an effect that died without
    // re-registering would freeze every zone recompute for the session. Past
    // the cap the pass runs anyway — one recompute during a "drag" longer
    // than any real gesture is the old behavior, a permanently stale work
    // area is worse.
    //
    // The cap is spent once per session the flag reports. The clock keeps
    // running while the session stays reported active, so every later pass
    // of a stranded one runs at once instead of being held for another full
    // cap, and it is invalidated only by a pass that finds no session. A
    // real drag begun while the flag is still stranded is therefore not held
    // either, until a pass sees the flag clear.
    if (m_dragResolver && m_dragResolver->isDragSessionActive()) {
        if (!m_geometryDeferralClock.isValid()) {
            m_geometryDeferralClock.start();
            m_geometryDeferralCapLogged = false;
        }
        if (m_geometryDeferralClock.elapsed() < GEOMETRY_DRAG_DEFERRAL_CAP_MS) {
            m_geometryUpdateTimer.start();
            return;
        }
        if (!m_geometryDeferralCapLogged) {
            m_geometryDeferralCapLogged = true;
            qCWarning(lcDaemon) << "Geometry update held" << m_geometryDeferralClock.elapsed()
                                << "ms for a drag session that is still reported active — running it anyway,"
                                << "and every later update until it ends; the drag state is most likely stale";
        }
    } else {
        m_geometryDeferralClock.invalidate();
    }

    // Recalculate zone geometries for each effective screen (virtual or physical)
    // so fixed-mode zones stay normalized correctly against the correct screen geometry.
    // Async: each screen's computation runs on the worker thread. A barrier
    // tracks pending screens. Supersession is tracked by per-screen
    // GENERATION (see the completion barrier below); a result below the
    // screen's current generation just advances the expectation.
    const QString activity = currentActivity();
    const QStringList screenIds = m_screenManager->effectiveScreenIds();

    auto pending = std::make_shared<QHash<QString, uint64_t>>();

    auto requestFor = [this, pending](PhosphorZones::Layout* layout, const QString& screenId, const QRectF& geom) {
        if (!layout) {
            return;
        }
        if (m_layoutComputeService->requestRecalculate(
                layout, screenId, geom, PhosphorZones::GeometryUtils::screenScale(m_screenManager.get(), screenId))) {
            pending->insert(screenId, m_layoutComputeService->currentGeneration(screenId));
        }
    };

    for (const QString& screenId : screenIds) {
        // Per-output virtual desktops (#648): each screen resolves its own desktop.
        const int desktop = currentDesktopForScreen(screenId);
        PhosphorZones::Layout* layout = m_layoutManager->layoutForScreen(screenId, desktop, activity);
        if (layout) {
            requestFor(layout, screenId,
                       GeometryUtils::effectiveScreenGeometry(m_screenManager.get(), layout, screenId));
        }
    }

    // Layouts not currently displayed on any screen are NOT recomputed here.
    // They get a fresh recalc on demand: LayoutRegistry::activeLayoutChanged and
    // layoutAssigned both trigger requestRecalculate against the relevant screen.
    // Eagerly recomputing every unassigned layout against the primary's physical
    // id used to flood the worker with O(layouts) requests per panel-change
    // burst, all keyed by one screenId, which inflated m_screenGeneration and
    // turned earlier-round results stale en masse.

    m_geometryUpdatePending = false;

    // Re-derive the scrolling screens' per-screen overrides. Native
    // templates carry fractions, so no geometry feeds the push itself. What
    // this pass is for is the rest of the resolve: per-context rule params
    // and the context gaps both re-resolve here. The engine's equality guard
    // no-ops an unchanged override map, so the pass is cheap and idempotent.
    // What makes the re-resolved values LAND is updateScrollingScreens'
    // own push: the set it hands setActiveScreens is identical to the
    // engine's current one, and that branch retiles every screen
    // unconditionally (engine_core.cpp, `screens == m_scrollingScreens`) —
    // the same guarantee scrolling.cpp's LOAD-BEARING gate leans on. The
    // retile loop below runs on every pass (hoisted above the
    // compute-barrier early return), but it is a deferred, coalesced extra
    // pass — this push stays the documented mechanism: it is what
    // re-resolves the override map, not just the geometry.
    if (auto* const sEngine = scrollEngine(); sEngine && !sEngine->activeScreens().isEmpty()) {
        updateScrollingScreens(sEngine->activeScreens());
    }

    m_screenManager->scheduleDelayedPanelRequery(DELAYED_PANEL_REQUERY_MS);

    auto* const tileEngine = autotileEngine();
    for (PhosphorEngine::PlacementEngineBase* eng : nonFallbackEngines()) {
        if (!eng->isEnabled()) {
            continue;
        }
        if (eng == tileEngine) {
            eng->retile();
        } else {
            for (const QString& screenId : eng->activeScreens()) {
                eng->scheduleRetileForScreen(screenId);
            }
        }
    }

    if (pending->isEmpty()) {
        // pending is empty only when EVERY effective screen yielded a null
        // layout (registry holds zero layouts — reachable, the template
        // store works with zero manual layouts loaded) or an invalid
        // geometry. The retiles and the settled-panel requery already ran
        // above the barrier (hoisted so this arm and the barrier path share
        // one copy), so this arm only finishes the overlay refresh.
        m_overlayService->updateGeometries();
        m_reapplyGeometriesTimer.setInterval(REAPPLY_DELAY_MS);
        m_reapplyGeometriesTimer.start();
        return;
    }

    // Completion barrier: only the service's current generation can complete a
    // screen. If another request supersedes ours, advance the expected generation
    // and wait for that result. The layout pointer in the emission is NOT
    // inspected — generation alone decides. A destroyed layout's result
    // arrives null AT the current generation and completes the screen exactly
    // like an applied one, which is the point: the barrier waits for the
    // newest outcome, whatever it was.
    //
    // Keyed by screenId ALONE, deliberately. The service's generation counter is
    // per screen and bumped by every request, so the result carrying the
    // screen's current generation IS the newest request for that screen —
    // whatever layout it computed. A competing same-screen request for a
    // DIFFERENT layout only exists when the screen's displayed layout changed
    // mid-flight (activeLayoutChanged / layoutAssigned, which request only for
    // a screen that shows the layout: see recalculateActiveLayout), and then
    // ITS result is exactly the geometry the overlay refresh needs; re-keying by
    // (screen, layout) would instead strand the barrier waiting for a
    // generation that can never arrive.
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(
        m_layoutComputeService.get(), &PhosphorZones::LayoutComputeService::geometriesComputedForGeneration, this,
        [this, pending, conn](const QString& screenId, const QUuid&, PhosphorZones::Layout*, uint64_t generation) {
            // Shutdown guard, the idiom of a daemon's asynchronous D-Bus replies:
            // stop() has already
            // hidden the overlays and stopped the reapply timer, and restarting
            // it here would push a geometry reapply at the effect against
            // torn-down engine state up to 3s after shutdown began.
            if (m_shuttingDown) {
                return;
            }
            auto expected = pending->find(screenId);
            if (expected == pending->end() || generation < expected.value()) {
                return;
            }
            const uint64_t currentGeneration = m_layoutComputeService->currentGeneration(screenId);
            if (generation < currentGeneration) {
                expected.value() = currentGeneration;
                return;
            }
            pending->remove(screenId);
            if (pending->isEmpty()) {
                QObject::disconnect(*conn);
                m_overlayService->updateGeometries();
                m_reapplyGeometriesTimer.setInterval(REAPPLY_DELAY_MS);
                m_reapplyGeometriesTimer.start();
            }
        });
    // Watchdog (see COMPUTE_BARRIER_TIMEOUT_MS): force-complete a barrier whose
    // screen disappeared mid-flight so the overlay refresh still happens and
    // the connection does not leak. A barrier that completed normally has an
    // empty pending set and an already-disconnected conn — the timeout then
    // no-ops.
    QTimer::singleShot(COMPUTE_BARRIER_TIMEOUT_MS, this, [this, pending, conn]() {
        // Same shutdown guard as the completion lambda above; the barrier
        // connection still gets torn down with the daemon.
        if (m_shuttingDown) {
            QObject::disconnect(*conn);
            return;
        }
        if (pending->isEmpty()) {
            return;
        }
        qCWarning(lcDaemon) << "Geometry recalc barrier timed out with screens still pending:" << pending->keys()
                            << "— forcing overlay refresh";
        pending->clear();
        QObject::disconnect(*conn);
        m_overlayService->updateGeometries();
        m_reapplyGeometriesTimer.setInterval(REAPPLY_DELAY_MS);
        m_reapplyGeometriesTimer.start();
    });
}

} // namespace PhosphorEngineRuntime
