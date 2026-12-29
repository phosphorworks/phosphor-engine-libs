// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ═══════════════════════════════════════════════════════════════════════════════
// Daemon — the KCM assignment-apply handler
//
// Split out of init_engines.cpp, which holds the engine wiring proper (the
// connect that installs this handler is still there). This is the apply pass
// itself: it classifies every effective screen by live mode, resnaps the
// snapping ones whose assignment changed, and announces the result per screen.
// ═══════════════════════════════════════════════════════════════════════════════

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include "runtime/engine/helpers.h"

#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/Logging.h>

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <utility>

namespace PhosphorEngineRuntime {

void EngineRuntime::handleAssignmentChangesApplied(const QStringList& changedScreenIdsList)
{
    const QSet<QString> changedScreenIds(changedScreenIdsList.begin(), changedScreenIdsList.end());
    if (!m_windowTracker || !m_screenManager || !m_layoutManager) {
        // Refresh the snapshot even when the resnap work below cannot run.
        // The tail of this function calls diffActiveAssignments, which is what
        // republishes each screen's active layout to the KWin effect, and the
        // guard above may have rejected the whole pass for a member that
        // republish does not use. Returning outright during a teardown or
        // re-init window left the effect's ActiveLayout cache stale for a KCM
        // apply that otherwise succeeded. diffActiveAssignments needs BOTH
        // m_layoutManager and m_screenManager (it enumerates effective screen
        // ids) and self-guards on the pair, so the check here is only to avoid
        // calling into it with nothing to do.
        if (m_layoutManager) {
            diffActiveAssignments();
        }
        return;
    }

    // The resnap below leaves the contexts out that are off.
    noteContextsOff();

    const QString activity = currentActivity();

    // Collect ENGINE-MANAGED screens (autotile AND scrolling — both
    // must be excluded from the snap resnap below) and per-screen OSD
    // data in one pass.
    //
    // Both keyed on the LIVE router mode rather than the raw
    // assignment id. updateEngineScreens leaves a context-disabled
    // scrolling or autotile assignment out of the engine set and the
    // router downgrades that screen to Snapping, so classifying by the
    // id alone excluded a screen snapping now owns from the resnap and
    // then announced a mode that is inert on it. Same live-mode gate
    // showOsdForScreens applies (osd.cpp).
    QSet<QString> engineManagedScreens;
    struct ScreenOsd
    {
        QString screenId;
        PhosphorZones::AssignmentEntry::Mode mode;
        QString modeId;
        QString algoId;
        DisabledReason disabled = DisabledReason::NotDisabled;
        int desktop = 0;
        // What the persisted assignment DECLARES, as opposed to the
        // live router mode: when the two disagree the router
        // downgraded the screen (its declared mode is disabled for
        // this context), and the OSD must explain that rather than
        // announce the fallback snapping layout.
        PhosphorZones::AssignmentEntry::Mode declaredMode = PhosphorZones::AssignmentEntry::Snapping;
        QString declaredModeId;
        QString assignmentId;
        // Resolved scrolling template for this context, empty on every other
        // mode (the resolver is mode-gated). Carried so the announce loop can
        // advance m_lastAnnouncedTemplateByScreen without re-resolving.
        QString templateId;
        // True when this apply changed ONLY the scrolling template (the screen
        // already had a scrolling card announced, for a different template):
        // the mode-switch OSD would announce a switch that did not happen,
        // so the OSD loop announces the template instead.
        bool templateOnly = false;
    };
    QVector<ScreenOsd> osdEntries;
    const QString fallbackModeId =
        m_modeRegistry ? m_modeRegistry->fallbackModeId() : QString(PhosphorLayout::ModeId::Snapping);
    const QStringList effectiveIds = m_screenManager->effectiveScreenIds();
    for (const QString& screenId : effectiveIds) {
        // Per-output virtual desktops (#648): each screen resolves its own desktop.
        const int desktop = currentDesktopForScreen(screenId);
        const QString assignmentId = m_layoutManager->assignmentIdForScreen(screenId, desktop, activity);
        const QString modeId = currentModeIdFor(screenId);
        const PhosphorZones::AssignmentEntry::Mode mode = currentModeFor(screenId);
        if (!modeId.isEmpty() && modeId != fallbackModeId) {
            engineManagedScreens.insert(screenId);
        }
        // Only show OSD for screens that actually changed.
        if (!changedScreenIds.isEmpty() && !changedScreenIds.contains(screenId)) {
            continue;
        }
        // Disabled probe FIRST, mirroring showOsdForScreens: a
        // disabled context has no mode or layout worth announcing, so
        // the reason card has to win over every branch below.
        // handleForPersisted is the right axis because this apply has
        // already pinned the (desktop, activity) tuple while the
        // screen's mode stays live.
        DisabledReason why = DisabledReason::NotDisabled;
        if (m_contextResolver) {
            why = toDaemonDisabledReason(
                m_contextResolver->disabledReason(m_contextResolver->handleForPersisted(screenId, desktop, activity)));
        }
        // The algorithm display name still comes from the assignment
        // id: the router reports the MODE, not which algorithm the
        // cascade picked for the screen. Only asked for on an autotile
        // ID — extractAlgorithmId warns on anything else — and the
        // other modes never read the field.
        const QString algoId = PhosphorLayout::LayoutId::isAutotile(assignmentId)
            ? PhosphorLayout::LayoutId::extractAlgorithmId(assignmentId)
            : QString();
        const QString declaredModeId =
            m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity).effectiveModeId();
        const PhosphorZones::AssignmentEntry::Mode declared =
            PhosphorZones::AssignmentEntry::modeForWireString(declaredModeId)
                .value_or(PhosphorZones::AssignmentEntry::Snapping);
        // Template-only detection: this screen's last announced card was a
        // scrolling one, and the resolved template has changed since. A screen
        // absent from the announce map (fresh screen, first apply, or a card of
        // another kind last time) is NOT template-only — the mode card is the
        // honest announcement there.
        //
        // Keyed on m_lastAnnouncedTemplateByScreen rather than the assignment
        // snapshot: the rule-driven setter runs diffActiveAssignments
        // synchronously before this handler, so the snapshot is already
        // refreshed by the time a gate could read it.
        QString templateId;
        bool templateOnly = false;
        if (PhosphorLayout::LayoutId::isScrolling(assignmentId)) {
            const PhosphorZones::ScrollingTemplate templ =
                m_layoutManager->scrollingTemplateForContext(screenId, desktop, activity);
            if (templ.isValid()) {
                templateId = templ.id.toString();
            }
            const auto announcedIt = m_lastAnnouncedTemplateByScreen.constFind(screenId);
            templateOnly = announcedIt != m_lastAnnouncedTemplateByScreen.constEnd() && *announcedIt != templateId;
        }
        osdEntries.append({screenId, mode, modeId, algoId, why, desktop, declared, declaredModeId, assignmentId,
                           templateId, templateOnly});
    }

    // Resnap only the snapping-mode screens whose assignments actually changed.
    // changedScreenIds scopes the resnap to avoid spurious geometry-set on
    // screens whose layout didn't change (prevents flicker on unrelated VS).
    // Restrict the resnap to each screen's CURRENT virtual desktop (the
    // filter compares every window against its own screen's desktop, so
    // multi-screen KCM applies stay correct). Without it, a per-desktop
    // assignment change resnaps windows parked on OTHER desktops into the
    // just-assigned layout's zones — the user sees one desktop's layout
    // leak onto every desktop. Mirrors resnapIfManualMode (navigation.cpp).
    // The resnap is silent, so the mode card is the only feedback. An
    // opted-out screen among changedScreenIds needs no filtering here: its
    // layout resolves null downstream, so no window is moved on its account.
    m_windowTracker->resnapScreensToTheirLayouts(engineManagedScreens, changedScreenIds, currentDesktop());
    // The resnap placed those screens' windows under their current gap verdict,
    // so record it. A rule-driven apply runs inside reconcileActiveAssignments,
    // whose gap pass would otherwise restate the same windows a second time.
    QStringList resnappedScreens;
    for (const QString& screenId : effectiveIds) {
        if ((changedScreenIds.isEmpty() || changedScreenIds.contains(screenId))
            && !engineManagedScreens.contains(screenId)) {
            resnappedScreens.append(screenId);
        }
    }
    m_snapGapTracker.refresh(resnappedScreens, [this](const QString& screenId) {
        return snapGapVerdict(screenId);
    });
    // Restore snap-float positions for windows this KCM apply released
    // from autotile — the buffer-based resnap above cannot cover
    // floating windows (see the helper).
    emitPendingSnapFloatRestoresForResnapBuffer();
    reclaimWaitingZonesForLayoutChanges();

    // Show OSD for changed screens — use locked OSD variant when context is locked.
    // KCM Apply is an explicit user-driven layout assignment change, so the regular
    // preview OSDs gate on showOsdOnLayoutSwitch (matching cycle / quick-layout /
    // zone-selector-drop). The locked-context OSD bypasses the toggle by design — it
    // explains why a requested change had no visible effect on that screen, the same
    // pattern used for the mode-toggle locked feedback in connectShortcutSignals().
    // The trigger gate runs per screen inside the loop (isOsdTriggerEnabled)
    // so a SetOsdEnabled context rule can force a card past an off toggle on
    // one monitor without opening every other.
    // assignmentSource() does not see snapping without a layout that is for all desktops or activities.
    const auto isSnappingAssigned = [&](const QString& screenId, int desktop) {
        return m_layoutManager->assignmentSource(screenId, desktop, activity)
            != PhosphorZones::LayoutRegistry::AssignmentSource::Default
            || m_layoutManager->assignsMode(screenId, desktop, activity);
    };
    for (const auto& osd : std::as_const(osdEntries)) {
        // A screen settling on the compositor's first pixel-size report, on
        // the stand-in a cleared report leaves, or on a stand-in that moved
        // while it awaits that report (EngineRuntime::onCompositorPixelSizeChanged,
        // the screenGeometryChanged handler) is resnapped above but gets no
        // card: the change is the monitor's real size replacing a stand-in,
        // or one stand-in replacing another, not something the user did.
        // Ahead of the template-ledger drop below, because no card replaces
        // the one it last announced.
        if (m_reshapeTracker.isSilent(osd.screenId)) {
            continue;
        }
        // Every card this loop can still show for the screen replaces whatever
        // it announced last, so drop the recorded template up front and let the
        // scrolling arms below re-record it. Leaving it would make the NEXT
        // apply read "the user already saw template X" after a disabled, locked
        // or snapping card had taken its place on screen.
        m_lastAnnouncedTemplateByScreen.remove(osd.screenId);
        // The assigned mode is off for all screens. This goes first, because
        // osd.disabled is about the snapping that then runs. A screen without an
        // assignment did not ask for snapping.
        const bool isBuiltInMode = PhosphorZones::AssignmentEntry::modeForWireString(osd.modeId).has_value();
        const bool isBuiltInDeclared =
            PhosphorZones::AssignmentEntry::modeForWireString(osd.declaredModeId).has_value();
        const bool hasNoLayoutByChoice = m_layoutManager->snappingLayoutForScreen(osd.screenId, osd.desktop, activity)
            == PhosphorZones::NoSnappingLayout;
        const bool asksForSnapping = osd.modeId == PhosphorLayout::ModeId::Snapping
            && osd.declaredModeId == PhosphorLayout::ModeId::Snapping && !hasNoLayoutByChoice
            && !isCurrentContextLockedForMode(osd.screenId, osd.mode) && isSnappingAssigned(osd.screenId, osd.desktop);
        const bool lacksItsMode =
            osd.declaredModeId != PhosphorLayout::ModeId::Snapping && osd.modeId != osd.declaredModeId;
        if ((asksForSnapping || lacksItsMode) && !modeEnabledById(osd.declaredModeId)) {
            if (isBuiltInDeclared) {
                showModeOffOsd(osd.screenId, osd.declaredMode);
            }
            continue;
        }
        // Tiling without an algorithm, and the caller of this apply tells it. This goes
        // first, because osd.disabled is about the snapping that then runs.
        if (!m_layoutService->announcesMissingLayout() && osd.declaredModeId == PhosphorLayout::ModeId::Autotile
            && osd.modeId != osd.declaredModeId
            && contextDisabledReason(m_settings.get(), osd.declaredMode, osd.screenId, osd.desktop, activity)
                == DisabledReason::NotDisabled) {
            continue;
        }
        // Disabled context → announce the reason, never a layout or a
        // mode. Bypasses showOsdOnLayoutSwitch for the same reason the
        // locked card below does: it explains why an explicit user
        // apply had no visible effect on this screen.
        if (osd.disabled != DisabledReason::NotDisabled) {
            showContextDisabledOsd(osd.screenId, osd.desktop, activity, osd.disabled);
            continue;
        }
        // Suppressed context → no active layout. Announce that, rather
        // than staying silent: this apply was an explicit user action, and
        // the sibling desktop-switch path (showOsdForScreens) shows the
        // same "not assigned" card for the same condition. The card
        // bypasses showOsdOnLayoutSwitch for the reason the disabled and
        // locked ones do.
        if (m_layoutManager->isContextActiveLayoutSuppressed(osd.screenId, osd.desktop, activity)) {
            showNotAssignedOsd(osd.screenId);
            continue;
        }
        // Downgraded: the assignment declares a non-snapping mode but the
        // router runs another mode because the declared mode is disabled for
        // this context.
        if (osd.declaredModeId != osd.modeId && osd.declaredModeId != PhosphorLayout::ModeId::Snapping) {
            const DisabledReason declaredWhy = isBuiltInDeclared
                ? contextDisabledReason(m_settings.get(), osd.declaredMode, osd.screenId, osd.desktop, activity)
                : DisabledReason::NotDisabled;
            if (declaredWhy != DisabledReason::NotDisabled) {
                showContextDisabledOsd(osd.screenId, osd.desktop, activity, declaredWhy);
            } else {
                showNotAssignedOsd(osd.screenId);
            }
            continue;
        }
        // Snapping without a layout: the assignment has none, and there is no default one. The end of tiling in the
        // settings can leave such an assignment. A choice of "no layout", also as the default one, needs no text.
        if (osd.modeId == PhosphorLayout::ModeId::Snapping && modeEnabled(osd.mode) && !hasNoLayoutByChoice
            && !isCurrentContextLockedForMode(osd.screenId, osd.mode)
            && !m_layoutManager->layoutForScreen(osd.screenId, osd.desktop, activity)
            && (m_settings->defaultLayoutId() != PhosphorZones::NoSnappingLayout
                || m_layoutManager->isDefaultAssignmentSuppressedForContext(osd.screenId, osd.desktop, activity))) {
            showNotAssignedOsd(osd.screenId);
            continue;
        }
        const bool isLocked = isBuiltInMode
            ? isCurrentContextLockedForMode(osd.screenId, osd.mode)
            : (m_contextResolver
               && m_contextResolver->isLocked(m_contextResolver->handleForModeId(osd.screenId, osd.modeId)));
        if (isLocked) {
            // Only a snapping screen has a layout the lock badge can
            // sit on. Autotile, scrolling, and custom modes take the text card.
            if (osd.modeId == PhosphorLayout::ModeId::Snapping && snapEngine()) {
                showLockedPreviewOsd(osd.screenId);
            } else {
                showLockedOsd(osd.screenId);
            }
        } else if (!isOsdTriggerEnabled(OsdTrigger::LayoutSwitch, osd.screenId)) {
            continue;
        } else if (osd.modeId == PhosphorLayout::ModeId::Scrolling) {
            // The ledger advance lives inside showScrollingModeOsd /
            // showScrollingTemplateOsd (the funnels EVERY scrolling-card
            // producer routes through), not here — recording only on this
            // path made a shortcut-toggled screen's next KCM template apply
            // re-announce a mode switch that already happened. The one case
            // those funnels cannot see is the silent template CLEAR below,
            // which shows no card and records its empty id explicitly.
            if (osd.templateOnly) {
                // Template-only apply: the engine did not switch, only the
                // strip's sizing vocabulary did. Announce the template (the
                // overlay captions it "Column template"), or stay silent on
                // a clear — a mode-switch card for either would announce a
                // switch that did not happen.
                const PhosphorZones::ScrollingTemplate templ =
                    m_layoutManager->scrollingTemplateForContext(osd.screenId, osd.desktop, activity);
                if (templ.isValid()) {
                    showScrollingTemplateOsd(templ, osd.screenId);
                } else {
                    // Silent clear: no card, so the funnels never see it.
                    // Record the empty id here or the NEXT template apply
                    // would misread the ledger and announce a mode switch.
                    m_lastAnnouncedTemplateByScreen.insert(osd.screenId, QString());
                }
            } else {
                // The mode switch itself is the OSD content.
                showScrollingModeOsd(osd.screenId, OsdTrigger::LayoutSwitch);
            }
        } else if (osd.modeId == PhosphorLayout::ModeId::Autotile) {
            if (osd.algoId == PhosphorZones::NoTilingAlgorithm) {
                // Explicit per-context opt-out: the screen is in autotile
                // mode with no algorithm ON PURPOSE, so nothing tiles and no
                // card shows — the None-pick silent posture the scrolling
                // template clear established. Without this gate the registry
                // lookup below misses and the card would print the raw
                // reserved word at the user.
            } else if (!osd.algoId.isEmpty()) {
                // Resolve the algorithm's human-readable display
                // name via the registry instead of surfacing the
                // wire-format id (e.g. "bsp" → "Binary Split").
                // Mirrors the algorithm display-name resolution in the
                // per-screen OSD path (showOsdForScreens, osd.cpp).
                const auto* algo = m_algorithmRegistry ? m_algorithmRegistry->algorithm(osd.algoId) : nullptr;
                const QString displayName = algo ? algo->name() : osd.algoId;
                showLayoutOsdForAlgorithm(osd.algoId, displayName, osd.screenId);
            } else {
                // Autotile mode with no algorithm resolved. The three
                // autotile arms in this file each answer differently and
                // this one used to answer with silence and no trace, so a
                // user reporting "Apply did nothing" left nothing in the
                // journal to distinguish it from a dropped signal.
                qCWarning(lcDaemon) << "Assignment apply: autotile screen has no algorithm id, no OSD shown screen="
                                    << osd.screenId << "desktop=" << osd.desktop;
            }
        } else if (osd.modeId == PhosphorLayout::ModeId::Snapping && snapEngine()) {
            // Per-output virtual desktops (#648): each screen resolves
            // its own desktop, captured with the entry above.
            PhosphorZones::Layout* layout = m_layoutManager->layoutForScreen(osd.screenId, osd.desktop, activity);
            if (layout)
                showLayoutOsd(layout, osd.screenId);
        } else if (!osd.modeId.isEmpty() && !shouldSuppressOsd(osd.screenId) && m_overlayService) {
            if (const PhosphorEngine::PlacementEngineBase* modeEngine = engine(osd.modeId)) {
                const QString payload = modeEngine->parseLayoutId(osd.assignmentId).value_or(QString());
                const QVariantMap desc = modeEngine->describeContextOsd(osd.screenId, payload);
                if (!desc.isEmpty()) {
                    m_overlayService->showModeOsd(desc, osd.screenId);
                }
            }
        }
    }

    // A screen whose shape changed before this apply was just laid out under
    // its current verdict, so a pending reshape record for it is spent: left
    // in place, the next reconcile would resnap and announce it a second time.
    if (changedScreenIds.isEmpty()) {
        m_reshapeTracker.clearRecords();
    } else {
        m_reshapeTracker.dropRecords(changedScreenIdsList);
    }

    // Refresh the active-assignment snapshot to what was just applied,
    // so a later rule edit diffs against reality (this path also runs
    // for legacy setAssignmentEntry-driven applies, which bypass
    // reconcileActiveAssignments and would otherwise leave it stale).
    diffActiveAssignments();
}

} // namespace PhosphorEngineRuntime
