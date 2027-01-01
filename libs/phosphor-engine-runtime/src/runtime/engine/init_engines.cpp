// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The engine-initialization phase of the Daemon composition root — every
// engine's construction, provider wiring and signal fan-out in the one place
// the ordering contract between them can be read top to bottom. Splitting by
// engine would scatter the cross-engine defer/reciprocity wiring this file
// exists to keep adjacent.

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include "helpers.h"
#include <PhosphorEngineRuntime/EngineRouting.h>
#include <PhosphorEngineRuntime/StripZones.h>
#include <PhosphorEngineRuntime/StripCardSerialize.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/EngineFactory.h>
#include <PhosphorEngineRuntime/ContextResolverWiring.h>
#include <PhosphorEngineRuntime/SettingsConfigStore.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/CrossSurfaceResolver.h>
#include <PhosphorEngineRuntime/AnimationBootstrap.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/AutotileService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/RuleService.h>

#include <PhosphorIdentity/WindowId.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/LayoutComputeService.h>
#include <PhosphorZones/ZoneDetector.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorEngine/ScrollEngineBase.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorContext/ContextResolver.h>
#include <PhosphorScreens/Swapper.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ExclusionRules.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>

#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <algorithm>

namespace PhosphorEngineRuntime {

namespace {

/// The ENABLED rules of @p source that can move a per-window tab-color
/// verdict, in store order: every rule carrying one of the three TabColor*
/// actions, plus every rule carrying a TERMINAL action (Exclude,
/// ExcludePlacement). The terminals matter because tabColorRuleParams resolves
/// through the full-store evaluator, whose walk stops at the first in-scope
/// terminal rule in priority order — so adding, removing or re-prioritizing a
/// blanket Exclude above a TabColor rule changes the matched windows' colors
/// while the TabColor rules themselves are byte-identical. Per-slot decoding
/// means no other rule can reach a tab-color slot.
///
/// Local rather than a PhosphorRules slicer because nothing binds this slice
/// to an evaluator — it exists only as the equality memory of the tab-color
/// broadcast guard, so a QList<Rule> is the whole contract. Disabled rules are
/// skipped for the same reason the exclusion slicers skip them: a disabled
/// rule resolves to nothing, so toggling one off must still count as a change
/// (it leaves the slice, which the compare sees) while its later edits must
/// not.
QList<PhosphorRules::Rule> tabColorRuleSliceOf(const PhosphorRules::RuleSet& source)
{
    QList<PhosphorRules::Rule> kept;
    for (const PhosphorRules::Rule& rule : source.rules()) {
        if (!rule.enabled) {
            continue;
        }
        const bool canMoveTabColors =
            std::any_of(rule.actions.cbegin(), rule.actions.cend(), [](const PhosphorRules::RuleAction& action) {
                return action.type == PhosphorEngineRules::ActionType::TabColorActive
                    || action.type == PhosphorEngineRules::ActionType::TabColorInactive
                    || action.type == PhosphorEngineRules::ActionType::TabColorUrgent
                    || action.type == PhosphorEngineRules::ActionType::Exclude
                    || action.type == PhosphorEngineRules::ActionType::ExcludePlacement;
            });
        if (canMoveTabColors) {
            kept.append(rule);
        }
    }
    return kept;
}

} // namespace

void EngineRuntime::initEnginesAndWiring()
{
    // Clear any prior init-origin borrows and reset resolver, router, registry,
    // and cross-surface resolver in reverse dependency order before rebuilding.
    if (m_overlayService) {
        m_overlayService->setContextResolver(nullptr);
        m_overlayService->setModeRegistry(nullptr);
    }
    if (m_dragResolver) {
        m_dragResolver->setContextResolver(nullptr);
        m_dragResolver->setModeRegistry(nullptr);
        m_dragResolver->setAutotileEngine(nullptr);
        m_dragResolver->setScrollEngine(nullptr);
    }
    if (m_windowTracker) {
        m_windowTracker->setContextResolver(nullptr);
        m_windowTracker->clearEngines();
    }
    if (m_unifiedLayoutController) {
        m_unifiedLayoutController->setModeRegistry(nullptr);
    }
    if (m_shortcutManager) {
        m_shortcutManager->setModeRegistry(nullptr);
        m_shortcutManager->setModeActionScreenResolver({});
    }
    m_contextResolver.reset();
    m_settingsGateAdapter.reset();
    m_screenModeAdapter.reset();
    m_workspaceStateAdapter.reset();
    m_screenModeRouter.reset();
    if (m_modeRegistry) {
        m_modeRegistry->clearEngines();
    }
    m_modeRegistry.reset();
    m_modePluginLoader.reset();
    m_crossSurfaceResolver.reset();

    ModePluginConfig pluginConfig;
    pluginConfig.discoverPlugins = m_discoverModePlugins;
    pluginConfig.searchDirectories = m_pluginSearchDirs;
    pluginConfig.appPrivatePluginDir = m_appPrivatePluginDir;
    pluginConfig.hostCapabilities = m_hostCapabilities;
    pluginConfig.explicitPlugins = m_modePluginsOverride;

    auto engines = createEngines(m_layoutManager.get(), m_windowTracker->service(), m_screenManager.get(),
                                 m_algorithmRegistry.get(), m_zoneDetector.get(), m_settings.get(),
                                 m_virtualDesktopManager.get(), m_windowRegistry.get(), pluginConfig);
    if (!engines.modeRegistry || !engines.router) {
        qFatal("EngineRuntime::initEnginesAndWiring: createEngines returned null registry or router");
    }

    m_crossSurfaceResolver = std::move(engines.crossSurfaceResolver);
    m_modePluginLoader = std::move(engines.pluginLoader);
    m_modeRegistry = std::move(engines.modeRegistry);
    m_screenModeRouter = std::move(engines.router);

    m_prevSnappingEnabled = modeEnabled(PhosphorZones::AssignmentEntry::Snapping);
    m_prevAutotileEnabled = modeEnabled(PhosphorZones::AssignmentEntry::Autotile);
    m_prevScrollingEnabled = modeEnabled(PhosphorZones::AssignmentEntry::Scrolling);

    auto& actionRegistry = PhosphorRules::ActionRegistry::instance();
    const quint64 actionRevisionBefore = actionRegistry.revision();
    m_modeRegistry->registerAllRuleActions(actionRegistry);
    if (m_ruleStore && actionRegistry.revision() != actionRevisionBefore) {
        loadRules();
    }

    if (m_shortcutManager) {
        m_shortcutManager->setModeRegistry(m_modeRegistry.get());
        m_shortcutManager->setModeActionScreenResolver([this]() {
            return resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
        });
    }

    auto* autotileEngine = qobject_cast<PhosphorTileEngine::AutotileEngine*>(this->autotileEngine());
    auto* snapEngine = qobject_cast<PhosphorSnapEngine::SnapEngine*>(this->snapEngine());
    auto* scrollEngine = qobject_cast<PhosphorEngine::ScrollEngineBase*>(this->scrollEngine());

    if (autotileEngine) {
        autotileEngine->setLiveMinSizeReports(m_liveMinSizeReports);
        autotileEngine->setHostDrivenVirtualScreens(true);
    }

    if (scrollEngine) {
        scrollEngine->setContextGapProvider(
            [this](const QString& screenId, int desktop, const QString& activity) -> QVariantMap {
                if (!m_layoutManager || screenId.isEmpty()) {
                    return {};
                }
                const int resolvedDesktop = desktop > 0 ? desktop : currentDesktopForScreen(screenId);
                const QString resolvedActivity = desktop > 0 ? activity : currentActivity();
                return GeometryUtils::mergeConfigPerScreenGaps(
                    GeometryUtils::contextGapOverrideMap(m_layoutManager->resolveContextGaps(
                        screenId, resolvedDesktop, resolvedActivity, QStringLiteral("scrolling"))),
                    m_settings.get(), screenId);
            });

        scrollEngine->setScrollingModeResolver([this](const QString& screenId, int desktop, const QString& activity) {
            return routedModeIdForContext(screenId, desktop, activity) == PhosphorLayout::ModeId::Scrolling;
        });

        scrollEngine->setPresetHandlers(
            [this](const QString&) -> QList<PhosphorEngine::PlacementModePreset> {
                QList<PhosphorEngine::PlacementModePreset> presets;
                if (!m_layoutManager || !m_layoutManager->scrollingTemplateStore()) {
                    return presets;
                }
                const auto templates = m_layoutManager->scrollingTemplateStore()->templates();
                presets.reserve(templates.size() + 1);
                for (const PhosphorZones::ScrollingTemplate& templ : templates) {
                    presets.append(PhosphorEngine::PlacementModePreset{
                        .id = templ.id.toString(),
                        .name = templ.name,
                        .description = templ.description,
                        .icon = QStringLiteral("view-column"),
                        .isNone = false,
                        .metadata = {},
                    });
                }
                presets.append(PhosphorEngine::PlacementModePreset{
                    .id = QString(PhosphorZones::NoScrollingTemplate),
                    .name = QStringLiteral("None"),
                    .description = {},
                    .icon = {},
                    .isNone = true,
                    .metadata = {},
                });
                return presets;
            },
            [this, scrollEnginePtr = QPointer(scrollEngine)](const QString& screenId, const QString& presetId,
                                                             bool sessionOnly) -> bool {
                if (!m_layoutManager || screenId.isEmpty()) {
                    return false;
                }
                QString templateId = presetId;
                if (PhosphorLayout::LayoutId::hasModePrefix(presetId)) {
                    if (!scrollEnginePtr) {
                        return false;
                    }
                    const std::optional<QString> parsed = scrollEnginePtr->parseLayoutId(presetId);
                    if (!parsed) {
                        return false;
                    }
                    templateId = *parsed;
                }
                if (!templateId.isEmpty() && templateId != PhosphorZones::NoScrollingTemplate) {
                    const QUuid parsed = QUuid::fromString(templateId);
                    const PhosphorZones::ScrollingTemplateStore* store = m_layoutManager->scrollingTemplateStore();
                    if (parsed.isNull() || (store && !store->contains(parsed))) {
                        return false;
                    }
                    templateId = parsed.toString();
                }
                const int desktop = m_layoutManager->currentVirtualDesktopForScreen(screenId);
                const QString activity = currentActivity();
                if (sessionOnly) {
                    PhosphorZones::LayoutRegistry::AssignmentUpdate update;
                    update.screenId = screenId;
                    update.virtualDesktop = desktop;
                    update.activity = activity;
                    update.entry = m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity);
                    update.entry.setModeId(QString(PhosphorLayout::ModeId::Scrolling));
                    update.entry.setPayload(QString(PhosphorLayout::ModeId::Scrolling), templateId);
                    m_layoutManager->setSessionAssignmentEntries({update});
                    return true;
                }
                return m_layoutManager->assignScrollingTemplate(screenId, desktop, activity, templateId);
            });
    }

    m_overlayService->setModeRegistry(m_modeRegistry.get());
    m_overlayService->setScrollZonesProvider([this](const QString& screenId) -> QVariantList {
        const PhosphorEngine::PlacementEngineBase* eng =
            m_modeRegistry ? m_modeRegistry->activeEngineForScreen(screenId) : nullptr;
        if (!eng) {
            return {};
        }
        return eng->overlayVisualModel(screenId, QStringLiteral("navZones"), {})
            .value(QStringLiteral("zones"))
            .toList();
    });

    m_overlayService->setLayoutSupportResolver([this](const QString& screenId) {
        return static_cast<int>(layoutSupportForScreen(screenId));
    });

    m_overlayService->setAutotileActiveResolver([this](const QString& screenId) {
        return isAutotileScreen(screenId);
    });

    m_overlayService->setDragInsertSelectorResolver([this](const QString& screenId) {
        return dragInsertSelectorForScreen(screenId);
    });

    m_overlayService->setStripCardsProvider(
        [this](const QString& screenId, const QString& excludeWindowId) -> QVariantList {
            const PhosphorEngine::PlacementEngineBase* eng =
                m_modeRegistry ? m_modeRegistry->activeEngineForScreen(screenId) : nullptr;
            if (!eng || !eng->providesDragInsertSelector()) {
                return {};
            }
            return eng
                ->overlayVisualModel(screenId, QStringLiteral("stripCards"),
                                     {{QStringLiteral("excludeWindowId"), excludeWindowId}})
                .value(QStringLiteral("cards"))
                .toList();
        });
    m_overlayService->setStripAxisProvider([this](const QString& screenId) -> bool {
        const PhosphorEngine::PlacementEngineBase* eng =
            m_modeRegistry ? m_modeRegistry->activeEngineForScreen(screenId) : nullptr;
        if (!eng) {
            return false;
        }
        return eng->overlayVisualModel(screenId, QStringLiteral("stripAxis"), {})
            .value(QStringLiteral("vertical"))
            .toBool();
    });

    if (autotileEngine) {
        autotileEngine->setContextGapProvider([this](const QString& screenId) -> QVariantMap {
            if (!m_layoutManager || screenId.isEmpty()) {
                return {};
            }
            return GeometryUtils::mergeConfigPerScreenGaps(
                GeometryUtils::contextGapOverrideMap(m_layoutManager->resolveContextGaps(
                    screenId, currentDesktopForScreen(screenId), currentActivity(), QStringLiteral("tiling"))),
                m_settings.get(), screenId);
        });
    }

    m_workspaceStateAdapter =
        std::make_unique<DaemonWorkspaceStateAdapter>(m_virtualDesktopManager.get(), m_activityManager.get());
    m_screenModeAdapter = std::make_unique<DaemonScreenModeAdapter>(m_screenModeRouter.get());
    m_settingsGateAdapter = std::make_unique<DaemonSettingsGateAdapter>(m_settings.get(), m_layoutManager.get());
    m_contextResolver = std::make_unique<PhosphorContext::ContextResolver>(
        m_workspaceStateAdapter.get(), m_screenModeAdapter.get(), m_settingsGateAdapter.get());
    m_overlayService->setContextResolver(m_contextResolver.get());

    m_dragResolver->setContextResolver(m_contextResolver.get());
    m_windowTracker->setContextResolver(m_contextResolver.get());

    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (!engine) {
            continue;
        }
        connect(engine, &PhosphorEngine::PlacementEngineBase::settingsPersistRequested, this, [this]() {
            m_settings->save();
        });
        engine->refreshConfigFromSettings();
    }

    m_dragResolver->setModeRegistry(m_modeRegistry.get());
    m_dragResolver->setAutotileEngine(autotileEngine);
    m_dragResolver->setScrollEngine(scrollEngine);

    if (snapEngine) {
        m_windowTracker->service()->setSnapStateResolver(PhosphorPlacement::snapStateResolverFor(snapEngine));
        m_windowTracker->service()->setSnapEngine(snapEngine);
        snapEngine->setWindowRegistry(m_windowRegistry.get());
        snapEngine->setExcludeRuleSet(&m_excludeRuleSet);
    } else {
        m_windowTracker->service()->setSnapStateResolver({});
        m_windowTracker->service()->setSnapEngine(nullptr);
    }
    m_excludeRuleSet.setRules(
        PhosphorEngineRules::ExclusionRules::excludePlacementRulesFrom(m_ruleStore->ruleSet()).rules());
    m_windowTracker->pruneExcludedPlacements(
        PhosphorEngineRules::ExclusionRules::applicationExcludePatternsFrom(m_excludeRuleSet));

    auto refilterExcludeRules = [this, snapEnginePtr = QPointer(snapEngine)] {
        if (!m_ruleStore) {
            return;
        }
        if (m_modeRegistry && m_modeRegistry->contains(QString(PhosphorLayout::ModeId::Snapping)) && !snapEnginePtr) {
            return;
        }
        const QList<PhosphorRules::Rule> newSlice =
            PhosphorEngineRules::ExclusionRules::excludePlacementRulesFrom(m_ruleStore->ruleSet()).rules();
        if (newSlice == m_excludeRuleSet.rules()) {
            return;
        }
        m_excludeRuleSet.setRules(newSlice);
        m_windowTracker->pruneExcludedPlacements(
            PhosphorEngineRules::ExclusionRules::applicationExcludePatternsFrom(m_excludeRuleSet));
    };
    // The rule store is constructed once in the Daemon ctor and SURVIVES a
    // stop() → init() cycle, so re-wiring here would stack duplicates of every rulesChanged
    // subscription below (the exclude refilter, the overlay refresh, the assignment reconcile
    // and the tab-color broadcast). Sever every rulesChanged
    // connection targeting the daemon first; all of them are (re)established
    // right here.
    disconnect(m_ruleStore.get(), &PhosphorRules::RuleStore::rulesChanged, this, nullptr);
    connect(m_ruleStore.get(), &PhosphorRules::RuleStore::rulesChanged, this,
            [refilterExcludeRules](bool /*persisted*/) {
                refilterExcludeRules();
            });

    // A rule edit can change the live context-lock state (e.g. toggling,
    // re-prioritizing or re-matching a LockContext rule) without touching the
    // manual lock store, so the ISettings::settingsChanged refresh that keeps
    // open zone selectors / the layout picker in sync would miss it. Re-push
    // the lock state to any open overlay on every rule change. QPointer guards
    // the shutdown window (overlay reset before ~EngineRuntime disconnects).
    //
    // Deliberately UNCONDITIONAL, with no slice-equality guard like the exclude path above, whose
    // work is expensive (a placement-store walk and an evaluator revision bump).
    // refreshContextLockState acts only on live selector / picker slots, and
    // refreshOverlayPropertiesIfShown returns unless the overlay is shown; when it is, it reloads
    // the Loader of any slot whose shader use flipped and re-pushes geometry. rulesChanged fires on
    // every accepted mutation, an identical updateRule included, and these refreshes are cheap
    // enough that no guard is worth it.
    connect(m_ruleStore.get(), &PhosphorRules::RuleStore::rulesChanged, this,
            [overlay = QPointer(m_overlayService.get())](bool /*persisted*/) {
                if (overlay) {
                    overlay->refreshContextLockState();
                    // A rule change can also alter the resolved overlay shader /
                    // style for the active context; re-apply it live if the
                    // overlay is currently shown (no-op otherwise).
                    overlay->refreshOverlayPropertiesIfShown();
                }
            });

    // A rule edit that changes the ACTIVE context's resolved assignment (engine
    // mode / snapping layout / tiling algorithm) must move live windows — resnap
    // snapping screens, retile autotile screens. The legacy assignment-apply path
    // (assignmentChangesApplied) only fires for setAssignmentEntry-driven edits,
    // so rule-driven changes were silently not applied. reconcileActiveAssignments
    // diffs the per-screen active assignment and drives the same apply path for
    // the screens that actually changed (a no-op for appearance/exclude/lock
    // edits, which don't alter the active assignment).
    //
    // DEFERRED, never inline: rulesChanged is emitted synchronously from
    // inside every store mutation, and the daemon's own assignment writes
    // (mode toggle, quick layouts, KCM batch) are stored as rules via the
    // ContextRuleBridge. Reconciling inline re-entered the full KCM
    // assignment-apply path in the middle of the write's own apply —
    // duplicate OSDs, a duplicate resnapToNewLayout, and a resnap that
    // raced the engine flip (dolphin snapped to a zone rect on a screen
    // mid-flip into scrolling). One event-loop pass later the write's
    // layoutAssigned tail has re-primed m_activeAssignmentByScreen, so a
    // self-inflicted edit diffs empty and only genuinely external rule
    // edits (D-Bus setAllRules / file reload) still move windows. The
    // pending flag compresses a mutation burst (KCM batch) into one pass.
    connect(m_ruleStore.get(), &PhosphorRules::RuleStore::rulesChanged, this, [this](bool /*persisted*/) {
        scheduleReconcileActiveAssignments();
    });
    // The reconcile above is queued, and a diff that runs before it takes the
    // change out of the snapshot without moving a window: the layoutAssigned of
    // a session switch that the edit ends, and the settings handler, for a gap
    // rule in the same edit or a config.json saved with it. So the layout that
    // each screen has is recorded here, before any of them. The reconcile
    // compares it with the layout at the end, because a second edit or a new
    // default in config.json can still change the layout or bring the old one
    // back. The registry connects to the store first, so this comes ahead of
    // the other receivers of the same rulesChanged. Disconnect-first, because
    // m_layoutManager survives a stop() → init() cycle.
    disconnect(m_layoutManager.get(), &PhosphorZones::LayoutRegistry::outsideRuleEdit, this, nullptr);
    connect(m_layoutManager.get(), &PhosphorZones::LayoutRegistry::outsideRuleEdit, this,
            [this](const QSet<QPair<QString, int>>& contexts) {
                if (!m_shuttingDown) {
                    m_reshapeTracker.noteEdited(m_screenManager->effectiveScreenIds());
                    // The reconcile covers only the desktops in view.
                    if (m_layoutService) {
                        m_layoutService->announceRuleEdit(contexts);
                    }
                }
            });

    // A system color-scheme flip changes Field::ColorScheme rule verdicts
    // WITHOUT a rule-set revision bump. The registry's cached context
    // resolvers self-heal through the |cs: cache-key component; what does not
    // self-heal is state already applied from an old verdict, so mirror the
    // rulesChanged re-resolution: drop the WTA's tab-color memo,
    // reconcile the per-screen assignments (same deferred pending-flag shape
    // as above) and refresh the live selector / overlay surfaces.
    //
    // Duplicate-stacking is prevented by registering the handle in the shared
    // settings-wiring list rather than by a (sender, signal, receiver) sweep:
    // init() drops that list wholesale at the top of
    // initLayoutAndSettingsWiring, which runs earlier in the same pass, so a
    // stop() -> init() cycle drops last cycle's handle before this line
    // reinstalls it. The sweep this replaced was only safe while the daemon was
    // the sole subscriber to the signal.
    m_layoutSettingsWiringConnections.append(
        connect(m_settings.get(), &ISettings::systemColorSchemeChanged, this, [this]() {
            // FIRST, and synchronously: the WTA drops its tab-color memo (the shared evaluator
            // memo stays on purpose, see invalidateRuleMemosForColorSchemeChange), and that has
            // to precede anything below that could re-resolve it with the old token.
            if (m_windowTracker) {
                m_windowTracker->invalidateRuleMemosForColorSchemeChange();
            }
            // The effect's tab-color cache is the same staleness with a
            // different owner: a scheme flip moves ColorScheme-conditioned
            // verdicts with no revision bump, so it must re-query too. Emitted
            // right after the memo clear, so the re-queries this triggers
            // resolve against the new token.
            if (m_tilingService) {
                m_tilingService->relayScrollTabColorsChanged();
            }
            // The overlay refreshes are DEFERRED, unlike the inline shape this
            // block inherited from the rulesChanged twin. They are not the cheap,
            // self-bounding reads that shape assumed: refreshOverlayPropertiesIfShown
            // can reach recreateOverlayWindowsOnTypeMismatch, which flips a slot's useShader,
            // reloads its Loader and restarts the shader loop (no surface is recreated), and this
            // handler runs while the application's palette-change event is still being
            // delivered. One event-loop pass later the palette has settled.
            //
            // Its OWN latch rather than the reconcile's: sharing that flag would
            // let a rule edit landing in the same turn swallow the scheme flip's
            // refresh entirely and leave a visible overlay on the old palette.
            scheduleContextOverlayRefresh();
            scheduleReconcileActiveAssignments();
        }));

    // Deleting a layout moves resolved assignments without touching a single
    // rule: the assignment entry keeps naming the dead uuid, the cascade stops
    // resolving it, and the level-1 default provider refuses it too (see the
    // dead-id guard in initLayoutAndSettingsWiring). Nothing on the rulesChanged
    // path fires for that, so the published active-layout map kept naming a
    // layout the user removed and the effect's ActiveLayout matcher with it.
    // No reconcile: the OSD apply belongs to assignment edits, and
    // diffActiveAssignments reads layouts without mutating them, so this
    // cannot re-enter layoutsChanged. The windows of a screen that runs another
    // layout now go to its zones, for example when the file of its layout is
    // back. A changed assignment is in the snapshot already, and its own apply
    // moves the windows. A reconcile that waits goes first, and this takes
    // only what it left.
    //
    // Disconnect-first for the same reason as the rulesChanged sweep above:
    // m_layoutManager survives a stop() → init() cycle, and it is a mixed sender
    // that stop() deliberately does not blanket-sever. No other daemon-receiver
    // handler sits on this signal, so the targeted sweep only drops our own.
    disconnect(m_layoutManager.get(), &PhosphorZones::LayoutRegistry::layoutsChanged, this, nullptr);
    connect(m_layoutManager.get(), &PhosphorZones::LayoutRegistry::layoutsChanged, this, [this]() {
        const QHash<QString, ActiveAssignmentSnapshot> before = m_activeAssignmentByScreen;
        diffActiveAssignments();
        if (m_shuttingDown) {
            return;
        }
        wireLayoutModifiedSignals();
        QSet<QString> screens;
        for (const auto& [screenId, now] : m_activeAssignmentByScreen.asKeyValueRange()) {
            if (const auto old = before.constFind(screenId); old != before.cend() && old->layoutId != now.layoutId) {
                screens.insert(screenId);
            }
        }
        if (!m_reconcileAssignmentsPending) {
            layOutZonesOfAnotherLayout(screens);
            reclaimWaitingZonesForLayoutChanges();
            return;
        }
        QTimer::singleShot(0, this, [this, screens] {
            if (!m_shuttingDown) {
                layOutZonesOfAnotherLayout(screens);
                reclaimWaitingZonesForLayoutChanges();
            }
        });
    });

    // Prime the snapshot from the initial rule set so the first real rule edit
    // diffs against the live assignments rather than an empty baseline. A
    // record from before it compares with nothing that is laid out now.
    m_reshapeTracker.clearRecords();
    diffActiveAssignments();
    wireLayoutModifiedSignals();
    primeSnappingContextSnapshots();

    // Wire persistence delegates for built-in engines through WTA.
    if (snapEngine) {
        snapEngine->setPersistenceDelegate(
            [wta = QPointer(m_windowTracker)]() {
                if (wta)
                    wta->saveState();
            },
            [wta = QPointer(m_windowTracker)]() {
                if (wta)
                    wta->loadState();
            });
    }
    if (autotileEngine) {
        autotileEngine->setPersistenceDelegate(
            [wta = QPointer(m_windowTracker)]() {
                if (wta)
                    wta->saveState();
            },
            [wta = QPointer(m_windowTracker)]() {
                if (wta)
                    wta->loadState();
            });
    }

    // Wire mode registry and compatibility engine pointers onto WTA.
    m_windowTracker->setModeRegistry(m_modeRegistry.get());
    m_windowTracker->setEngines(snapEngine, autotileEngine, scrollEngine);

    // Per-engine float state and mode ownership routing through PlacementModeRegistry.
    {
        EngineRouting::ModeRoutingInputs routing;
        routing.trackedScreen = [this](const QString& windowId) {
            return m_windowTracker && m_windowTracker->service() ? m_windowTracker->service()->screenForWindow(windowId)
                                                                 : QString();
        };
        routing.placeOnScreen = [this](const QString& windowId, const QString& screenId) {
            const int screenCurrent = currentDesktopForScreen(screenId);
            const QString activityNow = currentActivity();
            EngineRouting::WindowPlace place{screenCurrent, activityNow};
            const PhosphorPlacement::WindowTrackingService* wts =
                m_windowTracker ? m_windowTracker->service() : nullptr;
            if (wts && wts->windowRegistry()) {
                if (const auto ctx = wts->windowRegistry()->windowContext(
                        ::PhosphorIdentity::WindowId::extractInstanceId(windowId))) {
                    place.desktop = ctx->effectiveDesktop(screenCurrent);
                    place.activity = ctx->effectiveActivity(place.activity);
                }
            }
            place.inView = place.desktop == screenCurrent && place.activity == activityNow;
            return place;
        };
        routing.configuredModeId = [this](const QString& screenId, int desktop, const QString& activity) {
            return routedModeIdForContext(screenId, desktop, activity);
        };
        routing.liveModeId = [this](const QString& screenId) {
            return m_screenModeRouter ? m_screenModeRouter->modeIdFor(screenId) : QString();
        };
        routing.heldModeId = [this](const QString& windowId) -> QString {
            for (const PhosphorEngine::PlacementEngineBase* engine : nonFallbackEngines()) {
                if (engine && !engine->heldScreenForWindow(windowId).isEmpty()) {
                    return engine->modeId();
                }
            }
            return {};
        };
        routing.fallbackModeId = m_modeRegistry ? m_modeRegistry->fallbackModeId() : QString();

        auto screenModeIdForWindow = [routing](const QString& windowId) -> QString {
            return EngineRouting::windowEngineModeId(routing, windowId);
        };

        m_windowTracker->service()->setModeEngineIdResolver(
            [this, routing](const QString& windowId, const QString& screenId) -> QString {
                return EngineRouting::engineIdForModeId(EngineRouting::windowEngineModeId(routing, windowId, screenId),
                                                        m_modeRegistry.get());
            });

        m_windowTracker->service()->setSuspendedPlaceResolver(
            [tracker = QPointer(m_windowTracker)](const QString& windowId, const QString& engineId,
                                                  const PhosphorEngine::PlacementStateKey& key) {
                return tracker && tracker->isSuspendedPlace(windowId, engineId, key);
            });

        m_windowTracker->service()->setEngineFloatResolver(
            [this, screenModeIdForWindow](const QString& windowId) -> bool {
                const QString modeId = screenModeIdForWindow(windowId);
                const PhosphorEngine::PlacementEngineBase* engine = this->engine(modeId);
                return engine && engine->isWindowFloating(windowId);
            });

        m_windowTracker->service()->setContextFloatResolver(
            [this](const QString& windowId, const PhosphorEngine::PlacementStateKey& key) -> bool {
                const QString modeId = routedModeIdForContext(key.screenId, key.desktop, key.activity);
                const PhosphorEngine::PlacementEngineBase* engine = this->engine(modeId);
                const auto* const state =
                    engine ? engine->stateForContext(key.screenId, key.desktop, key.activity) : nullptr;
                return state && state->isFloating(windowId);
            });

        m_windowTracker->service()->setEngineFloatWriter(
            [screenModeIdForWindow, snapEnginePtr = QPointer(snapEngine)](const QString& windowId, bool floating) {
                if (screenModeIdForWindow(windowId) != PhosphorLayout::ModeId::Snapping) {
                    return;
                }
                if (snapEnginePtr) {
                    snapEnginePtr->setFloating(windowId, floating);
                }
            });

        m_windowTracker->service()->setEngineFloatLister([this]() -> QStringList {
            QStringList candidates;
            for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
                candidates += engine->floatingWindows();
            }
            const PhosphorPlacement::WindowTrackingService* wts =
                m_windowTracker ? m_windowTracker->service() : nullptr;
            return EngineRouting::ownedFloatingWindows(candidates, [wts](const QString& windowId) {
                return !wts || wts->isWindowFloating(windowId);
            });
        });

        m_windowTracker->service()->setAutotileModePredicate([screenModeIdForWindow](const QString& windowId) -> bool {
            return screenModeIdForWindow(windowId) == PhosphorLayout::ModeId::Autotile;
        });

        m_windowTracker->service()->setEngineTiledPredicate([this](const QString& windowId) -> bool {
            for (const PhosphorEngine::PlacementEngineBase* engine : nonFallbackEngines()) {
                if (engine && engine->isWindowTiled(windowId) && !engine->heldScreenForWindow(windowId).isEmpty()) {
                    return true;
                }
            }
            return false;
        });
    }

    if (snapEngine) {
        snapEngine->setModeRegistry(m_modeRegistry.get());
        snapEngine->setNavigationStateProvider(m_windowTracker);

        connect(snapEngine, &PhosphorSnapEngine::SnapEngine::windowSnapStateChanged, this,
                [this](const QString& windowId, const PhosphorProtocol::WindowStateEntry& entry) {
                    if (entry.changeType != QLatin1String("snapped")) {
                        return;
                    }
                    for (PhosphorEngine::PlacementEngineBase* engine : nonFallbackEngines()) {
                        engine->clearModeSpecificFloatMarker(windowId);
                        engine->releaseWindowOffScreen(windowId, entry.screenId);
                    }
                    if (m_tilingService) {
                        m_tilingService->forgetTileOffScreen(windowId, entry.screenId);
                    }
                });
        connect(snapEngine, &PhosphorEngine::PlacementEngineBase::windowFloatingChanged, this,
                [this](const QString& windowId, bool floating, const QString& screenId) {
                    if (floating || !m_tilingService) {
                        return;
                    }
                    for (const PhosphorEngine::PlacementEngineBase* engine : nonFallbackEngines()) {
                        if (engine->isWindowTracked(windowId)) {
                            return;
                        }
                    }
                    m_tilingService->forgetTileOffScreen(windowId, screenId);
                });

        snapEngine->setLiveModeIdResolver([this](const QString& screenId) {
            return m_screenModeRouter ? m_screenModeRouter->modeIdFor(screenId) : QString();
        });
        snapEngine->setLiveModeResolver([this](const QString& screenId) {
            return m_screenModeRouter ? m_screenModeRouter->modeFor(screenId)
                                      : PhosphorZones::AssignmentEntry::Snapping;
        });
        snapEngine->setDesktopNumbersPredicate([this]() {
            return !m_lateStartupRenumberUpTo
                && !(m_virtualDesktopManager && m_virtualDesktopManager->isDesktopListChanging());
        });
        snapEngine->setContextModeIdResolver([this](const QString& screenId, int desktop, const QString& activity) {
            return routedModeIdForContext(screenId, desktop, activity);
        });
        snapEngine->setContextModeResolver([this](const QString& screenId, int desktop, const QString& activity) {
            return routedModeForContext(screenId, desktop, activity);
        });
    }

    // ScreenModeRouter was created by createEngines() above; wire it to WTA.
    m_windowTracker->setScreenModeRouter(m_screenModeRouter.get());

    m_virtualScreenSwapper = std::make_unique<PhosphorScreens::VirtualScreenSwapper>(m_virtualScreenStore.get());

    // Re-resolve per-screen tiling rules when any non-fallback engine's tiled count changes.
    const auto onTiledCountChanged = [this](PhosphorEngine::PlacementEngineBase* engine, const QString& screenId) {
        if (!engine) {
            return;
        }
        const PhosphorEngine::IPlacementState* state = std::as_const(*engine).stateForScreen(screenId);
        const int count = state ? state->tiledWindowCount() : 0;
        const auto owned = qMakePair(static_cast<const void*>(engine), count);
        const auto it = m_lastTiledCountByScreen.constFind(screenId);
        if (it != m_lastTiledCountByScreen.constEnd() && it.value().first != owned.first
            && !engine->isActiveOnScreen(screenId)) {
            return;
        }
        if (it != m_lastTiledCountByScreen.constEnd() && it.value() == owned) {
            return;
        }
        m_lastTiledCountByScreen.insert(screenId, owned);
        if (m_layoutService && !m_shuttingDown) {
            m_layoutService->scheduleScreenStatesCheck();
        }
        updateEngineScreens();
        flushPendingSnapZoneRestores();
    };

    // Wire generic persistence dirtiness and tiled-count tracking for all non-fallback engines.
    for (PhosphorEngine::PlacementEngineBase* engine : nonFallbackEngines()) {
        const bool isScroll = engine == scrollEngine;
        connect(engine, &PhosphorEngine::PlacementEngineBase::placementChanged, m_windowTracker, [this, isScroll]() {
            if (m_windowTracker && m_windowTracker->service()) {
                if (isScroll) {
                    m_windowTracker->service()->markDirty(
                        PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements
                        | PhosphorPlacement::WindowTrackingService::DirtyScrollStrips);
                } else {
                    m_windowTracker->service()->markDirty(
                        PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
                }
            }
        });
        connect(engine, &PhosphorEngine::PlacementEngineBase::placementChanged, this,
                [enginePtr = QPointer(engine), onTiledCountChanged](const QString& screenId) {
                    onTiledCountChanged(enginePtr.data(), screenId);
                });
        connect(
            engine, &PhosphorEngine::PlacementEngineBase::windowsReleased, this,
            [this, enginePtr = QPointer(engine)](const QStringList& windowIds, const QSet<QString>& releasedScreenIds) {
                if (enginePtr) {
                    handleEngineWindowsReleased(enginePtr.data(), windowIds, releasedScreenIds);
                }
            });
    }

    if (scrollEngine) {
        m_windowTracker->setScrollStripStateProvider([engine = QPointer(scrollEngine)]() {
            return engine ? engine->serializeStripState() : QJsonObject();
        });
        if (m_settings->scrollingRestoreStripsOnLogin()) {
            scrollEngine->restoreStripState(m_windowTracker->loadedScrollStripState());
        }
        scrollEngine->setPersistenceDelegate(
            [wta = QPointer(m_windowTracker)]() {
                if (wta)
                    wta->saveState();
            },
            [this, wta = QPointer(m_windowTracker), engine = QPointer(scrollEngine)]() {
                if (wta)
                    wta->loadState();
                if (wta && engine && m_settings->scrollingRestoreStripsOnLogin())
                    engine->restoreStripState(wta->loadedScrollStripState());
            });

        connect(scrollEngine, &PhosphorEngine::PlacementEngineBase::placementChanged, this,
                [this, scrollEngine](const QString& screenId) {
                    if (scrollEngine->dragAutoScrollActive()
                        && PhosphorScreens::ScreenIdentity::screensMatch(scrollEngine->dragInsertPreviewScreenId(),
                                                                         screenId)) {
                        return;
                    }
                    m_overlayService->refreshStripSelector(screenId);
                });
    }

    if (autotileEngine) {
        autotileEngine->setContextModeResolver([this](const QString& screenId, int desktop, const QString& activity) {
            return runningModeIdForContext(screenId, desktop, activity) == PhosphorLayout::ModeId::Autotile;
        });
    }

    // Create the engine services. Services for omitted built-in modes stay null.
    if (snapEngine) {
        m_snapService = new SnapService(snapEngine, m_windowTracker, m_settings.get(), this);
        m_snapService->setContextResolver(m_contextResolver.get());
    }
    m_tilingService = new TilingService(m_screenManager.get(), this);
    if (m_snapService) {
        m_snapService->setAnnounceSequencer(
            [tiling = QPointer<TilingService>(m_tilingService)](std::function<void()> work) {
                if (tiling) {
                    tiling->runBehindScreensAnnounce(std::move(work));
                } else {
                    work();
                }
            });
    }
    m_tilingService->setWindowTrackingAdaptor(m_windowTracker);

    QList<PhosphorEngine::IPlacementEngine*> lifecycleEngines;
    const auto managed = nonFallbackEngines();
    lifecycleEngines.reserve(managed.size());
    for (PhosphorEngine::PlacementEngineBase* engine : managed) {
        lifecycleEngines.append(engine);
    }
    m_tilingService->setLifecycleEngines(lifecycleEngines);

    QList<PhosphorEngine::IPlacementEngine*> membershipEngines;
    if (snapEngine) {
        membershipEngines.append(snapEngine);
    }
    m_tilingService->setMembershipEngines(membershipEngines);
    m_tilingService->setWindowRegistry(m_windowRegistry.get());

    if (autotileEngine) {
        m_autotileService = new AutotileService(autotileEngine, m_algorithmRegistry.get(), this);
    }
    if (scrollEngine) {
        m_scrollingService = new ScrollingService(scrollEngine, this);
        m_scrollingService->setViewScrollStepProvider([this]() {
            return m_shortcutManager->scrollViewScrollStepPercent();
        });
        m_scrollingService->setContextGateProvider([this](const QString& screenId) {
            return isFocusedContextGatedForMode(screenId, PhosphorZones::AssignmentEntry::Scrolling);
        });
        m_scrollingService->setAutotileScreenResolver(
            [engine = QPointer<PhosphorTileEngine::AutotileEngine>(autotileEngine)](const QString& screenId) {
                return engine && engine->isActiveOnScreen(screenId);
            });
    }

    connect(m_tilingService, &TilingService::windowsTileRequested, m_windowTracker, &WindowTracker::noteTileRequests);
    connect(m_tilingService, &TilingService::hiddenWindowsTileRequested, m_windowTracker,
            &WindowTracker::noteTileRequests);

    // Generic relays for all non-fallback placement engines (built-in and plugin modes).
    for (PhosphorEngine::PlacementEngineBase* engine : managed) {
        connect(engine, &PhosphorEngine::PlacementEngineBase::activateWindowRequested, m_tilingService,
                &TilingService::focusWindowRequested);
        connect(engine, &PhosphorEngine::PlacementEngineBase::windowFloatingChanged, m_tilingService,
                &TilingService::relayWindowFloatingChanged);
        connect(engine, &PhosphorEngine::PlacementEngineBase::windowsReleased, m_tilingService,
                [adaptor = m_tilingService](const QStringList& windowIds, const QSet<QString>&) {
                    adaptor->relayWindowsReleased(windowIds);
                });
        if (engine != scrollEngine) {
            connect(engine, &PhosphorEngine::PlacementEngineBase::placementChanged, m_tilingService,
                    &TilingService::tilingChanged);
        }
        if (engine != autotileEngine && engine != scrollEngine) {
            connect(engine, &PhosphorEngine::PlacementEngineBase::windowFloatingChanged, this,
                    [this](const QString& windowId, bool floating, const QString& screenId) {
                        if (!m_windowTracker) {
                            return;
                        }
                        m_windowTracker->syncWindowFloating(windowId, floating);
                        if (floating) {
                            m_windowTracker->service()->clearPreFloatZoneExceptHiddenContexts(windowId, screenId);
                            m_windowTracker->applyGeometryForFloat(windowId, screenId);
                        }
                    });
            connect(engine, &PhosphorEngine::PlacementEngineBase::windowFloatingStateSynced, this,
                    [this](const QString& windowId, bool floating) {
                        if (m_windowTracker) {
                            m_windowTracker->syncWindowFloating(windowId, floating);
                        }
                    });
        }
    }

    if (autotileEngine) {
        connect(autotileEngine, &PhosphorTileEngine::AutotileEngine::windowsTiled, m_tilingService,
                &TilingService::relayTileRequestsJson);
        connect(autotileEngine, &PhosphorTileEngine::AutotileEngine::hiddenWindowsTiled, m_tilingService,
                &TilingService::relayHiddenTileRequestsJson);
        connect(autotileEngine, &PhosphorTileEngine::AutotileEngine::autotileScreensChanged, m_tilingService,
                [adaptor = m_tilingService](const QStringList&, bool isDesktopSwitch) {
                    adaptor->notifyEngineScreensChanged(isDesktopSwitch);
                });
    }

    if (scrollEngine) {
        connect(scrollEngine, &PhosphorEngine::ScrollEngineBase::windowsTiled, m_tilingService,
                &TilingService::relayTileRequestsJson);
        connect(scrollEngine, &PhosphorEngine::ScrollEngineBase::hiddenWindowsTiled, m_tilingService,
                &TilingService::relayHiddenTileRequestsJson);
        connect(scrollEngine, &PhosphorEngine::PlacementEngineBase::placementChanged, m_tilingService,
                [this, scrollEngine](const QString& screenId) {
                    if (scrollEngine->dragAutoScrollActive()
                        && PhosphorScreens::ScreenIdentity::screensMatch(scrollEngine->dragInsertPreviewScreenId(),
                                                                         screenId)) {
                        return;
                    }
                    Q_EMIT m_tilingService->tilingChanged(screenId);
                });
        connect(scrollEngine, &PhosphorEngine::PlacementEngineBase::placementChanged, this,
                [this, scrollEngine](const QString& screenId) {
                    if (scrollEngine->dragAutoScrollActive()
                        && PhosphorScreens::ScreenIdentity::screensMatch(scrollEngine->dragInsertPreviewScreenId(),
                                                                         screenId)) {
                        return;
                    }
                    publishScrollFocusScrollBlocks();
                });
        connect(scrollEngine, &PhosphorEngine::PlacementEngineBase::windowFloatingChanged, this,
                [this](const QString& windowId, bool floating, const QString& screenId) {
                    if (!m_windowTracker) {
                        return;
                    }
                    m_windowTracker->syncWindowFloating(windowId, floating);
                    if (floating) {
                        m_windowTracker->service()->clearPreFloatZoneExceptHiddenContexts(windowId, screenId);
                        m_windowTracker->applyGeometryForFloat(windowId, screenId);
                    }
                    if (navigationOsdAllowed(screenId)) {
                        const QString reason = floating ? QStringLiteral("floated") : QStringLiteral("tiled");
                        m_overlayService->showNavigationOsd(true, QStringLiteral("float"), reason, QString(), QString(),
                                                            screenId);
                    }
                });
        connect(scrollEngine, &PhosphorEngine::PlacementEngineBase::windowFloatingStateSynced, this,
                &EngineRuntime::syncScrollFloatStatePassive);
        connect(scrollEngine, &PhosphorEngine::ScrollEngineBase::scrollingScreensChanged, m_tilingService,
                [adaptor = m_tilingService](const QStringList&, bool isDesktopSwitch) {
                    adaptor->notifyEngineScreensChanged(isDesktopSwitch);
                });
        connect(scrollEngine, &PhosphorEngine::ScrollEngineBase::tabStripsChanged, m_tilingService,
                [adaptor = m_tilingService](const QString& screenId, const QString& stripsJson) {
                    adaptor->relayScrollTabStrips(screenId, stripsJson);
                });
    }

    // A rules save changes what the per-window TabColor* actions resolve to.
    //
    // NO disconnect-first here. The rulesChanged family is swept ONCE, at the
    // top of the block that establishes it (see the sever above the refilter
    // subscription), because a blanket disconnect names the (sender, signal,
    // receiver) triple and cannot single out one subscription. Sweeping again
    // HERE would run after the refilter, overlay-refresh and
    // assignment-reconcile subscriptions were established and would silently
    // sever all three. The stop() → init() duplicate this connect needs
    // protecting from is already handled by that one sweep, since it precedes
    // every rulesChanged connect including this. Unguarded for the same reason
    // as the three rulesChanged connects above: m_ruleStore is ctor-owned and
    // non-null for the daemon's lifetime.
    //
    // The slice is primed here so the first edit after init compares against
    // the store as it actually is rather than against an empty list.
    m_tabColorRuleSlice = tabColorRuleSliceOf(m_ruleStore->ruleSet());
    connect(m_ruleStore.get(), &PhosphorRules::RuleStore::rulesChanged, this, [this]() {
        // Equality-guard on the TabColor* slice, the same shape as the
        // exclude refilter above: every rulesChanged emission runs this
        // lambda, but only an edit that moves a tab-color rule can move a
        // tab-color verdict. Rule::operator== compares actions and match, so
        // an edit to the payload of a kept rule still trips it.
        QList<PhosphorRules::Rule> newSlice = tabColorRuleSliceOf(m_ruleStore->ruleSet());
        if (newSlice == m_tabColorRuleSlice) {
            return;
        }
        m_tabColorRuleSlice = std::move(newSlice);
        // Coalesced onto a 0 ms single shot. A KCM batch save commits its
        // rules one at a time and emits rulesChanged for each, and the
        // broadcast makes the effect re-query scrollTabColors for every tab
        // it paints — so an unbatched save costs one full re-query round per
        // committed rule. The latch collapses the whole synchronous batch
        // into the single broadcast that follows it.
        if (m_scrollTabColorsBroadcastPending) {
            return;
        }
        m_scrollTabColorsBroadcastPending = true;
        QTimer::singleShot(0, this, [this]() {
            m_scrollTabColorsBroadcastPending = false;
            // Same shutdown gate as the sibling latches in this file: an edit
            // that lands in the same turn as stop() must not emit from a
            // stopped daemon.
            if (m_shuttingDown || !m_tilingService) {
                return;
            }
            // The effect caches its own scrollTabColors answers, and a rules
            // save moves every window's verdict at once, so it gets the
            // all-windows broadcast rather than a per-window payload the
            // daemon would have to walk each strip to build.
            m_tilingService->relayScrollTabColorsChanged();
        });
    });

    // Per-window tab-color re-drive. A tab-color rule on any field of the
    // window's registry record (title, state flags, desktop) changes verdict
    // with no rules edit, and the adaptor's memo is keyed on the whole record,
    // so this relay moves it on any change (F699). Two edges are wired.
    // metadataChanged carries the work, firing on every later record change
    // (the registry emits it only on a real change). windowAppeared is the
    // window's FIRST record, and it is the belt for an id whose strip is
    // already cached when the record lands (a reopen into a column the effect
    // is still painting); in the ordinary open it finds no strip naming the
    // id yet and the relay drops it, which is correct because the effect
    // queries the colors itself when the strip for that column arrives.
    // The relay drops any window no cached strip names, so this stays cheap
    // for the many windows that are not tabs.
    //
    // canonicalizeForLookup, NOT canonicalizeWindowId: the latter FREEZES the
    // canonical id for the window, and this read path must not have that side
    // effect on a window the engines may not have adopted yet.
    //
    // m_tilingService is the receiver context, so the connection dies with it.
    // No disconnect-first is needed: initCoreAdaptors deletes and nulls
    // m_tilingService on every init() (init_adaptors.cpp) and this function
    // constructs the new one above, so a stop() → init() cycle cannot leave a
    // duplicate behind.
    if (m_windowRegistry && m_tilingService) {
        const auto relayTabColors = [this](const QString& instanceId) {
            if (!m_windowRegistry || !m_tilingService) {
                return;
            }
            m_tilingService->relayScrollTabColorsForWindow(m_windowRegistry->canonicalizeForLookup(instanceId));
        };
        connect(m_windowRegistry.get(), &PhosphorEngine::WindowRegistry::windowAppeared, m_tilingService,
                relayTabColors);
        connect(m_windowRegistry.get(), &PhosphorEngine::WindowRegistry::metadataChanged, m_tilingService,
                [relayTabColors](const QString& instanceId, const PhosphorEngine::WindowMetadata&,
                                 const PhosphorEngine::WindowMetadata&) {
                    relayTabColors(instanceId);
                });
    }

    // Control service (the convenience API for third-party integrations): a
    // member so stop() can detach() it before the unique_ptr members it
    // borrows are destroyed.
    m_controlService = new ControlService(m_windowTracker, m_snapService, m_layoutManager.get(), autotileEngine, this);
    // Control.toggleAutotileForScreen runs the mode-toggle shortcut's switch.
    m_controlService->setModeToggleHandler([this](const QString& screenId) {
        return toggleScreenMode(screenId, true);
    });
    // Control.triggerGestureAction dispatches discrete touchpad gestures across all modes.
    m_controlService->setGestureActionHandler([this](const QString& screenId, int mode, int action, int direction) {
        dispatchGestureAction(screenId, mode, action, direction);
    });
    // Control.getShortcutsJson's catalog, read through the member (it outlives adaptor rebuilds).
    m_controlService->setShortcutCatalogProvider([this]() -> QVariantList {
        return m_shortcutManager ? m_shortcutManager->shortcutCatalog() : QVariantList();
    });
    connect(m_shortcutManager.get(), &ShortcutManager::cheatsheetModelChanged, m_controlService,
            &ControlService::notifyShortcutsChanged);

    // Handle KCM assignment change resnap/OSD. This runs AFTER the KCM's batch
    // save completes (every setAssignmentEntry finished), so all
    // assignments and settings are fully committed. Separated from settingsChanged
    // handler to avoid feedback loops with autotile/snapping transitions. The
    // handler body lives in init_assignment_apply.cpp.
    //
    // No disconnect-first here: initCoreAdaptors deletes and re-news
    // m_layoutService in the same preamble that clears the engine adaptors
    // (init_adaptors.cpp), and it always runs immediately before this
    // function, so a stop() -> init() cycle hands us a freshly constructed
    // adaptor that carries no connections to sweep.
    connect(m_layoutService, &LayoutService::assignmentChangesApplied, this,
            &EngineRuntime::handleAssignmentChangesApplied);
}

} // namespace PhosphorEngineRuntime
