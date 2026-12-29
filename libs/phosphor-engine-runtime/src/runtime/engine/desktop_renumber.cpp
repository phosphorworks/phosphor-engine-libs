// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Desktop and activity edits: KWin's desktop list renumbered (a desktop
// removed, inserted or moved, live or while the daemon was down), the desktop
// count changed, an activity went away. Every store keyed on a desktop NUMBER
// or an activity id is moved here (orchestrator_phaseb_1).
//
// The rules are the user's configuration, not run-time state. The rules of a
// desktop or an activity that is absent now stay in the rule store and apply
// again when it is back: a start-up with fewer desktops, another session or a
// missing activity removes none of them. Only a renumber moves them, and only
// a removed desktop whose number another desktop holds now loses its context
// settings (renumberDesktopRules).

#include "outsiderules.h"

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/DesktopLayoutRemap.h>
#include <PhosphorEngineRuntime/DesktopRuleRemap.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/IWorkspaceHost.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <QScopeGuard>

#include <algorithm>
#include <functional>
#include <utility>

namespace PhosphorEngineRuntime {

namespace {

/// The rules (layouts, modes, templates, gaps, the disable switches, which
/// are rules too, and the window rules that name a desktop) moved by @p remap
/// in one write: setAllRules persists once and emits rulesChanged once.
/// @p applies picks the rules that the renumber reaches. The layout
/// registry's session layout switches move in the same step when
/// @p moveSessionLayer is set, and the registry writes the rules as its own
/// write, so the moved rules do not drop the moved switches
/// (renumberRulesAndSessionLayer).
void applyDesktopRenumber(PhosphorRules::RuleStore* store, PhosphorZones::LayoutRegistry* registry,
                          const PhosphorEngine::DesktopRemap& remap,
                          std::function<bool(const PhosphorRules::Rule&)> applies, bool moveSessionLayer)
{
    const OutsideRules outside(store);
    const QList<PhosphorRules::Rule> rules = store ? store->ruleSet().rules() : QList<PhosphorRules::Rule>();
    // A removed desktop whose number another desktop holds now loses its
    // context settings. The log says so, so that the loss is never silent.
    const auto dropped = std::count_if(rules.cbegin(), rules.cend(), [&](const PhosphorRules::Rule& rule) {
        const int desktop = contextSettingDesktop(rule);
        return desktop >= 1 && remap.settingTarget(desktop) == 0 && (!applies || applies(rule));
    });
    const auto renumber = [&remap, &applies](const QList<PhosphorRules::Rule>& from) {
        return renumberDesktopRules(from, remap, applies);
    };
    const auto remapped = renumber(rules);
    if (remapped && dropped > 0) {
        qCWarning(lcDaemon) << "Virtual desktop removed:" << dropped
                            << "context setting(s) of the removed desktop deleted";
    }
    renumberRulesAndSessionLayer(store, registry, remap, remapped, moveSessionLayer);
    outside.move(renumber);
}

/// A window takes its zone or its float of snapping along only from a desktop
/// that snaps. The renumber gives the record of a removed desktop the number of
/// the next one, so the mode of the removed one is asked before it, while the
/// rules still name it. @p applies picks the records that the renumber reaches.
void endPlacesOfRemovedDesktops(PhosphorPlacement::WindowTrackingService* service,
                                const PhosphorZones::LayoutRegistry* registry,
                                const PhosphorEngine::DesktopRemap& remap,
                                const std::function<bool(const PhosphorEngine::WindowPlacement&)>& applies = {})
{
    using PhosphorEngine::WindowPlacement;
    if (!service || !registry) {
        return;
    }
    const int changed = service->placementStore().transform([&](WindowPlacement& record) {
        const auto slot = record.engines.find(WindowPlacement::snapEngineId());
        if (slot == record.engines.end() || slot->state == WindowPlacement::stateReleased()
            || (slot->zoneIds.isEmpty() && slot->placeByContext.isEmpty()) || record.virtualDesktop < 1
            || remap.map(record.virtualDesktop) != 0 || (applies && !applies(record))
            || registry->modeForScreen(record.screenId, record.virtualDesktop, record.activity)
                == PhosphorZones::AssignmentEntry::Snapping) {
            return false;
        }
        slot->zoneIds.clear();
        // Without places, a float is not known to be that of this desktop.
        if (slot->state == WindowPlacement::stateSnapped() || !slot->placeByContext.isEmpty()) {
            slot->state = QString(WindowPlacement::stateReleased());
            slot->isUnchosen.reset();
        }
        return true;
    });
    if (changed > 0) {
        service->markDirty(PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
    }
}

/// Whether a rule is one of @p startupRules as start-up found it, not added or
/// edited since: the late desktop list's renumber moves only those (F1045).
std::function<bool(const PhosphorRules::Rule&)> unchangedStartupRule(const QList<PhosphorRules::Rule>& startupRules)
{
    QHash<QUuid, PhosphorRules::Rule> byId;
    for (const PhosphorRules::Rule& rule : startupRules) {
        byId.insert(rule.id, rule);
    }
    return [byId = std::move(byId)](const PhosphorRules::Rule& rule) {
        const auto it = byId.constFind(rule.id);
        return it != byId.constEnd() && *it == rule;
    };
}

} // namespace

void EngineRuntime::onDesktopsRenumbered(const PhosphorEngine::DesktopRemap& remap)
{
    m_lastRenumberHeldWindowRules =
        m_workspaceController != nullptr || (m_workspaceHost && m_workspaceHost->runsOwnDynamicWorkspaces());
    // The rules and the layouts reach disk in the new numbering at once. The
    // desktop ids, the placement records and the strips go to disk with them
    // when the renumber is done, not with the debounced save. A stop before
    // the debounced save would leave new ids beside records in the old
    // numbering, and the next start would restore windows onto the wrong
    // desktops. WindowTracker::setKnownDesktopIds marks the records and the
    // strips dirty when the new ids move a number. The engines move both in
    // the calls below, and the guard writes them after the last move.
    //
    // The desktopsChanged handler has stored the new ids already, for a live
    // change and for a late first list. The start-up renumber of a first list
    // that was in time (m_running still false) comes before its ids are
    // stored, so reconcileDesktopsAtStartup saves for it.
    const bool lateStartup = m_lateStartupRenumberUpTo.has_value();
    const auto saveWhenDone = qScopeGuard([this, lateStartup] {
        if ((m_running || lateStartup) && m_windowTracker) {
            m_windowTracker->saveStateNow();
        }
    });

    // The start-up renumber, brought by a first desktop list that came late
    // (reconcileDesktopsAtStartup). The effect's window batch can beat it, and
    // whatever the engines placed from that batch is in the live numbering
    // already, so this corrects only what was restored from disk and not seen
    // live since (cr1_f1045_late_desktop_list): the rules start-up found and
    // nobody has edited since, the placement records no window has touched,
    // and the strips the scroll engine staged from the last session. The snap
    // and autotile engines restore nothing of their own (a reopen re-commits
    // their state from the records). Every engine's live state, the window
    // records, the order memo and a rule added or changed since keep their
    // numbers, and the rule change's own deferred reconcile re-resolves each
    // screen against the moved rules.
    PhosphorPlacement::WindowTrackingService* const placements = m_windowTracker ? m_windowTracker->service() : nullptr;
    if (m_lateStartupRenumberUpTo) {
        const quint64 restoredUpTo = *m_lateStartupRenumberUpTo;
        const auto resetLateStartup = qScopeGuard([this] {
            m_lateStartupRenumberUpTo.reset();
            if (m_reclaimLayoutChangesPending) {
                scheduleReclaimForLayoutChanges();
            }
        });
        endPlacesOfRemovedDesktops(placements, m_layoutManager.get(), remap,
                                   [&](const PhosphorEngine::WindowPlacement& record) {
                                       return record.sequence <= restoredUpTo
                                           && !(m_windowRegistry && m_windowRegistry->desktopContext(record.windowId));
                                   });
        applyDesktopRenumber(m_ruleStore.get(), m_layoutManager.get(), remap,
                             holdWindowRulesWhile(m_lastRenumberHeldWindowRules,
                                                  unchangedStartupRule(std::exchange(m_lateStartupRules, {}))),
                             /*moveSessionLayer=*/false);
        if (m_layoutManager) {
            renumberLayoutAllowedDesktops(
                *m_layoutManager, remap,
                unchangedStartupAllowedDesktops(std::exchange(m_lateStartupAllowedDesktops, {})));
        }
        int recordsMoved = 0;
        if (placements) {
            recordsMoved = placements->placementStore().remapRestoredDesktopZones(remap, restoredUpTo);
            if (recordsMoved > 0) {
                placements->markDirty(PhosphorPlacement::WindowTrackingService::DirtyWindowPlacements);
            }
        }
        if (auto* scroll = qobject_cast<PhosphorScrollEngine::ScrollEngine*>(scrollEngine())) {
            scroll->remapRestoredStripStash(remap);
        }
        if (!m_reclaimLayoutChangesPending) {
            primeSnappingContextSnapshots();
        }
        qCInfo(lcDaemon) << "Virtual desktops renumbered while the daemon was down, list read late:" << remap.oldCount()
                         << "->" << remap.newCount()
                         << "desktops; moved the rules, the allowed desktops of the layouts," << recordsMoved
                         << "restored placement record(s) and the restored strips";
        return;
    }

    // The rects of these zones go out ahead of the announce below, as those of a report before the change do.
    if (m_tilingService) {
        m_tilingService->takeHeldZonesAlong(remap);
    }
    // The rules first, because everything below reads them: the re-seed
    // resolves each screen's mode, diffActiveAssignments resolves each context
    // through isContextDisabled, and hideDisabledAndRefresh is named for it.
    // Moving them afterwards would publish one pass built from the old
    // numbering (F786). While dynamic workspaces run only the context settings
    // move (holdWindowRulesWhile, decision rule_reap, F402): the controller
    // creates and reaps desktops as windows come and go, so a desktop number
    // is a position that churns many times a session. Following those edits
    // would switch off every window rule naming a reaped desktop for good and
    // rewrite rules.json each time. The reaper keeps each desktop that a
    // context setting names (initializeWorkspaces), so no reap drops them.
    // RuleService::windowRulesHeldOnRenumber gives the settings app the same
    // test. The session layout switches move with
    // them: they are the layouts of a desktop as much as its rules are.
    endPlacesOfRemovedDesktops(placements, m_layoutManager.get(), remap);
    applyDesktopRenumber(m_ruleStore.get(), m_layoutManager.get(), remap,
                         holdWindowRulesWhile(m_lastRenumberHeldWindowRules, {}), /*moveSessionLayer=*/true);

    // Same ordering the count handler documents: a live preview resolves its
    // state through a create-if-missing lookup, so a cancel arriving after the
    // prune would resurrect a state for the desktop that just went away. Ahead
    // of every engine change, the remaps' prunes included.
    if (m_dragResolver) {
        m_dragResolver->cancelDragInsertPreviews();
        // A snap assist still to be computed for a drop holds that drop's
        // desktop by number.
        m_dragResolver->remapDesktops(remap);
    }
    // KWin has already moved a removed desktop's windows to its successor, and
    // the effect may have re-announced them there, but every engine still
    // keys them under the removed number, so the remaps' prunes below release
    // them with the context. Noted before the first prune and handed back once
    // everything is renumbered (F800).
    QSet<int> removedDesktops;
    for (int oldDesktop = 1; oldDesktop <= remap.oldCount(); ++oldDesktop) {
        if (remap.map(oldDesktop) == 0) {
            removedDesktops.insert(oldDesktop);
        }
    }
    const bool readoptEvictees = m_running && !removedDesktops.isEmpty() && m_tilingService && m_windowTracker;
    if (readoptEvictees) {
        m_tilingService->noteRenumberEvictees(m_windowTracker->knownWindowIds(), removedDesktops);
    }
    // Re-announce the managed set as a desktop switch when the renumber may
    // have cost the effect the last one (F692). The effect re-reads its
    // per-output report cache into the new numbering on KWin's own renumber,
    // and its staleness gate drops WHOLE any switch announce whose per-screen
    // desktop stamps disagree with that cache. A switch announce still in
    // flight when KWin renumbered arrives stamped in the OLD numbering and is
    // dropped there, which leaves the effect owing the switched output an
    // announce (its SwitchAnnounceLedger) that the re-seed below does not
    // send when the managed set did not change. The adaptor coalesces onto
    // the next event-loop turn and stamps each screen's desktop at emit time,
    // so this announce carries the new numbering, is accepted and settles the
    // ledger. An output that showed a removed desktop is owed one even with
    // no switch announce behind it (C57): KWin moves it to the successor,
    // which usually takes the removed number, so the effect's per-output
    // report is a repeat it never sends and no screenDesktopChanged handler
    // announces anything. Not for every renumber (C32): with no switch
    // behind it the effect reads the announce as an edge-less switch and
    // voids every output's in-flight applies, so the adaptor sends it only
    // when the renumber moved a desktop its last switch announce stamped
    // (whether that announce was lost the daemon cannot tell, C61), or
    // removed one a screen was showing (reannounceAfterRenumber). Queued
    // HERE, ahead of every engine change, because a tile batch relayed while
    // an announce is queued is held and sent right behind it, and no batch
    // of this pass may be in flight ahead of it. Not at start-up (m_running
    // false): no switch has been announced yet that this could correct.
    if (m_running && m_tilingService) {
        m_tilingService->reannounceAfterRenumber(remap);
    }
    // Every engine takes the change through the one map, an insert and a
    // reorder included: each prunes a removed desktop's state while the
    // numbers are still the old ones, then moves the rest with their desktops
    // (IPlacementEngine::remapDesktops). Snap's also moves every engine's
    // per-desktop zones in the placement records.
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        engine->remapDesktops(remap);
    }
    if (m_windowTracker) {
        m_windowTracker->remapSuspendedPlaces(remap);
    }
    // The daemon's own desktop-keyed memo moves with them. It is the window
    // order a mode toggle re-seeds from, so leaving it on the old numbering
    // would hand a desktop the order of the one that had its number. Built
    // fresh so a moving entry cannot land on one not yet visited; a removed
    // desktop's order goes.
    QHash<TilingStateKey, QStringList> remappedOrders;
    remappedOrders.reserve(m_lastEngineOrders.size());
    for (auto it = m_lastEngineOrders.constBegin(); it != m_lastEngineOrders.constEnd(); ++it) {
        TilingStateKey key = it.key();
        const int to = remap.map(key.desktop);
        if (to == 0 && key.desktop != 0) {
            continue;
        }
        key.desktop = to;
        remappedOrders.insert(key, it.value());
    }
    m_lastEngineOrders = std::move(remappedOrders);
    // Keep snapping context snapshots in the new numbering ahead of
    // renumberLayoutAllowedDesktops(), which emits layoutsChanged synchronously.
    QHash<PhosphorEngine::PlacementStateKey, SnappingContextSnapshot> remappedSnapping;
    remappedSnapping.reserve(m_snappingLayoutByContext.size());
    for (auto it = m_snappingLayoutByContext.constBegin(); it != m_snappingLayoutByContext.constEnd(); ++it) {
        PhosphorEngine::PlacementStateKey key = it.key();
        const int to = remap.map(key.desktop);
        if (to == 0 && key.desktop != 0) {
            continue;
        }
        key.desktop = to;
        remappedSnapping.insert(key, it.value());
    }
    m_snappingLayoutByContext = std::move(remappedSnapping);
    // The window records LAST. Each record the remap moves emits
    // metadataChanged, and its subscriber runs the desktop-membership
    // reconcile; with an engine still on the old numbering that reconcile
    // reads a window whose desktop was only renumbered as having left it, and
    // the drop-on-leave clears the zone or the column it still holds there.
    if (m_windowRegistry) {
        // Defer off-context open flushing until reseedScreenDesktopsAfterRenumber()
        // updates every engine's per-output desktop to the new numbering.
        const TilingService::OffContextFlushSuppressScope suppressOffContextFlush(m_tilingService);
        m_windowRegistry->remapDesktops(remap);
        // A window that told its new number before this waits for the engines.
        if (m_tilingService) {
            m_tilingService->takeHeldMembershipChanges();
        }
    }
    // The desktops each layout is allowed on, after the engines and the
    // window records: the change emits layoutsChanged, whose subscribers
    // resolve the contexts and prune zone assignments, so they must see
    // every store in the new numbering. It also drops the cached layout list
    // of the layout picker, which is keyed by desktop number only.
    if (m_layoutManager) {
        renumberLayoutAllowedDesktops(*m_layoutManager, remap);
    }

    // At start-up (reconcileDesktopsAtStartup, m_running still false) the
    // first resolution comes after this anyway: start() runs
    // syncModeFromAssignments and finalizeStartup once the desktops are in.
    if (!m_running) {
        return;
    }
    // VirtualDesktopManager moved its own per-screen desktop map through the
    // same map, but SILENTLY: emitting screenDesktopChanged there would run
    // the whole context-switch pass against engine state that had not been
    // renumbered yet. Nothing else re-resolves, so the published active-layout
    // map and the overlays would keep the old answer for every screen whose
    // number moved. Every screen's number is already correct when this runs,
    // for any change, so the re-seed and the diff below resolve against the
    // new numbering.
    reseedScreenDesktopsAfterRenumber();
    // A screen that showed a removed desktop now shows its successor, whose
    // assignment can be snapping: the recompute in the re-seed demoted it, and
    // nothing else on this path puts the released windows back on their zones.
    flushPendingSnapZoneRestores();
    // After the registry's remap and the re-seed, so a window's span and its
    // screen's desktop are both in the new numbering: a window in view goes
    // back to the engine now, one out of view waits for the switch to it.
    if (readoptEvictees) {
        m_tilingService->readoptRenumberEvictees(
            [this](const QString& screenId, const PhosphorEngine::DesktopSpan& span) {
                return span.coversDesktop(m_virtualDesktopManager->currentDesktopForScreen(screenId))
                    && span.coversActivity(
                        PhosphorWorkspaces::ActivityManager::currentActivityOrEmpty(m_activityManager.get()));
            });
    }
    // Deferred off-context opens whose desktop renumbered onto a screen's
    // successor desktop flush now that all engines hold the new numbering.
    if (m_tilingService && m_screenManager) {
        for (const QString& screenId : m_screenManager->effectiveScreenIds()) {
            m_tilingService->flushOffContextOpensForScreen(screenId);
        }
    }
    // A screen that showed a removed desktop shows other windows now, so the
    // layout recorded for it tells nothing about them.
    m_reshapeTracker.remapDesktops([&remap](int desktop) {
        return remap.map(desktop);
    });
    // The contexts that are off have new numbers. A desktop that shows now in place of a removed one is not laid out.
    (void)takeScreensOnAgain();
    diffActiveAssignments();
    if (m_reclaimLayoutChangesPending) {
        reclaimWaitingZonesForLayoutChanges();
    }
    if (!m_reclaimLayoutChangesPending) {
        primeSnappingContextSnapshots();
    }
    if (m_overlayService) {
        m_overlayService->hideDisabledAndRefresh();
    }
    qCInfo(lcDaemon) << "Virtual desktops renumbered:" << remap.oldCount() << "->" << remap.newCount()
                     << "desktops; moved the rules, the session layout switches, the allowed desktops of the layouts, "
                        "every engine's per-desktop state and the window records";
}

void EngineRuntime::onDesktopCountChanged(int newCount)
{
    // Prune stale engine state and remembered orders for desktop numbers past
    // newCount.
    //
    // NOTE: KDE Plasma renumbers desktops when one in the middle is removed
    // (removing desktop 2 of 4 shifts 3→2 and 4→3), and this handler cannot
    // tell that happened: after a mid-list removal every surviving number is
    // still within newCount. onDesktopsRenumbered is where that case is
    // handled: it has the old-to-new map and re-keys the rules, the engines'
    // per-desktop state and m_lastEngineOrders. What is left for this handler
    // is the genuine out-of-range case.
    //
    // The rules naming a desktop past the count stay. A count says nothing
    // about which desktop went, and a desktop past the count is absent, not
    // removed: its rules apply again when the count grows. The engines'
    // state below is run-time state and goes.
    //
    // A live preview must unwind BEFORE the prunes: autotile's cancel
    // resolves its state via a create-if-missing lookup, so a cancel arriving
    // AFTER the prune would resurrect a state for the deleted desktop (the two
    // context-switch handlers carry the same ordering).
    if (m_dragResolver) {
        m_dragResolver->cancelDragInsertPreviews();
    }

    // Desktop numbers are 1-based. Any state with desktop > newCount is
    // stale. desktopsWithActiveState() returns the desktops currently holding
    // state, parked contexts, grants, carries and owed float-backs included;
    // filter for anything past the new count and prune, avoiding the
    // arbitrary upper bound of the old newCount+20 sweep. All THREE engines
    // carry their own stores, so prune each.
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        const QSet<int> active = engine->desktopsWithActiveState();
        for (int d : active) {
            if (d > newCount) {
                engine->pruneStatesForDesktop(d);
            }
        }
    }
    // Prune fallback assignment maps
    pruneContextMapsForDesktop(newCount);
    if (m_reclaimLayoutChangesPending) {
        reclaimWaitingZonesForLayoutChanges();
    }
    if (!m_reclaimLayoutChangesPending) {
        primeSnappingContextSnapshots();
    }

    // No diffActiveAssignments() here, deliberately. The published
    // active-layout map is keyed by screen and resolved against each screen's
    // own current desktop, and every screen whose desktop number this removal
    // actually moved is announced through screenDesktopChanged instead:
    // VirtualDesktopManager clamps the out-of-range entries
    // (clampScreenDesktopsToCount) BEFORE it emits desktopCountChanged, so
    // their per-screen handler has already re-diffed by the time we run. A
    // mid-list removal that renumbers a still-in-range screen (desktop 3
    // becomes 2) is moved by VirtualDesktopManager itself through the map,
    // silently, and onDesktopsRenumbered does the re-diff the silence would
    // otherwise cost. pruneContextMapsForDesktop touches only
    // m_lastEngineOrders and m_snappingLayoutByContext, which no resolution
    // reads.
}

void EngineRuntime::onActivitiesChanged()
{
    if (!m_activityManager) {
        return;
    }
    const QStringList activities = m_activityManager->activities();
    // Empty is the activity service going away: KDE always has one (F423).
    if (activities.isEmpty()) {
        return;
    }
    const QSet<QString> validSet(activities.begin(), activities.end());

    // The rules pinned to an activity that is not in the list stay. The
    // activity can be absent only for now (another session, an activity
    // service that reports late), and its rules apply again when it is back.

    // Same cancel-before-prune ordering as desktopCountChanged: an
    // after-the-fact cancel would re-create state for a removed activity
    // through autotile's create-if-missing lookup.
    if (m_dragResolver) {
        m_dragResolver->cancelDragInsertPreviews();
    }

    // All three engines carry their own per-(screen,desktop,activity) stores,
    // so prune removed activities from each.
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        engine->pruneStatesForActivities(activities);
    }
    // After the engines, whose teardown records the windows.
    if (PhosphorPlacement::WindowTrackingService* const service =
            m_windowTracker ? m_windowTracker->service() : nullptr;
        service && !activities.isEmpty()) {
        service->forgetUserFloatsOfOtherActivities(activities);
    }
    pruneContextMapsForActivities(validSet);
    if (m_reclaimLayoutChangesPending) {
        reclaimWaitingZonesForLayoutChanges();
    }
    if (!m_reclaimLayoutChangesPending) {
        primeSnappingContextSnapshots();
    }
}

void EngineRuntime::reconcileDesktopsAtStartup()
{
    // The desktop manager's first snapshot went out from init(), before any
    // handler above was connected, so nothing ran the desktop and activity
    // sweeps for what changed while the daemon was down (F809).
    //
    // Desktops removed, added or moved meanwhile: the desktop manager diffs
    // the list the last session saw against the live one and sends the map
    // through desktopsRenumbered, like a live change. At once when the first
    // snapshot is in, else against the first one that lands. An empty list
    // (the first start that keeps one) does nothing.
    //
    // A failed first read leaves no list until a later refresh, and the
    // effect's window batch can arrive first: windows are then placed under
    // the live numbering before the map exists. The renumber that list brings
    // moves only what was restored and not seen live since (F1045), so the
    // stamp of the newest restored placement record and the rules as they
    // stand are taken here, before any window opens or rule is written. The
    // desktopsChanged handler drops both when the late list renumbers nothing.
    const QStringList liveIds = m_virtualDesktopManager->desktopIds();
    bool renumbered = false;
    m_lateStartupRenumberUpTo.reset();
    m_lateStartupRules.clear();
    m_lateStartupAllowedDesktops.clear();
    if (m_windowTracker) {
        const QStringList knownIds = m_windowTracker->knownDesktopIds();
        if (liveIds.isEmpty() && !knownIds.isEmpty()) {
            const PhosphorPlacement::WindowTrackingService* service = m_windowTracker->service();
            m_lateStartupRenumberUpTo = service ? service->placementStore().sequence() : 0;
            m_lateStartupRules = m_ruleStore ? m_ruleStore->ruleSet().rules() : QList<PhosphorRules::Rule>();
            if (m_layoutManager) {
                const QVector<PhosphorZones::Layout*> layouts = m_layoutManager->layouts();
                for (const PhosphorZones::Layout* layout : layouts) {
                    if (layout && !layout->allowedDesktops().isEmpty()) {
                        m_lateStartupAllowedDesktops.insert(layout->id(), layout->allowedDesktops());
                    }
                }
            }
        }
        renumbered = !liveIds.isEmpty() && !knownIds.isEmpty()
            && !PhosphorEngine::DesktopRemap::fromIds(knownIds, liveIds).isIdentity();
        m_virtualDesktopManager->setBaselineDesktopIds(knownIds);
    }
    // The count sweep only once the snapshot is in: a failed first read
    // leaves no ids and a fallback count of 1.
    if (!liveIds.isEmpty()) {
        // A desktop past the count with no list to say which one went: the
        // count handler drops its engine state and keeps its rules.
        onDesktopCountChanged(m_virtualDesktopManager->desktopCount());
        // Remembered for the next start. The first snapshot's desktopsChanged
        // went out before connectDesktopActivity's connection that keeps it
        // current from here on.
        if (m_windowTracker) {
            m_windowTracker->setKnownDesktopIds(liveIds);
            // The renumber above saved the rules and the layouts. The ids, the
            // moved records and the strips go to disk with them
            // (onDesktopsRenumbered).
            if (renumbered) {
                m_windowTracker->saveStateNow();
            }
        }
    }
    if (m_activityManager && m_activityManager->isAvailable()) {
        onActivitiesChanged();
    }
}

void EngineRuntime::pruneContextMapsForDesktop(int maxDesktop)
{
    auto it = m_lastEngineOrders.begin();
    while (it != m_lastEngineOrders.end()) {
        if (it.key().desktop > maxDesktop) {
            it = m_lastEngineOrders.erase(it);
        } else {
            ++it;
        }
    }
    auto snapIt = m_snappingLayoutByContext.begin();
    while (snapIt != m_snappingLayoutByContext.end()) {
        if (snapIt.key().desktop > maxDesktop) {
            snapIt = m_snappingLayoutByContext.erase(snapIt);
        } else {
            ++snapIt;
        }
    }
}

void EngineRuntime::pruneContextMapsForActivities(const QSet<QString>& validActivities)
{
    auto it = m_lastEngineOrders.begin();
    while (it != m_lastEngineOrders.end()) {
        if (!it.key().activity.isEmpty() && !validActivities.contains(it.key().activity)) {
            it = m_lastEngineOrders.erase(it);
        } else {
            ++it;
        }
    }
    auto snapIt = m_snappingLayoutByContext.begin();
    while (snapIt != m_snappingLayoutByContext.end()) {
        if (!snapIt.key().activity.isEmpty() && !validActivities.contains(snapIt.key().activity)) {
            snapIt = m_snappingLayoutByContext.erase(snapIt);
        } else {
            ++snapIt;
        }
    }
}

} // namespace PhosphorEngineRuntime
