// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// EngineRuntime::initializeAutotile() — the autotile engine's signal wiring and its
// eight shortcut handlers — plus EngineRuntime::handleTilingModeToggle(), the
// three-mode cycle the toggle shortcut drives. Split out of daemon/signals.cpp;
// the rest of the daemon's signal wiring stays there.

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuntimeI18n.h>
#include "runtime/engine/helpers.h"
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/ShortcutManager.h>
#include <PhosphorEngineRuntime/UnifiedLayoutController.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QScopedValueRollback>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUuid>
#include <QVector>

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

using PlacementEngineBase = PhosphorEngine::PlacementEngineBase;

namespace PhosphorEngineRuntime {

void EngineRuntime::initializeAutotile()
{
    // The shortcut handlers below hang off m_shortcutManager, which is
    // ctor-owned and never reset, so a stop() -> init() -> start() cycle would
    // stack a second copy of each and fire every autotile shortcut twice. Drop
    // exactly the handles we installed last time, for the reason
    // connectLayoutSignals() does: a (sender, signal, receiver) disconnect
    // would also delete other call sites' handlers, and Qt::UniqueConnection
    // does not apply to lambda/functor connections. The engine handlers need
    // no such treatment — stop() destroys m_autotileEngine along with its
    // connections, so that block only runs against a freshly built engine.
    for (const QMetaObject::Connection& c : std::as_const(m_autotileShortcutConnections)) {
        disconnect(c);
    }
    m_autotileShortcutConnections.clear();

    // Connect autotile engine signals when the autotile plugin is loaded.
    if (auto* const tileEngine = autotileEngine()) {
        connect(tileEngine, &PlacementEngineBase::algorithmChanged, this, [this](const QString& algorithmId) {
            if (m_running && isAnyScreenAutotile() && m_overlayService) {
                QString screenId;
                if (const auto* tile = autotileEngine()) {
                    screenId = tile->activeScreen();
                }
                if (screenId.isEmpty() && m_unifiedLayoutController) {
                    screenId = m_unifiedLayoutController->currentScreenName();
                }
                if (screenId.isEmpty() && m_windowTracker) {
                    screenId = resolveShortcutScreenId(m_screenManager.get(), m_windowTracker);
                }
                if (isOsdTriggerEnabled(OsdTrigger::LayoutSwitch, screenId)) {
                    auto* algo = m_algorithmRegistry ? m_algorithmRegistry->algorithm(algorithmId) : nullptr;
                    const QString displayName = algo ? algo->name() : algorithmId;
                    showAlgorithmOsdDeferred(algorithmId, displayName, screenId);
                }
            }
        });

        connect(tileEngine, &PhosphorEngine::PlacementEngineBase::windowFloatingChanged, this,
                &EngineRuntime::syncAutotileFloatState);
        connect(tileEngine, &PhosphorEngine::PlacementEngineBase::windowFloatingStateSynced, this,
                &EngineRuntime::syncAutotileFloatStatePassive);
        connect(tileEngine, &PhosphorEngine::PlacementEngineBase::windowsBatchFloated, this,
                &EngineRuntime::syncAutotileBatchFloatState);
    }

    // Mode toggle and autotile shortcuts. Mode toggle runs even when autotile is absent.
    m_autotileShortcutConnections << connect(m_shortcutManager.get(), &ShortcutManager::toggleAutotileRequested, this,
                                             &EngineRuntime::handleTilingModeToggle);
    if (autotileEngine()) {
        m_autotileShortcutConnections << connect(m_shortcutManager.get(), &ShortcutManager::focusMasterRequested, this,
                                                 [this]() {
                                                     handleFocusMaster();
                                                 });
        m_autotileShortcutConnections << connect(m_shortcutManager.get(), &ShortcutManager::swapWithMasterRequested,
                                                 this, [this]() {
                                                     handleSwapWithMaster();
                                                 });
        m_autotileShortcutConnections << connect(m_shortcutManager.get(),
                                                 &ShortcutManager::increaseMasterRatioRequested, this, [this]() {
                                                     handleIncreaseMasterRatio();
                                                 });
        m_autotileShortcutConnections << connect(m_shortcutManager.get(),
                                                 &ShortcutManager::decreaseMasterRatioRequested, this, [this]() {
                                                     handleDecreaseMasterRatio();
                                                 });
        m_autotileShortcutConnections << connect(m_shortcutManager.get(),
                                                 &ShortcutManager::increaseMasterCountRequested, this, [this]() {
                                                     handleIncreaseMasterCount();
                                                 });
        m_autotileShortcutConnections << connect(m_shortcutManager.get(),
                                                 &ShortcutManager::decreaseMasterCountRequested, this, [this]() {
                                                     handleDecreaseMasterCount();
                                                 });
    }
    // Retile is MODE-NEUTRAL (handleRetile routes by the focused screen's
    // mode: scrolling resets the strip, autotile re-applies the algorithm),
    // so its wire sits outside the engine guard: the scrolling arm must not
    // depend on the autotile engine existing. Tracked with the autotile
    // handles all the same, so the re-init disconnect above covers it.
    m_autotileShortcutConnections << connect(m_shortcutManager.get(), &ShortcutManager::retileRequested, this,
                                             [this]() {
                                                 handleRetile();
                                             });
}

void EngineRuntime::handleTilingModeToggle()
{
    // Mode toggle is screen-targeted, not window-targeted: route off the
    // cursor's screen, not the focused window's. Otherwise pressing the
    // toggle while looking at vs:0 with a focused window on vs:1 silently
    // flips vs:1 — exactly the "tried to swap modes for VS0 but VS1 was
    // changing" symptom seen in production logs.
    const QString screenId = resolveCursorScreenId(m_screenManager.get(), m_windowTracker);
    if (screenId.isEmpty()) {
        qCWarning(lcDaemon) << "Mode toggle: empty screenId from resolveCursorScreenId";
        return;
    }
    // It told the reason of a refusal.
    std::ignore = toggleScreenMode(screenId, false);
}

std::expected<void, LayoutService::ModeChoiceFault>
EngineRuntime::chooseModeByKey(const QString& screenId, int desktop, const QString& activity,
                               PhosphorZones::AssignmentEntry::Mode mode)
{
    if (!m_layoutService) {
        return std::unexpected(LayoutService::ModeChoiceFault::NotSaved);
    }
    return m_layoutService->chooseMode(screenId, desktop, activity, static_cast<int>(mode))
        .or_else([&](LayoutService::ModeChoiceFault fault) -> std::expected<void, LayoutService::ModeChoiceFault> {
            return refuseModeByKey(screenId, mode, fault);
        });
}

std::unexpected<LayoutService::ModeChoiceFault>
EngineRuntime::refuseModeByKey(const QString& screenId, PhosphorZones::AssignmentEntry::Mode mode,
                               LayoutService::ModeChoiceFault fault)
{
    using Fault = LayoutService::ModeChoiceFault;
    using Mode = PhosphorZones::AssignmentEntry::Mode;
    QString text;
    switch (fault) {
    case Fault::ScreenOff:
        text = mode == Mode::Snapping ? RuntimeI18n::tr("Snapping is off for this screen")
            : mode == Mode::Autotile  ? RuntimeI18n::tr("Tiling is off for this screen")
                                      : RuntimeI18n::tr("Scrolling is off for this screen");
        break;
    case Fault::ActivityOff:
        text = mode == Mode::Snapping ? RuntimeI18n::tr("Snapping is off for this activity")
            : mode == Mode::Autotile  ? RuntimeI18n::tr("Tiling is off for this activity")
                                      : RuntimeI18n::tr("Scrolling is off for this activity");
        break;
    case Fault::ModeRule:
        text = RuntimeI18n::tr("A rule sets the mode");
        break;
    case Fault::ModeOff:
        text = modeOffText(mode);
        break;
    case Fault::NoLayout:
        text = RuntimeI18n::tr("No layout for this mode");
        break;
    case Fault::NotSaved:
    case Fault::WrongValue:
        text = RuntimeI18n::tr("Could not save the mode");
        break;
    }
    qCInfo(lcDaemon) << "Mode toggle: refused" << LayoutService::modeChoiceFaultName(fault) << "screen=" << screenId
                     << "mode=" << static_cast<int>(mode) << "text=" << text;
    if (!text.isEmpty() && m_overlayService && !shouldSuppressOsd(screenId)) {
        m_overlayService->showMessageOsd(text, QStringLiteral("info"), screenId);
    }
    return std::unexpected(fault);
}

std::expected<void, LayoutService::ModeChoiceFault> EngineRuntime::toggleScreenMode(const QString& screenId,
                                                                                    bool snappingAutotilePair)
{
    using Fault = LayoutService::ModeChoiceFault;
    if (!m_settings || !m_unifiedLayoutController || !m_layoutManager || !m_layoutService) {
        return std::unexpected(Fault::NotSaved);
    }
    // The user can have repaired the file, and the store refuses each save until it is read again.
    m_layoutManager->rereadRulesAfterFailure();
    // The mode toggle is a layout switch: with "This session only" its
    // writes stay in the session layer. Every write below, through
    // applyLayoutById or setAssignmentEntryDirect, runs inside this scope.
    // The mode stays when it cannot be saved.
    using SwitchScope = PhosphorZones::LayoutRegistry::LayoutSwitchScope;
    const SwitchScope layoutSwitch(m_layoutManager.get(), SwitchScope::RefusedSave::Undo);
    // Feature gate happens below, after the current mode is known,
    // so we can check the flag for the TARGET mode (not just autotile).
    int desktop = currentDesktopForScreen(screenId);
    QString activity = currentActivity();
    qCInfo(lcDaemon) << "Mode toggle: screenId=" << screenId << "desktop=" << desktop << "activity=" << activity;

    // Context gate: if placement is disabled for this screen/desktop/activity
    // in the CURRENT mode, show a visual OSD explaining why instead of silently
    // ignoring the toggle. Mode is resolved via the router so we describe the
    // mode the user is actually trying to interact with.
    // Note: intentionally shown regardless of showOsdOnLayoutSwitch — this is
    // direct feedback to an explicit user action, not a passive layout-switch OSD.
    // Fail closed on a missing resolver or engine, matching the
    // sibling gates (isFocusedContextGated and friends): a toggle
    // during the teardown window must not act ungated (the
    // wasAutotile branch below derefs the engine).
    if (!m_contextResolver) {
        return std::unexpected(Fault::NotSaved);
    }
    const QString currentModeId = currentModeIdFor(screenId);
    const auto currentBuiltIn = PhosphorZones::AssignmentEntry::modeForWireString(currentModeId);
    const DisabledReason why = toDaemonDisabledReason(
        m_contextResolver->disabledReason(m_contextResolver->handleForModeId(screenId, currentModeId)));
    // A desktop that is off hides an activity that is off, and the key does not turn the activity on.
    const bool isActivityOff = currentBuiltIn && m_settings->isActivityDisabled(*currentBuiltIn, screenId, activity);
    if (why == DisabledReason::MonitorDisabled || isActivityOff) {
        const bool isScreenOff = why == DisabledReason::MonitorDisabled;
        showContextDisabledOsd(screenId, desktop, activity,
                               isScreenOff ? DisabledReason::MonitorDisabled : DisabledReason::ActivityDisabled);
        return std::unexpected(isScreenOff ? Fault::ScreenOff : Fault::ActivityOff);
    }

    // Cycle over all registered placement modes in registry order.
    using Mode = PhosphorZones::AssignmentEntry::Mode;
    QStringList cycleOrder;
    if (snappingAutotilePair) {
        cycleOrder = {QString(PhosphorLayout::ModeId::Snapping), QString(PhosphorLayout::ModeId::Autotile)};
    } else if (m_modeRegistry && !m_modeRegistry->isEmpty()) {
        cycleOrder = m_modeRegistry->modeIds();
    } else {
        cycleOrder = {QString(PhosphorLayout::ModeId::Snapping), QString(PhosphorLayout::ModeId::Autotile),
                      QString(PhosphorLayout::ModeId::Scrolling)};
    }
    if (cycleOrder.isEmpty()) {
        return std::unexpected(Fault::ModeOff);
    }
    const auto nextInCycle = [&cycleOrder](const QString& id) -> QString {
        const qsizetype idx = cycleOrder.indexOf(id);
        if (idx < 0) {
            return cycleOrder.first();
        }
        return cycleOrder.at((idx + 1) % cycleOrder.size());
    };

    QString targetId = snappingAutotilePair
        ? (currentModeId == PhosphorLayout::ModeId::Autotile ? QString(PhosphorLayout::ModeId::Snapping)
                                                             : QString(PhosphorLayout::ModeId::Autotile))
        : nextInCycle(currentModeId);
    // A mode that is off for this screen or activity counts as off too. Saved now, it would start later, when the user
    // turns it on again.
    std::optional<std::pair<Mode, Fault>> offHere;
    const auto canUse = [&](const QString& candidateId) {
        if (!modeEnabledById(candidateId)) {
            return false;
        }
        if (const auto builtIn = PhosphorZones::AssignmentEntry::modeForWireString(candidateId)) {
            const std::optional<Fault> fault = m_layoutService->widerOffEntry(*builtIn, screenId, activity);
            if (fault && !offHere) {
                offHere.emplace(*builtIn, *fault);
            }
            return !fault;
        }
        return true;
    };
    while (!snappingAutotilePair && targetId != currentModeId && !canUse(targetId)) {
        targetId = nextInCycle(targetId);
    }
    const bool isDesktopOff = why == DisabledReason::DesktopDisabled;
    if ((targetId == currentModeId && !isDesktopOff) || !canUse(targetId)) {
        if (offHere) {
            return refuseModeByKey(screenId, offHere->first, offHere->second);
        }
        // No other mode is on. The reason is about the one that comes next.
        const QString nextId = snappingAutotilePair ? targetId : nextInCycle(currentModeId);
        const Mode nextMode = PhosphorZones::AssignmentEntry::modeForWireString(nextId).value_or(Mode::Snapping);
        return refuseModeByKey(screenId, nextMode, Fault::ModeOff);
    }
    const std::optional<Mode> targetBuiltIn = PhosphorZones::AssignmentEntry::modeForWireString(targetId);
    // The key turns a desktop on, as a choice of the mode in a shell does. The end of "off" is saved, so the mode is
    // saved too, also with "This session only".
    if (targetBuiltIn && (isDesktopOff || m_settings->isDesktopDisabled(*targetBuiltIn, screenId, desktop))) {
        return chooseModeByKey(screenId, desktop, activity, *targetBuiltIn);
    }

    // A rule of the user goes before a saved assignment, but not before one for the session.
    if (targetBuiltIn) {
        PhosphorZones::LayoutRegistry::AssignmentUpdate update;
        update.screenId = screenId;
        update.virtualDesktop = desktop;
        update.activity = activity;
        update.entry.setModeId(targetId);
        if (!m_layoutManager->sessionLayoutSwitchActive()
            && m_layoutManager->modeAfterSaving(update, screenId, activity) != *targetBuiltIn) {
            return refuseModeByKey(screenId, *targetBuiltIn, Fault::ModeRule);
        }
    }

    // Set the screen context so applyEntry knows which screen to assign
    m_unifiedLayoutController->setCurrentScreenName(screenId);
    // Push the capability too. The member is sticky and screen-agnostic, so
    // without this the toggle judged its own applyLayoutById calls by whatever
    // the last picker / cycle / quick-slot press left behind: a Templates
    // value from a scrolling screen makes applyEntry refuse the autotile
    // branch outright, and refuse the manual branch as well while the cascade
    // still reads Scrolling — the toggle then silently no-ops, repeatably.
    //
    // Placement, NOT layoutSupportForScreen(screenId): every applyLayoutById
    // target in this handler is placement-family (a manual UUID or an autotile
    // id — the scrolling target is a direct entry write that bypasses
    // applyEntry). Pushing the live capability would answer Templates on a
    // scrolling screen and reproduce the refusal on the Scrolling→Snapping arm,
    // where the entry has not been rewritten yet.
    m_unifiedLayoutController->setCurrentLayoutSupport(PhosphorEngine::IPlacementEngine::LayoutSupport::Placement);

    // Temporarily include both layout types so applyLayoutById can find the
    // target across the mode boundary.  The subsequent layoutApplied /
    // autotileApplied signal will call updateLayoutFilter() and restore the
    // correct exclusive filter for the new mode.  Templates stay OUT: the
    // scrolling arm below is a direct entry write (the mode IS the
    // assignment), so no template card is ever looked up through this filter.
    m_unifiedLayoutController->setLayoutFilter(true, true, /*includeScrollingTemplates=*/false);

    QString currentAssignment = m_layoutManager->assignmentIdForScreen(screenId, desktop, activity);

    bool applied = false;
    bool lacksAlgorithm = false;
    const bool wasAutotile = (currentModeId == PhosphorLayout::ModeId::Autotile);
    const bool wasScrolling = (currentModeId == PhosphorLayout::ModeId::Scrolling);
    const bool toSnapping = (targetId == PhosphorLayout::ModeId::Snapping);
    const QScopedValueRollback<std::optional<QStringList>> zonesBeforeTileOrder(
        m_zonesBeforeTileOrder, wasAutotile && toSnapping ? std::optional(QStringList()) : std::nullopt);
    qCInfo(lcDaemon) << "Mode toggle: currentAssignment=" << currentAssignment << "currentModeId=" << currentModeId
                     << "targetId=" << targetId;

    // Capture autotile window order BEFORE layout switch destroys PhosphorTiles::TilingState.
    // Merge (not replace) into m_lastEngineOrders so other desktops' saved
    // orders are preserved — a replace would discard them.
    if (wasAutotile) {
        auto currentOrders = captureAutotileOrders();
        // Pre-clear ONLY the toggled screen's context: this is a
        // per-screen toggle, and dropping every active screen's
        // saved order wiped remembered orders for screens the
        // capture below may not cover (their live state can be
        // empty right now while their saved order is still the
        // re-entry seed). Gate on live engine state: an autotile:none
        // screen classifies as Autotile (its steady state) while sitting
        // OUTSIDE the engine set, so captureAutotileOrders returns nothing
        // for it — an unconditional remove here would erase the order saved
        // when the screen last left a real algorithm, and a later return to
        // one would reseed from the zone-ordered fallback instead.
        if (auto* const tileEngine = autotileEngine(); tileEngine && tileEngine->stateForScreen(screenId)) {
            m_lastEngineOrders.remove(TilingStateKey{screenId, desktop, activity});
        }
        for (auto it = currentOrders.constBegin(); it != currentOrders.constEnd(); ++it) {
            m_lastEngineOrders[it.key()] = it.value();
        }
    }

    if (toSnapping) {
        // → Snapping: restore this context's snappingLayout
        // from the PhosphorZones::AssignmentEntry (preserved even when mode is Autotile).
        // Try current context first; fall back to broader scopes when the
        // context-specific entry has no snappingLayout (e.g., fresh KCM
        // autotile entry that never had a manual layout assigned).
        QString layoutId = m_layoutManager->snappingLayoutForScreen(screenId, desktop, activity);
        if (layoutId.isEmpty() && !activity.isEmpty()) {
            layoutId = m_layoutManager->snappingLayoutForScreen(screenId, desktop, QString());
        }
        if (layoutId == PhosphorZones::NoSnappingLayout) {
            // The preserved snapping choice was the explicit opt-out:
            // restore it verbatim rather than routing through
            // applyLayoutById, whose None card resolves against the
            // context's CURRENT (still pre-toggle) mode and would write the
            // wrong slot. Direct entry write, like the bare-autotile and
            // scrolling arms below, seeded so the sibling slots survive.
            // Silent on purpose — the None-pick posture — but the surfaces
            // the apply signals normally refresh still need their nudges.
            PhosphorZones::AssignmentEntry entry = m_layoutManager->assignmentWriteSeed(screenId, desktop, activity);
            entry.setModeId(QString(PhosphorLayout::ModeId::Snapping));
            entry.snappingLayout = QString(PhosphorZones::NoSnappingLayout);
            // Re-resolve the sibling slot with the same empty-activity
            // widening the scrolling arm uses. Resolution is per slot
            // (LayoutRegistry::resolveAssignmentEntry): a slot the new
            // activity-scoped entry carries replaces the broader entry's
            // value, and a slot it leaves empty inherits it. The widening is
            // still not a plain re-read of that inheritance: the slot readers
            // go through assignmentEntryForScreen, which hands a resolved
            // entry with no layout of its own on to the connector and default
            // tiers as a whole, so the activity-scoped read can come back
            // empty where the empty-activity one finds the broader entry's
            // algorithm memory. Copying what that finds keeps the memory.
            entry.tilingAlgorithm = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, activity);
            if (entry.tilingAlgorithm.isEmpty() && !activity.isEmpty()) {
                entry.tilingAlgorithm = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, QString());
            }
            // The template slot takes the same widening as the algorithm one
            // above: all three siblings are memory for modes this context is
            // not currently in, and a new activity-scoped entry that drops any
            // of them shadows what the broader entry still remembers.
            entry.scrollingTemplateLayout =
                m_layoutManager->scrollingTemplateLayoutForScreen(screenId, desktop, activity);
            if (entry.scrollingTemplateLayout.isEmpty() && !activity.isEmpty()) {
                entry.scrollingTemplateLayout =
                    m_layoutManager->scrollingTemplateLayoutForScreen(screenId, desktop, QString());
            }
            applied = m_layoutManager->setAssignmentEntryDirect(screenId, desktop, activity, entry);
            if (applied) {
                refreshCheatsheetIfVisible();
                if (m_overlayService) {
                    m_overlayService->hideSnapAssist();
                }
            }
        } else if (!layoutId.isEmpty()) {
            applied = m_unifiedLayoutController->applyBuiltInLayoutById(layoutId);
        }
        // Fallback when snappingLayout is empty (fresh install) or stale
        // (layout was deleted). Use the active layout or first available layout.
        if (!applied && !layoutSwitch.wasSaveRefused()) {
            PhosphorZones::Layout* fallback = m_layoutManager->activeLayout();
            if (!fallback && !m_layoutManager->layouts().isEmpty()) {
                fallback = m_layoutManager->layouts().first();
            }
            if (fallback) {
                applied = m_unifiedLayoutController->applyBuiltInLayoutById(fallback->id().toString());
            }
        }
    } else if (targetId == PhosphorLayout::ModeId::Autotile) {
        // Pre-save snap-float state before autotile entry so rapid
        // toggles don't lose snap-mode floats. Scoped to the toggled
        // screen — windows floating on other screens are unaffected.
        presaveSnapFloats(screenId);

        // Resolve algorithm from the AssignmentEntry's tilingAlgorithm
        // (preserved even when mode is Snapping), then fall back to broader
        // scopes. This is the EXPLICITLY-assigned algorithm for the context.
        QString algoId = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, activity);
        if (algoId.isEmpty() && !activity.isEmpty()) {
            algoId = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, QString());
        }
        // No explicitly-assigned algorithm: fall back to the user's
        // configured default — UNLESS the default is suppressed for this
        // context. Under suppress, switching to autotile applies a bare
        // "autotile:" assignment (mode set, no algorithm) so the context
        // selects autotile mode but does NOT tile with the global default;
        // updateEngineScreens skips a suppressed bare context until the
        // user assigns a concrete algorithm.
        if (algoId.isEmpty()
            && !m_layoutManager->isDefaultAssignmentSuppressedForContext(screenId, desktop, activity)) {
            if (m_settings) {
                algoId = m_settings->defaultAutotileAlgorithm();
            }
            if (algoId.isEmpty()) {
                algoId = PhosphorTiles::AlgorithmRegistry::staticDefaultAlgorithmId();
            }
        }
        if (algoId == PhosphorZones::NoTilingAlgorithm) {
            // The algorithm resolves to the explicit opt-out. Two ways to get
            // here, and the arm treats them alike: the context PRESERVED the
            // word from an earlier opt-out, or it had no algorithm of its own
            // and the block above just read a globally cleared default. Write
            // it verbatim with a direct entry write either way — there is no
            // "autotile:none" card for applyLayoutById to find, and the
            // engine must never see the word (setAlgorithm coerces unknown
            // ids to the registry default). updateEngineScreens skips the
            // context off the emitted layoutAssigned, so nothing tiles.
            // Silent (the None-pick posture): unlike the suppressed bare arm
            // below, this state is a choice the user made, whether per
            // context or globally, not a prompt to assign something.
            PhosphorZones::AssignmentEntry entry = m_layoutManager->assignmentWriteSeed(screenId, desktop, activity);
            entry.setModeId(QString(PhosphorLayout::ModeId::Autotile));
            entry.tilingAlgorithm = QString(PhosphorZones::NoTilingAlgorithm);
            // Sibling-slot widening, mirroring the scrolling arm (and the
            // snapping-None twin above): without it a "none" resolved from
            // the broader empty-activity entry seeds an activity-scoped
            // entry whose snapping slot is empty, shadowing the remembered
            // snapping layout from single-resolve consumers.
            entry.snappingLayout = m_layoutManager->snappingLayoutForScreen(screenId, desktop, activity);
            if (entry.snappingLayout.isEmpty() && !activity.isEmpty()) {
                entry.snappingLayout = m_layoutManager->snappingLayoutForScreen(screenId, desktop, QString());
            }
            // The TEMPLATE slot needs the same widening, for the same reason:
            // a new activity-scoped entry whose template slot is empty
            // shadows a template the broader entry still remembers, and a
            // later toggle into Scrolling would then resolve the configured
            // default instead of the user's own pick.
            entry.scrollingTemplateLayout =
                m_layoutManager->scrollingTemplateLayoutForScreen(screenId, desktop, activity);
            if (entry.scrollingTemplateLayout.isEmpty() && !activity.isEmpty()) {
                entry.scrollingTemplateLayout =
                    m_layoutManager->scrollingTemplateLayoutForScreen(screenId, desktop, QString());
            }
            applied = m_layoutManager->setAssignmentEntryDirect(screenId, desktop, activity, entry);
            if (applied) {
                refreshCheatsheetIfVisible();
                if (m_overlayService) {
                    m_overlayService->hideSnapAssist();
                }
            }
        } else if (!algoId.isEmpty()) {
            // Pre-seed the autotile engine with the saved autotile order (if
            // available) or zone-ordered windows, so the first tile lands in a
            // deterministic order. Only the focused screen — the toggle is
            // per-screen, not global.
            //
            // Seeded HERE rather than before the resolve above: this is the
            // only arm that actually tiles. Seeding first left a pending order
            // recorded for a screen the other two arms never admit to the
            // engine, where it lingered until the reaper collected it and
            // greeted the screen's next genuine activation with an
            // "overwriting existing pending order" warning. presaveSnapFloats
            // must stay above the resolve, though — it has to run while the
            // screen still resolves Snapping for the snap slot to record.
            seedAutotileOrderForScreen(screenId);
            applied =
                m_unifiedLayoutController->applyBuiltInLayoutById(PhosphorLayout::LayoutId::makeAutotileId(algoId));
        } else {
            // Suppressed with no explicitly-assigned algorithm: switch the
            // context to autotile mode WITHOUT an algorithm so it selects the
            // mode but does not tile. applyLayoutById can't apply a bare
            // "autotile:" (it has no matching layout preview and returns
            // false), so write the entry directly. The emitted layoutAssigned
            // drives the daemon's updateEngineScreens (which skips this bare
            // suppressed context, so it does not tile) AND updateLayoutFilter,
            // so the mode filter refreshes off that signal — no explicit call
            // needed here.
            // Seed from the stored entry so the slots this arm does not name
            // (snapping layout, scrolling template) survive the flip:
            // carryOverNonAssignmentActions excludes SetScrollingTemplate, so a
            // fresh entry would drop the template outright. Same seeding shape
            // LayoutService::setAssignmentEntry uses. The entry stays "bare"
            // regardless — this arm is only reached when the resolved algorithm
            // is empty, so the seeded tilingAlgorithm is empty too.
            PhosphorZones::AssignmentEntry entry = m_layoutManager->assignmentWriteSeed(screenId, desktop, activity);
            entry.setModeId(QString(PhosphorLayout::ModeId::Autotile));
            applied = m_layoutManager->setAssignmentEntryDirect(screenId, desktop, activity, entry);
            if (applied) {
                // The mode is saved, but nothing is assigned to tile with, so
                // the end of this function tells the reason. It does so also
                // with showOsdOnLayoutSwitch off, because it explains why an
                // explicit user action had no visible effect.
                lacksAlgorithm = true;
                // No layoutApplied/autotileApplied signal fires for a direct
                // entry write. The cheatsheet refilter rides those signals, so
                // an open sheet needs the explicit nudge on this path.
                refreshCheatsheetIfVisible();
                // A snap-assist popup is stale the moment placement changes; the
                // two signal-driven arms and the scrolling arm all hide it, and
                // this arm's direct write reaches none of them.
                if (m_overlayService) {
                    m_overlayService->hideSnapAssist();
                }
            }
        }
    } else if (targetId == PhosphorLayout::ModeId::Scrolling) {
        // → Scrolling. The mode IS the assignment (the strip has
        // no layout entity), so like the bare-autotile arm this is
        // a direct entry write — applyLayoutById has nothing to
        // apply. Both sibling slots are carried so the toggle
        // stays lossless: cycling back restores the same snapping
        // layout and tiling algorithm this context had before.
        // Snap-float presave for a snapping→scrolling flip runs in
        // updateEngineScreens' derive pass (driven by the emitted
        // layoutAssigned), which fires before the scroll engine
        // claims the screen.
        // Seeded from the stored entry, not built fresh: the scrolling
        // template lives in a slot this arm never names, and
        // carryOverNonAssignmentActions excludes SetScrollingTemplate, so a
        // fresh entry would wipe the template on the way INTO the mode that
        // consumes it. Same seeding shape LayoutService::setAssignmentEntry
        // uses. The two sibling slots below are still re-resolved because their
        // resolvers widen past the exact context (empty-activity fallback).
        PhosphorZones::AssignmentEntry entry = m_layoutManager->assignmentWriteSeed(screenId, desktop, activity);
        entry.setModeId(QString(PhosphorLayout::ModeId::Scrolling));
        entry.snappingLayout = m_layoutManager->snappingLayoutForScreen(screenId, desktop, activity);
        if (entry.snappingLayout.isEmpty() && !activity.isEmpty()) {
            entry.snappingLayout = m_layoutManager->snappingLayoutForScreen(screenId, desktop, QString());
        }
        entry.tilingAlgorithm = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, activity);
        if (entry.tilingAlgorithm.isEmpty() && !activity.isEmpty()) {
            entry.tilingAlgorithm = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, QString());
        }
        applied = m_layoutManager->setAssignmentEntryDirect(screenId, desktop, activity, entry);
        if (applied) {
            // Direct writes fire no layoutApplied/autotileApplied, so
            // nudge every surface those signals normally refresh.
            refreshCheatsheetIfVisible();
            // Announce the mode change. Both sibling arms give feedback
            // (layoutApplied → Snapping, autotileApplied → Autotile, and
            // refuseModeByKey for the bare-autotile direct write), so
            // without this the primary way into scrolling was the only
            // silent one. showScrollingModeOsd exists for exactly this
            // announcement and was reachable only from the KCM apply path
            // and the desktop-switch OSD.
            if (isOsdTriggerEnabled(OsdTrigger::LayoutSwitch, screenId)) {
                showScrollingModeOsd(screenId, OsdTrigger::LayoutSwitch);
            }
            // A snap-assist popup is stale the moment placement changes;
            // both signal-driven arms hide it for that reason.
            if (m_overlayService) {
                m_overlayService->hideSnapAssist();
            }
        }
    } else {
        // Custom registered mode: preserve built-in slots and switch modeId directly.
        PhosphorZones::AssignmentEntry entry = m_layoutManager->assignmentWriteSeed(screenId, desktop, activity);
        entry.setModeId(targetId);
        entry.snappingLayout = m_layoutManager->snappingLayoutForScreen(screenId, desktop, activity);
        if (entry.snappingLayout.isEmpty() && !activity.isEmpty()) {
            entry.snappingLayout = m_layoutManager->snappingLayoutForScreen(screenId, desktop, QString());
        }
        entry.tilingAlgorithm = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, activity);
        if (entry.tilingAlgorithm.isEmpty() && !activity.isEmpty()) {
            entry.tilingAlgorithm = m_layoutManager->tilingAlgorithmForScreen(screenId, desktop, QString());
        }
        entry.scrollingTemplateLayout = m_layoutManager->scrollingTemplateLayoutForScreen(screenId, desktop, activity);
        if (entry.scrollingTemplateLayout.isEmpty() && !activity.isEmpty()) {
            entry.scrollingTemplateLayout =
                m_layoutManager->scrollingTemplateLayoutForScreen(screenId, desktop, QString());
        }
        applied = m_layoutManager->setAssignmentEntryDirect(screenId, desktop, activity, entry);
        if (applied) {
            refreshCheatsheetIfVisible();
            if (isOsdTriggerEnabled(OsdTrigger::LayoutSwitch, screenId) && !shouldSuppressOsd(screenId)
                && m_overlayService) {
                if (const PhosphorEngine::PlacementEngineBase* eng = engine(targetId)) {
                    m_overlayService->showModeOsd(eng->describeContextOsd(screenId, entry.payloadFor(targetId)),
                                                  screenId);
                }
            }
            if (m_overlayService) {
                m_overlayService->hideSnapAssist();
            }
        }
    }

    // If apply failed (e.g. layout was deleted), restore the correct filter
    if (applied) {
        // The toggle lays the screen out, so a record of an edit or a reshape
        // before it is spent. The arms that write the entry directly send no
        // signal that drops it (signals.cpp).
        m_reshapeTracker.dropRecords({screenId});
    } else {
        updateLayoutFilter();
        // The screen does not tile, so the order for its first tile is not for a later one.
        if (auto* const tile = qobject_cast<PhosphorTileEngine::AutotileEngine*>(autotileEngine());
            tile && targetId == PhosphorLayout::ModeId::Autotile) {
            tile->clearPendingInitialOrder(screenId);
        }
    }
    if (layoutSwitch.wasSaveRefused()) {
        return refuseModeByKey(screenId, targetBuiltIn.value_or(Mode::Snapping), Fault::NotSaved);
    }

    // Resnap autotiled windows into the new manual layout's zones using
    // autotile window order. resnapFromAutotileOrder maps window N to zone N,
    // giving a deterministic layout-fill. resnapCurrentAssignments can't be
    // used here because zone assignments are keyed by window ID globally —
    // it would find zone assignments from OTHER desktops' windows that happen
    // to share the same screen, producing wrong results.
    // Windows that were autotile-only (never zone-snapped) get their
    // pre-autotile floating geometry from the release of their tile
    // (handleEngineWindowsReleased). buildAutotileRestoreEntries gives it to
    // those that the release left.
    auto* concreteSnap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine());
    if (wasAutotile && !toSnapping) {
        // Autotile → Scrolling: the released windows re-enter the
        // strip, so replaying the preserved snap-ZONE half would
        // fight the scroll engine's placement. Drop it; the
        // windows' snap state stays in the unified record for a
        // later scrolling→snapping flip to restore.
        m_pendingSnapFloatRestores.clear();
    } else if (wasScrolling || (!wasAutotile && currentModeId != PhosphorLayout::ModeId::Snapping)) {
        // Scrolling → anywhere. The scroll release inside
        // applyLayoutById reaches handleEngineWindowsReleased, which
        // appends snap-ZONE entries that the updateEngineScreens tail
        // drain deliberately PRESERVES for "the mode-toggle consumer".
        // Every consumer below is gated on wasAutotile, so that
        // consumer never ran: the batch simply survived until the next
        // recompute's clear discarded it, and windows snapped to zones
        // before the screen entered scrolling never returned to those
        // zones. Resolve it here. To Snapping, the buffer resnap below
        // is what puts the windows back on their zones (it reads each
        // one's durable snap slot); the drain that follows releases the
        // FLOAT half, since a full consume discards the zone entries.
        // To Autotile it drops them for the same reason the
        // autotile→scrolling arm above does (the strip/stack owns
        // placement, and the snap state stays in the unified record).
        // Without an algorithm nothing tiles and the screen snaps, so
        // that case is the one to Snapping.
        if (toSnapping || lacksAlgorithm) {
            // Buffer-based resnap into the restored snapping layout,
            // scoped to the toggled screen and current desktop. This
            // used to happen only as a side effect of the rulesChanged
            // reconcile re-entering the KCM apply path mid-toggle;
            // with that reconcile deferred and self-write-suppressed,
            // this branch must drive its own resnap or the released
            // strip windows keep their scroll geometry. Mirrors
            // resnapIfManualMode (navigation.cpp) including the
            // engine-managed exclude union, and resnaps silently as it does.
            // The service() check is redundant defense, not a real
            // guard: WindowTracker assigns m_service in its
            // constructor and never nulls it, so a live adaptor always
            // has one. It is kept because the body dereferences it and
            // the invariant lives in another class's header, but do not
            // read it as evidence that a null service is reachable —
            // most daemon sites check only the adaptor, and they are
            // right to.
            // Also gated on the apply having SUCCEEDED and the screen actually
            // resolving a layout. A refused apply leaves the screen still
            // scrolling and an opt-out resolves no layout on purpose, so in
            // both cases there is nothing to resnap into: the call only
            // populated a buffer and drew a "no layout for screen" warning
            // per toggle. The sibling
            // autotile→snapping arm already carries the same resolve gate.
            //
            // The gate sits HERE rather than on the branch above on purpose:
            // the branch's tail emits the pending snap-float restores, and its
            // else arm CLEARS them, so moving a failed apply across that
            // boundary would discard the float half instead of replaying it.
            if (applied && m_layoutManager->resolveLayoutForScreen(screenId) && m_windowTracker
                && m_windowTracker->service() && m_snapService) {
                const QSet<QString> engineManagedScreens = tilingScreens();
                // The toggled screen's OWN desktop, not the global
                // current one: under per-output virtual desktops
                // (#648) the two differ, and this path knows which
                // screen was toggled. The KCM-apply sibling
                // (init_assignment_apply.cpp) still passes the global
                // current desktop because one call covers several
                // screens at once and the parameter takes a single
                // value; the per-window filter inside the service
                // is what keeps that case correct.
                m_windowTracker->resnapScreensToTheirLayouts(engineManagedScreens, {screenId}, desktop);
            }
            emitPendingSnapFloatRestoresForResnapBuffer();
        } else {
            m_pendingSnapFloatRestores.clear();
        }
    } else if (wasAutotile && (!applied || !concreteSnap)) {
        if (applied && snapEngine()) {
            qCWarning(lcDaemon) << "Snap engine is not a SnapEngine — autotile→snap resnap skipped";
        }
        // The resnap path below is what normally consumes the
        // snap-ZONE half that the updateEngineScreens tail drain
        // preserved for us. Bailing without draining leaves it to be
        // wiped by the next recompute's clear, or replayed by an
        // unrelated later consumer — so drop the preserved zone half
        // here. No restoration is attempted: this arm is reached
        // either because the layout apply failed (there is no target
        // layout to snap into) or because there is no SnapEngine to
        // apply the entries at all.
        emitPendingSnapFloatRestoresForResnapBuffer();
    } else if (applied && wasAutotile && concreteSnap) {
        // Build exclusion set: windows that fit into the target layout's zones
        // will be zone-snapped by the resnap D-Bus signal. Without excluding them,
        // buildAutotileRestoreEntries + emitBatchedResnap send float-geometry D-Bus calls that
        // arrive AFTER the resnap and overwrite the zone positions.
        // Use per-screen zone count (not global activeLayout) because each screen
        // may have a different layout assigned with a different zone count.
        // Only process entries for the CURRENT desktop (m_lastEngineOrders
        // accumulates entries across desktops after the merge fix).
        //
        // Batch all resnap entries into ONE signal to eliminate the race condition
        // where multiple per-screen signals cause the effect to restore geometries
        // and resnap in parallel.
        PhosphorPlacement::WindowTrackingService* wts = m_windowTracker ? m_windowTracker->service() : nullptr;
        QSet<QString> resnappedWindows;
        QVector<ZoneAssignmentEntry> allResnapEntries;

        // Zones already reserved by the windowsReleased snap-zone restores
        // (branch b — windows floated in autotile, which are absent from the
        // tile order). Feed them to the order-resnap so its positional
        // fallback never re-uses a reserved zone — the two-windows-one-zone
        // collision. Also mark those windows as resnapped so
        // buildAutotileRestoreEntries doesn't additionally emit a pre-tile
        // geometry restore for them.
        // The zones of the windows new to snapping are already sent, and one
        // that floated past the tile limit is absent from the order too.
        QStringList preClaimedZoneIds = m_zonesBeforeTileOrder.value_or(QStringList());
        for (const ZoneAssignmentEntry& e : m_pendingSnapFloatRestores) {
            // The RestoreSentinel arm is unreachable today — the
            // updateEngineScreens tail drain emitted every float
            // entry and left only zone entries behind. Kept as
            // defense so a future drain-mode change cannot silently
            // turn a float restore into a pre-claimed zone id.
            if (e.targetZoneId.isEmpty() || e.targetZoneId == RestoreSentinel) {
                continue; // float restore (no zone claimed)
            }
            if (e.targetZoneIds.isEmpty()) {
                preClaimedZoneIds.append(e.targetZoneId);
            } else {
                preClaimedZoneIds.append(e.targetZoneIds);
            }
            resnappedWindows.insert(e.windowId);
        }

        for (auto it = m_lastEngineOrders.constBegin(); it != m_lastEngineOrders.constEnd(); ++it) {
            if (it.key().desktop != desktop || it.key().activity != activity) {
                continue;
            }
            // Only resnap the focused screen — the toggle is per-screen
            if (it.key().screenId != screenId) {
                continue;
            }
            // Both per-window filters below need the tracking service to
            // judge a window, and both are written as `wts && …`, so a null
            // service passes EVERY window through — the anti-conservative
            // direction. An unjudgeable window must not be resnapped onto a
            // zone; skip the order-resnap entirely and let
            // buildAutotileRestoreEntries below hand these windows their
            // pre-tile geometry instead.
            if (!wts) {
                continue;
            }
            const QStringList& fullOrder = it.value();
            const QString& resnapScreenId = it.key().screenId;

            // Filter out floating windows — windowsReleased already
            // restored their snap-float state. Resnapping them would override
            // the restored float with a zone snap.
            // Also skip windows that have no zone, also not one from the release
            // above — the release or buildAutotileRestoreEntries gives them their pre-autotile geometry.
            // "Never snapped" is judged by recordedSnapZones (live assignment
            // OR the durable record snap slot), NOT the live cache alone: after
            // a daemon restart the live cache is cold, so a live-only check
            // would treat every previously-snapped window as never-snapped and
            // float-restore it instead of resnapping to its zone.
            QStringList windowOrder;
            for (const QString& windowId : fullOrder) {
                // The release gave a minimized window its zone already.
                if (resnappedWindows.contains(windowId)) {
                    continue;
                }
                // Minimize exception, mirroring the seed filter: a minimized
                // window reads as floating (suspension float), but it must
                // still receive its resnap entry or it unminimizes at the
                // stale autotile rect before anything places it.
                const bool minimized =
                    wts->windowRegistry() && wts->windowRegistry()->minimizedState(windowId).value_or(false);
                if (wts->isWindowFloating(windowId) && !minimized) {
                    continue;
                }
                if (wts->recordedSnapZones(windowId).isEmpty()) {
                    continue;
                }
                windowOrder.append(windowId);
            }

            // Use the raw, no-fallback calculation — NOT
            // calculateResnapEntriesFromAutotileOrder, whose "empty order ⇒
            // resnap from current assignments" fallback is the global-keyed
            // current-assignment resnap the comment above forbids here. When
            // windowOrder is empty (every window was never snapped, so the
            // filter above dropped them all), that fallback returns the
            // windows' stale current zone assignments — their tiled geometry —
            // which both re-pins them to the tile positions AND marks them as
            // resnapped, suppressing the intended pre-tile float-back in
            // buildAutotileRestoreEntries. The raw call returns nothing for an
            // empty order, letting those windows correctly float back.
            // A toggle landing on the explicit no-layout opt-out resolves no
            // layout on purpose; the calc would warn "no layout for screen"
            // on every such toggle and return empty. Skip the call for the
            // identical outcome without the misleading warning — windows are
            // not marked resnapped, buildAutotileRestoreEntries's
            // isWindowSnapped gate leaves the previously-snapped ones where
            // they are, and they float in place, which is the opt-out's
            // stated behavior. (Any null resolve skips the call from THIS
            // site — including a genuinely empty registry, where the outcome
            // is identical; the engine's warning still fires for its other
            // callers.)
            QVector<ZoneAssignmentEntry> entries;
            if (m_layoutManager->resolveLayoutForScreen(resnapScreenId)) {
                entries =
                    concreteSnap->calculateResnapFromAutotileOrder(windowOrder, resnapScreenId, preClaimedZoneIds);
            }
            // Derive the exclusion set from the entries actually produced —
            // not a min(windows, zoneCount) guess. With zones pre-claimed by
            // branch-b restores, fewer windows get a zone; a window that got
            // none must remain eligible for buildAutotileRestoreEntries (its
            // pre-tile geometry) rather than being silently dropped.
            for (const ZoneAssignmentEntry& e : entries) {
                resnappedWindows.insert(e.windowId);
            }
            allResnapEntries.append(entries);
        }
        // Batch the remaining restore entries into the resnap signal:
        // 1. Snap-ZONE restores collected during windowsReleased (the
        //    float half was already emitted by the updateEngineScreens
        //    tail drain, which preserves only the zone half for us)
        // 2. Autotile-only windows (never zone-snapped, need pre-tile geometry)
        // This eliminates individual D-Bus signals that would queue behind
        // the resnap, causing visible delay for floating/new windows.
        allResnapEntries.append(m_pendingSnapFloatRestores);
        m_pendingSnapFloatRestores.clear();
        QVector<ZoneAssignmentEntry> restoreEntries =
            buildAutotileRestoreEntries(resnappedWindows, desktop, activity, screenId);
        allResnapEntries.append(restoreEntries);

        // One batched signal; a batch emits no resnap feedback.
        concreteSnap->emitBatchedResnap(allResnapEntries);
    }
    if (!applied) {
        qCWarning(lcDaemon) << "Mode toggle: no layout for the mode" << targetId << "on" << screenId;
        return refuseModeByKey(screenId, targetBuiltIn.value_or(Mode::Snapping), Fault::NoLayout);
    }
    if (lacksAlgorithm) {
        return refuseModeByKey(screenId, targetBuiltIn.value_or(Mode::Snapping), Fault::NoLayout);
    }
    return {};
}

} // namespace PhosphorEngineRuntime
