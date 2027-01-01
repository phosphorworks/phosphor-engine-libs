// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ═══════════════════════════════════════════════════════════════════════════════
// Daemon — tiling-family windowsReleased handling
//
// Split out of autotile.cpp, which holds the screen-set recompute and the
// autotile order/restore capture. This is the return leg: what happens to a
// window when a tiling-family engine gives it up.
// ═══════════════════════════════════════════════════════════════════════════════

#include "floatmarker_p.h"

#include <PhosphorEngineRuntime/EngineRuntime.h>

#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/WindowTracker.h>

#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorEngine/ScrollEngineBase.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>

#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <QRect>
#include <QScopeGuard>
#include <QScopedValueRollback>
#include <QSet>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <array>
#include <optional>
#include <tuple>
#include <utility>

namespace PhosphorEngineRuntime {

// Shared windowsReleased handler for BOTH tiling-family engines: a screen
// flipping back to SNAPPING restores each window's snap float bit and
// snapped-zone geometry from its placement record, regardless of which
// engine released it. The releasing engine's own mode-specific float
// markers are cleared through the interface. Windows whose released screen
// re-resolves to the OTHER tiling mode are skipped — they are being adopted
// by that engine in the same synchronous pass, not returning to snapping.
void EngineRuntime::handleEngineWindowsReleased(PhosphorEngine::IPlacementEngine* releasingEngine,
                                                const QStringList& windowIds, const QSet<QString>& releasedScreenIds)
{
    if (!releasingEngine) {
        return;
    }
    const QString releasingModeId = releasingEngine->modeId();
    const QString fallbackModeId = m_modeRegistry ? m_modeRegistry->fallbackModeId() : QString();

    if (m_windowTracker && m_windowTracker->service()) {
        PhosphorPlacement::WindowTrackingService* wts = m_windowTracker->service();
        const int releasedDesktop = m_releasedContext ? m_releasedContext->desktop : 0;
        const bool outOfView =
            m_releasedContext && releasedDesktop != currentDesktopForScreen(m_releasedContext->screenId);
        const QStringList floatsLeft = engineFloats(*releasingEngine);
        const QStringList screensNow = m_screenManager ? m_screenManager->effectiveScreenIds() : QStringList();
        const auto goesToANewScreenThatTiles = [&](const QString& windowId, const QString& releasedOn) {
            if (releasedOn.isEmpty() || screensNow.contains(releasedOn)) {
                return false;
            }
            const auto tiles = [&](const QString& screenId) {
                const QString nextMode =
                    runningModeIdForContext(screenId, currentDesktopForScreen(screenId), currentActivity());
                return PhosphorIdentity::VirtualScreenId::samePhysical(screenId, releasedOn) && !nextMode.isEmpty()
                    && nextMode != fallbackModeId;
            };
            const QRect frame = m_windowTracker->frameGeometry(windowId);
            const QString under = frame.isValid() ? m_screenManager->effectiveScreenAt(frame.center()) : QString();
            return PhosphorIdentity::VirtualScreenId::samePhysical(under, releasedOn)
                ? tiles(under)
                : std::ranges::any_of(screensNow, tiles);
        };
        // The screen that snaps now where the window is, when a split or its end replaced @p releasedOn.
        const auto screenNowFor = [&](const QString& windowId, const QString& releasedOn) {
            if (!m_screenManager || releasedOn.isEmpty() || screensNow.contains(releasedOn)) {
                return releasedOn;
            }
            const auto isOnMonitor = [&releasedOn](const QString& screenId) {
                return PhosphorIdentity::VirtualScreenId::samePhysical(screenId, releasedOn);
            };
            const QRect frame = m_windowTracker->frameGeometry(windowId);
            const QString under = frame.isValid() ? m_screenManager->effectiveScreenAt(frame.center()) : QString();
            const auto first = std::ranges::find_if(screensNow, isOnMonitor);
            return isOnMonitor(under) ? under : first != screensNow.cend() ? *first : releasedOn;
        };
        // When a split or unsplit replaced a screen in releasedScreenIds on the
        // same physical monitor, find the dead screen in releasedScreenIds that
        // @p screenId replaced. Returns empty when @p screenId is not a live
        // replacement for a dead released screen.
        const auto replacedDeadScreenFor = [&](const QString& screenId) -> QString {
            if (screenId.isEmpty() || !screensNow.contains(screenId)) {
                return {};
            }
            QString matched;
            for (const QString& r : releasedScreenIds) {
                if (!screensNow.contains(r) && PhosphorIdentity::VirtualScreenId::samePhysical(screenId, r)) {
                    if (matched.isEmpty() || r < matched) {
                        matched = r;
                    }
                }
            }
            return matched;
        };
        QHash<PhosphorEngine::PlacementStateKey, QSet<QUuid>> taken;
        for (const QString& windowId : windowIds) {
            // A window parked off an output that went away is not handed back
            // to snapping: it floats where KWin put it, and its parked context
            // answers the output's return. Restoring the record's snap float
            // bit, zone or free rect would revive the dead output's state on
            // the monitor it was moved to (F618).
            if (releasingEngine->hasParked(windowId, QString())) {
                clearFloatMarker(*releasingEngine, floatsLeft, windowId);
                continue;
            }
            // Only process windows whose current WTS screen is one of the
            // screens being released. A window that moved to a different
            // screen (e.g., dragged from autotile VS to snap VS and resnapped)
            // is no longer on the releasing screen — its state on the current
            // screen must not be disturbed.
            //
            // On a split or unsplit, virtual-screen migration already rewrote
            // SnapState's screen assignment from the dead screen to its live
            // replacement on the same physical monitor. A window snapped to
            // surviving zones there still skips (resnapForVirtualScreenReconfigure
            // places it), while a SnapState-resident float has no surviving
            // zones and must proceed to restore its float geometry.
            const QString windowScreen = wts->screenForWindow(windowId);
            const QString replacedDead = !windowScreen.isEmpty() && !releasedScreenIds.contains(windowScreen)
                ? replacedDeadScreenFor(windowScreen)
                : QString();
            const bool isMigratedSnapFloat = !replacedDead.isEmpty() && wts->zonesForWindow(windowId).isEmpty();
            if (!windowScreen.isEmpty() && !releasedScreenIds.contains(windowScreen) && !isMigratedSnapFloat) {
                // Window is on a different screen — do NOT touch its state.
                // It may be on another autotile screen (flag still valid, and
                // floatsLeft has it) or a snap screen. A split gives a window
                // that snapping has its new screen before this.
                const bool wasFloat = releasingEngine->isModeSpecificFloated(windowId);
                clearFloatMarker(*releasingEngine, floatsLeft, windowId);
                if (wasFloat && !wts->isWindowFloating(windowId)) {
                    m_windowTracker->relayWindowFloatingChanged(windowId, false, windowScreen);
                }
                qCDebug(lcDaemon) << "windowsReleased: skipping" << windowId << "on screen" << windowScreen
                                  << "(not in released set)";
                continue;
            }
            if (!snapEngine())
                continue;
            const auto known = wts->placementStore().peekExact(windowId);
            QString releasedOn = !replacedDead.isEmpty()
                ? replacedDead
                : (windowScreen.isEmpty() && known ? known->screenId : windowScreen);
            if (!releasedOn.isEmpty() && !releasedScreenIds.contains(releasedOn)) {
                if (const QString dead = replacedDeadScreenFor(releasedOn); !dead.isEmpty()) {
                    releasedOn = dead;
                }
            }
            bool otherEngineClaims = false;
            if (!releasedOn.isEmpty()) {
                if (m_updateEngineScreensInProgress) {
                    for (auto it = m_derivedScreensByModeId.constBegin(); it != m_derivedScreensByModeId.constEnd();
                         ++it) {
                        if (it.key() != releasingModeId && it.value().contains(releasedOn)) {
                            otherEngineClaims = true;
                            break;
                        }
                    }
                } else {
                    for (const PhosphorEngine::PlacementEngineBase* eng : nonFallbackEngines()) {
                        if (eng != releasingEngine && eng->isActiveOnScreen(releasedOn)) {
                            otherEngineClaims = true;
                            break;
                        }
                    }
                }
            }
            const bool headedToOtherEngine = [&]() {
                if (m_releasedContext) {
                    const QString nextMode =
                        runningModeIdForContext(m_releasedContext->screenId, releasedDesktop, currentActivity());
                    return !nextMode.isEmpty() && nextMode != fallbackModeId && nextMode != releasingModeId;
                }
                return !releasedOn.isEmpty() && otherEngineClaims;
            }();
            const bool isOfASplit = goesToANewScreenThatTiles(windowId, releasedOn);
            if (headedToOtherEngine || isOfASplit) {
                const bool endsFloat = isOfASplit && !outOfView && releasingEngine->isModeSpecificFloated(windowId);
                clearFloatMarker(*releasingEngine, floatsLeft, windowId);
                bool floatedByOther = false;
                for (const PhosphorEngine::PlacementEngineBase* other : nonFallbackEngines()) {
                    if (other != releasingEngine && other->isModeSpecificFloated(windowId)) {
                        floatedByOther = true;
                        break;
                    }
                }
                if (endsFloat && !floatedByOther) {
                    m_windowTracker->relayWindowFloatingChanged(windowId, false, releasedOn);
                }
                qCDebug(lcDaemon) << "windowsReleased: skipping" << windowId
                                  << "- another tiling engine or screen takes it";
                continue;
            }
            // The released desktop is out of view. A window that is also on
            // the desktop in view keeps its place there.
            if (outOfView && wts->isOnDesktop(windowId, currentDesktopForScreen(m_releasedContext->screenId))) {
                clearFloatMarker(*releasingEngine, floatsLeft, windowId);
                continue;
            }
            // Clear autotile-originated floats (they don't persist into snap mode)
            // The marker is that of the window. When the window still floats on
            // another desktop, the record that the release wrote tells how it
            // was on this one.
            bool wasAutotileFloated = releasingEngine->isModeSpecificFloated(windowId);
            if (wasAutotileFloated && floatsLeft.contains(windowId)) {
                const auto released = wts->placementStore().peekExact(windowId);
                wasAutotileFloated = released
                    && released->slotFor(releasingEngine->engineId()).state
                        == PhosphorEngine::WindowPlacement::stateFloating();
            }
            // Snapping can hold the window on other desktops only. A write that names no desktop goes to one of those.
            auto* const snap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine());
            const QString replacementScreen = screenNowFor(windowId, releasedOn);
            const PhosphorEngine::DesktopContext restored{
                releasedDesktop > 0 ? releasedDesktop : currentDesktopForScreen(replacementScreen), currentActivity()};
            const PhosphorEngine::PlacementStateKey restoredKey{replacementScreen, restored.desktop, restored.activity};
            const bool isHeldBeside = snap && snap->holdsOnlyBeside(windowId, restoredKey);
            const int restoreOn = isHeldBeside ? restored.desktop : releasedDesktop;
            // A screen released into the tiling opt-out ("autotile:none") runs
            // no engine, and no float is owned there (user decision
            // autotile_none_float_owner): the snap float the record and snap's
            // stores kept from before the screen tiled goes, not restored.
            const bool optOut = WindowTrackingInternal::isOptOutContext(*m_windowTracker, replacementScreen,
                                                                        releasedDesktop, currentActivity());
            // The same as for a parked window above, when another engine has the place on the monitor that is away. A
            // tile or a column does not stay where it is.
            if (!optOut && wasAutotileFloated && known && !known->waiting.isEmpty()) {
                clearFloatMarker(*releasingEngine, floatsLeft, windowId);
                continue;
            }
            // Without a membership here, a question for the zone gets that of the other context.
            if (snap && known && !m_releasedContext
                && (isHeldBeside || known->slotFor(snap->engineId()).placeIn(restored))) {
                const auto* const here = static_cast<const PhosphorSnapEngine::SnapState*>(
                    std::as_const(*snap).stateForContext(replacementScreen, restored.desktop, restored.activity));
                if (!here || !snap->holdsWindowInState(windowId, here)) {
                    m_screensToAdoptOn.insert(replacementScreen);
                }
            }
            if (wasAutotileFloated && !m_releasedContext && !isHeldBeside) {
                m_windowTracker->syncWindowFloating(windowId, false);
            } else if (wasAutotileFloated) {
                // Only told: the entry below, or the zone that the window gets, writes the state of the desktop.
                m_windowTracker->relayWindowFloatingChanged(
                    windowId, false, m_releasedContext ? m_releasedContext->screenId : releasedOn);
            }
            clearFloatMarker(*releasingEngine, floatsLeft, windowId);
            // Restore the snap-mode float from the SINGLE source of truth — the
            // window's placement record (its snap slot), captured when the screen
            // last left snapping. No parallel saved-float set. Float state is set
            // immediately; geometry restore is deferred to the batched resnap
            // signal to avoid individual D-Bus signals queuing behind the resnap.
            // Exact record only: this is a LIVE mid-session window (uuids stable),
            // so a same-app sibling's record must not float/zone-restore it.
            const auto rec = wts->placementStore().peekExact(windowId);
            // The end of the float above can have ended snapping's own float in the record, so the slot is that from
            // before.
            const PhosphorEngine::EngineSlot snapSlot =
                rec && known ? known->snapSlotIn(restored) : PhosphorEngine::EngineSlot{};
            if (optOut) {
                WindowTrackingInternal::dropOptOutFloat(*m_windowTracker, windowId, replacementScreen);
            }
            // A strip window lands on screen there: nothing adopts it, and the
            // drain below holds every restore an opt-out screen would get. It
            // goes back to the pre-scroll free spot a free or floating window
            // had, as on a return to snapping, else onto the screen at its size.
            if (optOut && releasingModeId == PhosphorLayout::ModeId::Scrolling) {
                const bool hadFreeSpot = rec && snapSlot.state != PhosphorEngine::WindowPlacement::stateSnapped();
                WindowTrackingInternal::placeReleasedOnOptOut(*m_windowTracker, windowId, replacementScreen,
                                                              hadFreeSpot ? rec->freeGeometryFor(replacementScreen)
                                                                          : QRect());
                continue;
            }
            const bool wasMinimized =
                wts->windowRegistry() && wts->windowRegistry()->minimizedState(windowId).value_or(false);
            // Outside a recompute the context ends. A window that floated on this desktop in autotile, also past the
            // tile limit, is already where the user has it.
            const bool leavesTile = m_updateEngineScreensInProgress && !m_floatsBeforeRelease.contains(windowId)
                && (!known
                    || known->slotFor(releasingEngine->engineId()).state
                        != PhosphorEngine::WindowPlacement::stateFloating());
            bool isPlacedAsNew = false;
            if (!optOut && snap && m_updateEngineScreensInProgress && (!known || known->isNewToSnapping(restored))) {
                const PhosphorEngine::PlacementStateKey newKey{replacementScreen, restored.desktop, restored.activity};
                const std::optional<PhosphorEngine::SnapResult> found = snap->calculateSnapForNewcomer(
                    windowId, newKey, taken.value(newKey), m_zonesBeforeTileOrder.has_value());
                isPlacedAsNew = found && leavesTile;
                if (const auto place = found.value_or(PhosphorEngine::SnapResult::noSnap()); place.shouldSnap) {
                    qCInfo(lcDaemon) << "windowsReleased:" << windowId << "is new to snapping, zones=" << place.zoneIds;
                    ZoneAssignmentEntry entry;
                    entry.windowId = windowId;
                    entry.targetZoneId = place.zoneId;
                    entry.targetZoneIds = place.zoneIds;
                    entry.targetGeometry = place.geometry;
                    entry.targetScreenId = newKey.screenId;
                    entry.virtualDesktop = restoreOn;
                    // The user did not snap it, so its zone is not the last used one. No other entry of the batch is a
                    // restatement at this time. A recompute sends it with the floats.
                    entry.restatement = true;
                    m_pendingSnapFloatRestores.append(entry);
                    for (const QString& zone : place.zoneIds) {
                        taken[newKey].insert(QUuid::fromString(zone));
                    }
                    if (m_zonesBeforeTileOrder) {
                        m_zonesBeforeTileOrder->append(place.zoneIds);
                    }
                    continue;
                }
            }
            // At a switch of the desktop the client places the tiles of the monitor (applyDesktopSwitch).
            const bool isModeChange = leavesTile && m_screensWithSameContext.contains(releasedOn);
            const bool snapFloat = !optOut && snapSlot.state == PhosphorEngine::WindowPlacement::stateFloating();
            // A window SNAPPED in snapping mode, then floated in autotile, keeps its
            // snap-engine state — float is PER ENGINE. Such a window is excluded from
            // the captured autotile tile order (floated windows aren't ordered), so the
            // order-driven resnap and buildAutotileRestoreEntries never see it; without
            // this branch it falls through every restore path and keeps its autotile-
            // float geometry on return to snapping (the "still floated" bug). Gated on
            // wasAutotileFloated so order-driven (tiled, non-floated) windows — which the
            // order-resnap path already handles — are not double-snapped here.
            //
            // A MINIMIZED window qualifies too: its tiling representation is a
            // suspension float that never sets the mode-specific marker, so a
            // snap-SNAPPED window that was tiled and then minimized would
            // otherwise take no restore branch at all and unminimize at a stale
            // rect before anything resnaps it.
            const bool snapSnapped = (wasAutotileFloated || wasMinimized)
                && snapSlot.state == PhosphorEngine::WindowPlacement::stateSnapped() && !snapSlot.zoneIds.isEmpty();
            auto resolveRestoreTargetScreen = [&]() -> QString {
                const QString screen = !replacedDead.isEmpty() ? QString() : wts->screenForWindow(windowId);
                const QString restoreScreen =
                    screen.isEmpty() ? (!rec->screenId.isEmpty() ? rec->screenId : releasedOn) : screen;
                return screenNowFor(windowId, restoreScreen);
            };
            if (snapFloat) {
                qCInfo(lcDaemon) << "windowsReleased: restoring snap-float for" << windowId;
                const QString targetScreen = resolveRestoreTargetScreen();
                // Per-screen rect only. anyFreeGeometry() would return a rect
                // remembered for a DIFFERENT monitor and teleport the window
                // there on multi-monitor; with no rect for this screen the
                // window simply stays where it is.
                QRect g = rec->freeGeometryFor(targetScreen);
                // A prune-origin release (monitor unplug) of a window the park
                // above did not catch resolves the free geometry against the
                // screen that just went away, so the rect can sit entirely on
                // a dead output. Restoring it would push the window off every
                // live screen; the compositor has already relocated it
                // somewhere visible, so let that stand.
                if (g.isValid() && !intersectsAnyLiveScreen(g)) {
                    qCInfo(lcDaemon) << "windowsReleased: dropping snap-float restore for" << windowId << "geo=" << g
                                     << "— target intersects no live screen";
                    g = QRect();
                }
                // intersectsAnyLiveScreen is NOT a screen-agreement check and
                // must not be read as one: it asks whether the rect is on ANY
                // live output, and a mis-keyed rect is — the wrong one. It
                // therefore fails open for exactly the case that matters here.
                // The key here is the LIVE screenForWindow, falling back to
                // the record's own screen only when that is empty, so it can
                // genuinely select another monitor's entry when the window has
                // moved. The ZoneAssignmentEntry below would then carry a
                // targetGeometry on one screen while targetScreenId names
                // another, which is what the explicit check exists to stop.
                if (g.isValid() && m_windowTracker && m_windowTracker->service()
                    && !m_windowTracker->service()->geometryBelongsToScreen(g, targetScreen)) {
                    qCInfo(lcDaemon) << "windowsReleased: dropping snap-float restore for" << windowId << "geo=" << g
                                     << "— does not lie on" << targetScreen;
                    g = QRect();
                }
                if (g.isValid()) {
                    ZoneAssignmentEntry entry;
                    entry.windowId = windowId;
                    entry.targetZoneId = RestoreSentinel;
                    entry.targetGeometry = g;
                    // The drain gate (emitPendingSnapFloatRestoresForResnapBuffer's
                    // snapOwnsEntryScreen) holds entries whose screen resolves to a
                    // tiling-family mode — but an unscreened entry takes its
                    // permissive path unconditionally. Without this stamp every
                    // float entry was unscreened, so the hold never bit and the
                    // restore replayed into the live strip/grid (dolphin popping
                    // to its float rect mid-flip into scrolling).
                    entry.targetScreenId = targetScreen;
                    entry.virtualDesktop = restoreOn;
                    m_pendingSnapFloatRestores.append(entry);
                }
                // For a context that is released by itself the entry sets the float, on its desktop. Without an entry
                // the float is set here, or by layOutEnteredActivity(), because the engine that still runs the screen
                // can tell after this that the window does not float.
                if (!m_releasedContext || (outOfView && !g.isValid())) {
                    if (isHeldBeside) {
                        // The membership pass gives the window its recorded float on this desktop.
                        m_windowTracker->relayWindowFloatingChanged(windowId, true, replacementScreen);
                    } else {
                        m_windowTracker->syncWindowFloating(windowId, true);
                        // The end of the float above can have ended the choice of the user in the record.
                        if (snap && known->slotFor(snap->engineId()).isSnapFloatOfUser(restored)) {
                            snap->setUserFloat(windowId, true);
                        }
                    }
                } else if (!g.isValid()) {
                    m_enteredFloats.append(windowId);
                }
            } else if (snapSnapped) {
                const QString targetScreen = resolveRestoreTargetScreen();
                // The remembered zone has to sit in the layout the returning
                // context runs NOW: the layout may have been switched while
                // the screen was tiling, and resolveZoneGeometry answers for
                // whichever layout holds the id (discussion #1104). A stale
                // zone leaves the window to the buffer resnap / free path.
                const int restoreDesktop = snapSlot.placeIn(restored) ? restored.desktop
                    : rec->virtualDesktop > 0                         ? rec->virtualDesktop
                                              : m_layoutManager->currentVirtualDesktopForScreen(targetScreen);
                const bool layoutHoldsZones = PhosphorZones::LayoutUtils::contextLayoutHoldsZones(
                    m_layoutManager.get(), targetScreen, restoreDesktop, currentActivity(), snapSlot.zoneIds);
                const QRect geo = layoutHoldsZones ? wts->resolveZoneGeometry(snapSlot.zoneIds, targetScreen) : QRect();
                if (!layoutHoldsZones) {
                    qCInfo(lcDaemon) << "windowsReleased: not restoring snap-zone for" << windowId
                                     << "zones=" << snapSlot.zoneIds << "— not in the layout desktop" << restoreDesktop
                                     << "of" << targetScreen << "runs";
                } else if (geo.isValid()) {
                    qCInfo(lcDaemon) << "windowsReleased: restoring snap-zone for" << windowId
                                     << "zones=" << snapSlot.zoneIds << "screen=" << targetScreen;
                    // Float is already cleared above for autotile-floated windows; this
                    // window returns to its snapped state, not floating. Multiple windows
                    // may legitimately share a zone, so no cross-window zone dedup here.
                    ZoneAssignmentEntry entry;
                    entry.windowId = windowId;
                    entry.targetZoneId = snapSlot.zoneIds.first();
                    entry.targetZoneIds = snapSlot.zoneIds;
                    entry.targetGeometry = geo;
                    entry.targetScreenId = targetScreen;
                    // The durable record knows which desktop this snap
                    // belongs to; carry it so the batch commit doesn't
                    // re-stamp the window onto the current desktop.
                    entry.virtualDesktop = snapSlot.placeIn(restored) ? restored.desktop : rec->virtualDesktop;
                    m_pendingSnapFloatRestores.append(entry);
                } else {
                    qCWarning(lcDaemon) << "windowsReleased: snap-zone restore for" << windowId
                                        << "failed — zone geometry unresolved for" << snapSlot.zoneIds;
                }
            } else if (!optOut
                       && (releasingModeId == PhosphorLayout::ModeId::Scrolling || m_releasedContext || isPlacedAsNew
                           || isModeChange)
                       && rec && snapSlot.state != PhosphorEngine::WindowPlacement::stateSnapped()) {
                // A tile or a column with NO snap state to return to: it was
                // free (never zone-snapped, never explicitly floated) when the
                // screen entered tiling, or snapping never had it. So neither
                // the snap-float branch nor the buffer resnap will place it.
                // Without this it keeps its tile, and a strip rect can sit
                // entirely off the viewport (the strip extends past the
                // screen). Restore the recorded free geometry. A mode toggle
                // reads the same source in buildAutotileRestoreEntries, which
                // leaves a window alone that has its position from here. A
                // window that floated in autotile is where the user has it.
                const QString targetScreen = resolveRestoreTargetScreen();
                QRect g = rec->freeGeometryFor(targetScreen);
                // Same dead-output guard as the snap-float branch: a rect on no
                // live screen would push the window off every output.
                if (g.isValid() && !intersectsAnyLiveScreen(g)) {
                    qCInfo(lcDaemon) << "windowsReleased: dropping free-geometry restore for" << windowId << "geo=" << g
                                     << "— target intersects no live screen";
                    g = QRect();
                }
                // Same screen check as the snap-float branch: a rect of another monitor would take the window there.
                if (g.isValid() && !wts->geometryBelongsToScreen(g, targetScreen)) {
                    qCInfo(lcDaemon) << "windowsReleased: dropping free-geometry restore for" << windowId << "geo=" << g
                                     << "— does not lie on" << targetScreen;
                    g = QRect();
                }
                if (g.isValid()) {
                    qCInfo(lcDaemon) << "windowsReleased: restoring free geometry for" << windowId << "geo=" << g
                                     << "screen=" << targetScreen;
                    ZoneAssignmentEntry entry;
                    entry.windowId = windowId;
                    entry.targetZoneId = RestoreSentinel;
                    entry.targetGeometry = g;
                    // Drain-gate stamp — see the snap-float branch above.
                    entry.targetScreenId = targetScreen;
                    entry.virtualDesktop = restoreOn;
                    m_pendingSnapFloatRestores.append(entry);
                }
            } else {
                qCDebug(lcDaemon) << "windowsReleased: no snap-float to restore for" << windowId
                                  << "wasAutotileFloated:" << wasAutotileFloated;
            }
        }
    }
    // Prune-origin releases (screenRemoved, desktop/activity prunes) run
    // OUTSIDE updateEngineScreens, so its tail drain never sees the batch
    // this handler just appended; nothing else on those paths consumes it
    // either, and a stale batch would be wiped by the next recompute's
    // clear (losing the restore) or replayed by a later unrelated
    // consumer. Mid-recompute (latch held) the tail drain owns it.
    //
    // This is the FULL drain (preserveZoneEntries defaults to false), and
    // the snap-ZONE half is best-effort by design, not by oversight: no
    // prune-origin path has a zone re-claim consumer (screenRemoved's zones
    // reference an output that no longer exists, and desktop/activity
    // prunes have no resnap of their own), so the zone entries are handed
    // to an in-flight resnapToNewLayout if one happens to be running and
    // dropped otherwise. Preserving them instead would leave a batch keyed
    // to a dead context for an unrelated later consumer to replay.
    if (!m_updateEngineScreensInProgress) {
        emitPendingSnapFloatRestoresForResnapBuffer();
    }
}

QList<PhosphorEngine::PlacementStateKey> EngineRuntime::releaseOldTiles(TilesOf which)
{
    QList<PhosphorEngine::PlacementStateKey> released;
    if (!m_screenManager || !m_layoutManager) {
        return released;
    }
    // An engine tells of the change at once, and a new count of tiles runs
    // updateEngineScreens(), which drops the restores that the caller of this
    // function takes. The latch makes that pass wait.
    const QScopedValueRollback holdRecompute(m_updateEngineScreensInProgress, true);
    const QString activity = currentActivity();
    const QStringList screenIds = m_screenManager->effectiveScreenIds();
    const QList<PhosphorEngine::PlacementEngineBase*> engines = nonFallbackEngines();
    for (PhosphorEngine::PlacementEngineBase* const engine : engines) {
        if (!engine) {
            continue;
        }
        const QString ownModeId = engine->modeId();
        const QSet<int> desktops = engine->desktopsWithActiveState();
        for (const QString& screenId : screenIds) {
            for (const int desktop : desktops) {
                const bool shown = desktop == currentDesktopForScreen(screenId);
                if (shown != (which == TilesOf::EnteredActivity) || (shown && engine->isActiveOnScreen(screenId))
                    || !engine->stateForContext(screenId, desktop, activity)
                    || runningModeIdForContext(screenId, desktop, activity) == ownModeId) {
                    continue;
                }
                const PhosphorEngine::PlacementStateKey key{screenId, desktop, activity};
                m_releasedContext = key;
                const auto forget = qScopeGuard([this] {
                    m_releasedContext.reset();
                });
                const QStringList order = engine->managedWindowOrder(key);
                const bool counted = m_releasedTiledCounts.contains(key);
                if (const std::optional<int> count = tiledWindowCountForContext(screenId, desktop, activity)) {
                    m_releasedTiledCounts.insert(key, *count);
                }
                engine->releaseHiddenContext(key);
                if (engine->stateForContext(screenId, desktop, activity)) {
                    if (!counted) {
                        m_releasedTiledCounts.remove(key);
                    }
                    continue;
                }
                const bool runsHere =
                    m_layoutManager->assignmentEntryForScreen(screenId, desktop, activity).effectiveModeId()
                    == ownModeId;
                if (!released.contains(key)
                    || (!order.isEmpty() && (runsHere || m_lastEngineOrders.value(key).isEmpty()))) {
                    m_lastEngineOrders.insert(key, order);
                }
                if (!released.contains(key)) {
                    released.append(key);
                }
            }
        }
    }
    std::sort(released.begin(), released.end(), [](const auto& a, const auto& b) {
        return std::tie(a.desktop, a.screenId) < std::tie(b.desktop, b.screenId);
    });
    return released;
}

QSet<QString> EngineRuntime::layOutScreensAfterTiling(const QSet<QString>& leftTiling,
                                                      const QList<PhosphorEngine::PlacementStateKey>& leftHidden,
                                                      const QHash<QString, QRect>* stated)
{
    using Mode = PhosphorZones::AssignmentEntry::Mode;
    if (!m_snapService || !m_layoutManager || (leftTiling.isEmpty() && leftHidden.isEmpty())) {
        return {};
    }
    const QSet<QString> laidOut = m_snapService->layOutAfterTiling(
        leftTiling, PhosphorZones::LayoutUtils::buildGlobalZonePositionMap(m_layoutManager->layouts()),
        [this](const QString& screenId, int desktop) -> const PhosphorZones::Layout* {
            const int laidOutDesktop = desktop > 0 ? desktop : currentDesktopForScreen(screenId);
            // Snapping can be off for one desktop out of view.
            const bool isDisabled = m_contextResolver
                && m_contextResolver->isDisabled(
                    PhosphorContext::ContextHandle{screenId, laidOutDesktop, currentActivity(), Mode::Snapping});
            return !isDisabled && routedModeForContext(screenId, laidOutDesktop, currentActivity()) == Mode::Snapping
                ? m_layoutManager->layoutForScreen(screenId, laidOutDesktop, currentActivity())
                : nullptr;
        },
        m_settings && m_settings->snappingEnabled() ? leftHidden : QList<PhosphorEngine::PlacementStateKey>{}, stated);
    // A second restore of a minimized window would forget its free geometry.
    m_pendingSnapFloatRestores.removeIf([&laidOut](const ZoneAssignmentEntry& entry) {
        return laidOut.contains(entry.windowId);
    });
    return laidOut;
}

void EngineRuntime::restate(QVector<ZoneAssignmentEntry>& entries)
{
    for (ZoneAssignmentEntry& entry : entries) {
        entry.restatement = true;
    }
}

void EngineRuntime::layOutHiddenAssignmentChanges()
{
    if (!m_windowTracker || !m_snapService) {
        return;
    }
    auto* const snap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine());
    if (!snap) {
        return;
    }
    const auto forgetCounts = qScopeGuard([this] {
        m_releasedTiledCounts.clear();
    });
    // The restores of a screen in view belong to another consumer.
    const QVector<ZoneAssignmentEntry> inView = std::exchange(m_pendingSnapFloatRestores, {});
    layOutScreensAfterTiling({}, releaseOldTiles(TilesOf::HiddenDesktops));
    QVector<ZoneAssignmentEntry> hidden = std::exchange(m_pendingSnapFloatRestores, inView);
    restate(hidden);
    if (!hidden.isEmpty()) {
        snap->emitBatchedResnap(hidden);
    }
    snap->syncFrozenFloats();
    if (auto* const tileEngine = qobject_cast<PhosphorTileEngine::AutotileEngine*>(autotileEngine())) {
        tileEngine->dropGrantsOutsideMode();
    }
    if (auto* const sEngine = qobject_cast<PhosphorEngine::ScrollEngineBase*>(scrollEngine())) {
        sEngine->dropGrantsOutsideMode();
    }
}

void EngineRuntime::noteContextsOff()
{
    const auto* const snap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine());
    if (!snap || !m_screenManager) {
        return;
    }
    for (const QString& screenId : m_screenManager->effectiveScreenIds()) {
        const PhosphorEngine::PlacementStateKey key{screenId, currentDesktopForScreen(screenId), currentActivity()};
        if (!snap->snapsInContext(key)) {
            m_contextsOff.insert(key);
        }
    }
}

QSet<QString> EngineRuntime::takeScreensOnAgain()
{
    const QSet<PhosphorEngine::PlacementStateKey> before = std::exchange(m_contextsOff, {});
    noteContextsOff();
    QSet<QString> screens;
    for (const PhosphorEngine::PlacementStateKey& key : before) {
        if (key.desktop == currentDesktopForScreen(key.screenId) && key.activity == currentActivity()
            && !m_contextsOff.contains(key)) {
            screens.insert(key.screenId);
        }
    }
    return screens;
}

void EngineRuntime::layOutZonesOfAnotherLayout(QSet<QString> screens)
{
    auto* const snap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine());
    if (!snap || !m_windowTracker || screens.isEmpty()) {
        return;
    }
    auto* const service = m_windowTracker->service();
    screens.intersect(service->screensWithZonesOfAnotherLayout());
    if (screens.isEmpty()) {
        return;
    }
    service->populateResnapBufferForAllScreens(tilingScreens(), screens, currentDesktop());
    QVector<ZoneAssignmentEntry> entries = snap->calculateResnapFromPreviousLayout();
    // The user did not snap these windows now, so no Snap Assist opens, and the last used zone stays.
    restate(entries);
    snap->emitBatchedResnap(entries);
    // Only these screens, because the windows of another one can still wait for the resnap of theirs.
    m_windowTracker->relayZonePrune(service->pruneGoneZones(screens));
}

EngineRuntime::EnteredTiles EngineRuntime::releaseTilesOfEnteredActivity()
{
    EnteredTiles entered;
    if (!m_screenManager) {
        return entered;
    }
    const QString activity = currentActivity();
    for (const QString& screenId : m_screenManager->effectiveScreenIds()) {
        const int desktop = currentDesktopForScreen(screenId);
        const QString modeId = runningModeIdForContext(screenId, desktop, activity);
        for (const PhosphorEngine::PlacementEngineBase* eng : nonFallbackEngines()) {
            if (modeId != eng->modeId() && eng->stateForContext(screenId, desktop, activity)) {
                entered.screens.insert(screenId);
                break;
            }
        }
    }
    const QVector<ZoneAssignmentEntry> before = std::exchange(m_pendingSnapFloatRestores, {});
    m_enteredFloats.clear();
    releaseOldTiles(TilesOf::EnteredActivity);
    entered.floats = std::exchange(m_enteredFloats, {});
    entered.restores = std::exchange(m_pendingSnapFloatRestores, before);
    return entered;
}

void EngineRuntime::layOutEnteredActivity(EnteredTiles entered, const QHash<QString, QRect>& stated)
{
    const auto forgetCounts = qScopeGuard([this] {
        m_releasedTiledCounts.clear();
    });
    auto* const snap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine());
    if (!snap || entered.screens.isEmpty()) {
        return;
    }
    // Snapping already sent this window there, so the entry would be a second move. The window floats, but the tiling
    // engine can have told that it does not.
    entered.restores.removeIf([&](const ZoneAssignmentEntry& entry) {
        if (entry.targetZoneId != RestoreSentinel || stated.value(entry.windowId) != entry.targetGeometry) {
            return false;
        }
        entered.floats.append(entry.windowId);
        return true;
    });
    for (const QString& windowId : entered.floats) {
        m_windowTracker->syncWindowFloating(windowId, true);
    }
    // updateEngineScreens() sent the floats of the engines that it released.
    m_pendingSnapFloatRestores.removeIf([](const ZoneAssignmentEntry& entry) {
        return entry.targetZoneId == RestoreSentinel;
    });
    m_pendingSnapFloatRestores.append(entered.restores);
    const QSet<QString> laidOut = layOutScreensAfterTiling(entered.screens, {}, &stated);
    QVector<ZoneAssignmentEntry> restores = takeRestoresAfterTiling(entered.screens, laidOut);
    restate(restores);
    if (!restores.isEmpty()) {
        snap->emitBatchedResnap(restores);
    }
}

QVector<ZoneAssignmentEntry> EngineRuntime::takeRestoresAfterTiling(const QSet<QString>& leftTiling,
                                                                    const QSet<QString>& laidOut)
{
    // No second entry for a window that is laid out or has a restore.
    QSet<QString> restoredWindows = laidOut;
    for (const ZoneAssignmentEntry& e : std::as_const(m_pendingSnapFloatRestores)) {
        restoredWindows.insert(e.windowId);
    }
    // Scope to the desktop in view: releaseOldTiles() takes
    // care of the others. And to the screens that left tiling: the
    // orders also hold screens still tiled (autotile when only
    // scrolling went off, and the reverse) and screens that left
    // tiling long ago, and a restore entry for a window still
    // tiled on one of those floated it, dropped its float-back and
    // moved it to a stale spot.
    QVector<ZoneAssignmentEntry> entries;
    for (const QString& screenId : leftTiling) {
        const int desktop = currentDesktopForScreen(screenId);
        // The tiling opt-out runs no engine, and gets no restore.
        if (routedModeForContext(screenId, desktop, currentActivity()) == PhosphorZones::AssignmentEntry::Snapping) {
            entries.append(buildAutotileRestoreEntries(restoredWindows, desktop, currentActivity(), screenId));
        }
    }
    entries.append(std::exchange(m_pendingSnapFloatRestores, {}));
    return entries;
}

QHash<PhosphorEngine::PlacementStateKey, EngineRuntime::SnappingContextSnapshot>
EngineRuntime::snapshotSnappingContexts() const
{
    QHash<PhosphorEngine::PlacementStateKey, SnappingContextSnapshot> result;
    if (!m_screenManager || !m_layoutManager) {
        return result;
    }
    const QStringList screens = m_screenManager->effectiveScreenIds();
    const int desktopCount = std::max(1, m_virtualDesktopManager ? m_virtualDesktopManager->desktopCount() : 1);
    QStringList activities;
    if (m_activityManager) {
        activities = m_activityManager->activities();
    }
    const QString curActivity = currentActivity();
    if (!curActivity.isEmpty() && !activities.contains(curActivity)) {
        activities.append(curActivity);
    }
    if (activities.isEmpty()) {
        activities.append(QString());
    }
    const bool snappingGlobalOn = modeEnabled(PhosphorZones::AssignmentEntry::Snapping);
    for (const QString& screenId : screens) {
        for (int desktop = 1; desktop <= desktopCount; ++desktop) {
            for (const QString& activity : std::as_const(activities)) {
                SnappingContextSnapshot snap;
                if (snappingGlobalOn
                    && runningModeIdForContext(screenId, desktop, activity) == PhosphorLayout::ModeId::Snapping
                    && contextDisabledReason(m_settings.get(), PhosphorZones::AssignmentEntry::Snapping, screenId,
                                             desktop, activity)
                        == DisabledReason::NotDisabled
                    && !m_layoutManager->isContextActiveLayoutSuppressed(screenId, desktop, activity)) {
                    if (PhosphorZones::Layout* layout = m_layoutManager->layoutForScreen(screenId, desktop, activity)) {
                        snap.layoutId = layout->id();
                        const QVector<PhosphorZones::Zone*> zones = layout->zones();
                        snap.zoneIds.reserve(zones.size());
                        for (const PhosphorZones::Zone* zone : zones) {
                            if (zone) {
                                snap.zoneIds.append(zone->id());
                            }
                        }
                        std::sort(snap.zoneIds.begin(), snap.zoneIds.end());
                    }
                }
                result.insert(PhosphorEngine::PlacementStateKey{screenId, desktop, activity}, std::move(snap));
            }
        }
    }
    return result;
}

void EngineRuntime::primeSnappingContextSnapshots()
{
    m_snappingLayoutByContext = snapshotSnappingContexts();
    m_reclaimLayoutChangesPending = false;
}

void EngineRuntime::wireLayoutModifiedSignals()
{
    for (const QMetaObject::Connection& conn : std::as_const(m_layoutModifiedConnections)) {
        QObject::disconnect(conn);
    }
    m_layoutModifiedConnections.clear();
    if (!m_layoutManager) {
        return;
    }
    const QVector<PhosphorZones::Layout*> layouts = m_layoutManager->layouts();
    m_layoutModifiedConnections.reserve(layouts.size());
    for (PhosphorZones::Layout* layout : layouts) {
        if (!layout) {
            continue;
        }
        m_layoutModifiedConnections.append(connect(layout, &PhosphorZones::Layout::layoutModified, this, [this]() {
            scheduleReclaimForLayoutChanges();
        }));
    }
}

void EngineRuntime::scheduleReclaimForLayoutChanges()
{
    if (m_shuttingDown || !m_running) {
        return;
    }
    m_reclaimLayoutChangesPending = true;
    if (m_reclaimLayoutChangesTimerArmed) {
        return;
    }
    m_reclaimLayoutChangesTimerArmed = true;
    QTimer::singleShot(0, this, [this]() {
        m_reclaimLayoutChangesTimerArmed = false;
        if (!m_reclaimLayoutChangesPending || m_shuttingDown || !m_running) {
            return;
        }
        reclaimWaitingZonesForLayoutChanges();
    });
}

void EngineRuntime::reclaimWaitingZonesForLayoutChanges()
{
    m_reclaimLayoutChangesPending = false;
    if (m_shuttingDown || !m_running) {
        return;
    }
    if (m_lateStartupRenumberUpTo || (m_virtualDesktopManager && m_virtualDesktopManager->isDesktopListChanging())) {
        // Keep pending without re-arming a 0 ms timer while desktop numbers are
        // unsettled; desktopListChangeSettled, desktopsChanged, and
        // onDesktopsRenumbered schedule the reclaim once settled.
        m_reclaimLayoutChangesPending = true;
        return;
    }
    QHash<PhosphorEngine::PlacementStateKey, SnappingContextSnapshot> now = snapshotSnappingContexts();
    QList<PhosphorEngine::PlacementStateKey> changedContexts;
    for (auto it = now.constBegin(); it != now.constEnd(); ++it) {
        if (it.value().layoutId.isNull()) {
            continue;
        }
        if (const auto oldIt = m_snappingLayoutByContext.constFind(it.key());
            oldIt != m_snappingLayoutByContext.constEnd() && *oldIt != it.value()) {
            changedContexts.append(it.key());
        }
    }
    m_snappingLayoutByContext = std::move(now);
    if (changedContexts.isEmpty()) {
        return;
    }
    if (auto* snap = qobject_cast<PhosphorSnapEngine::SnapEngine*>(snapEngine())) {
        snap->reclaimWaitingZonesForContexts(changedContexts);
    }
}

} // namespace PhosphorEngineRuntime
