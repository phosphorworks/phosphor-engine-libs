// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// ═══════════════════════════════════════════════════════════════════════════════
// WindowTracker — the evacuee park
//
// When an output disconnects (unplugged, or a sleeping monitor that drops its
// connector), KWin moves its windows to another output. They float where KWin
// puts them, each engine parks what it held of them, and when the output comes
// back KWin returns the windows nobody touched. The effect reports each
// screen-change settle; this classifies every reported window against the
// ledger and answers with a verdict.
// ═══════════════════════════════════════════════════════════════════════════════

#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include "runtime/windowtracker/evacueeledger.h"
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <QScopeGuard>
#include <QScopedValueRollback>

#include <algorithm>
#include <array>
#include <functional>
#include <tuple>
#include <utility>

namespace PhosphorEngineRuntime {

using PhosphorProtocol::OutputSettleRow;
using PhosphorProtocol::OutputSettleVerdict;
namespace VirtualScreenId = PhosphorIdentity::VirtualScreenId;

namespace {

bool outputConnected(PhosphorScreens::ScreenManager* mgr, const QString& physicalId)
{
    return mgr && !physicalId.isEmpty() && mgr->physicalScreenFor(physicalId).isValid();
}

bool stateEqualsS0(const OutputSettleRow& row, const EvacueeLedger::Entry& entry)
{
    return entry.hasS0 && row.moveResizeCount == entry.moveResizeCount && row.maximizeMode == entry.maximizeMode
        && row.quickTileMode == entry.quickTileMode && row.fullscreen == entry.fullscreen;
}

/// The screen a row's window is on: the virtual screen of the reported
/// output its frame is in, else the output itself.
QString rowScreen(PhosphorScreens::ScreenManager* mgr, const OutputSettleRow& row)
{
    if (mgr && row.geometry().isValid()) {
        const QString vs = Utils::effectiveScreenIdAt(mgr, row.geometry().center());
        if (!vs.isEmpty() && VirtualScreenId::samePhysical(vs, row.screenId)) {
            return vs;
        }
    }
    return row.screenId;
}

/// Whether @p windowId, placed by the daemon while an output it was parked
/// for was away, is reported on that output: KWin pulling it back. Any other
/// crossing is not a pull-back (F1049).
bool pulledBackOntoParkedOutput(const EvacueeLedger& ledger, const QString& windowId, const QString& screenId)
{
    const auto it = ledger.placedAfterEvacuation.constFind(windowId);
    return it != ledger.placedAfterEvacuation.constEnd()
        && std::any_of(it->cbegin(), it->cend(), [&screenId](const QString& physicalId) {
               return VirtualScreenId::samePhysical(physicalId, screenId);
           });
}

using ActiveEngineResolver = std::function<QString(const QString& screenId, int desktop, const QString& activity)>;

/// The places of @p record on @p physicalId, in the form that waits. A program that starts without the monitor finds
/// them in the engine slots. @p activeEngineFor names the engine running each context of the monitor. Frozen places
/// of other modes still travel in @ref WaitingPlaces::places, but do not decide who made a float.
PhosphorEngine::WaitingPlaces placesOnMonitor(const PhosphorEngine::WindowPlacement& record, const QString& physicalId,
                                              const ActiveEngineResolver& activeEngineFor = {})
{
    using PhosphorEngine::DesktopContext;
    using PhosphorEngine::DesktopPlace;
    using PhosphorEngine::WindowPlacement;
    PhosphorEngine::WaitingPlaces waiting;
    waiting.physicalId = physicalId;
    const DesktopContext last{record.virtualDesktop, record.activity};
    const QString snapId = WindowPlacement::snapEngineId();
    for (auto it = record.engines.cbegin(); it != record.engines.cend(); ++it) {
        const PhosphorEngine::EngineSlot& slot = it.value();
        // A released slot can keep places that wait. Its state tells nothing of the last desktop.
        const bool isReleased = slot.state == WindowPlacement::stateReleased();
        if (slot.isEmpty() || (isReleased && !slot.isReleasedWithPlaces())) {
            continue;
        }
        const bool isSnapping = it.key() == snapId;
        const bool isFloat = slot.state == WindowPlacement::stateFloating();
        QHash<DesktopContext, DesktopPlace> places = slot.placeByContext;
        if (places.isEmpty()) {
            for (auto zones = slot.zonesByDesktop.cbegin(); zones != slot.zonesByDesktop.cend(); ++zones) {
                places.insert({zones.key(), record.activity}, {false, zones.value()});
            }
        }
        // The state tells of the last desktop, where a slot without places has no other word. A tile has no entry.
        if (!isReleased && (slot.placeByContext.isEmpty() || (!isSnapping && !places.contains(last)))) {
            places.insert(last,
                          {isFloat, slot.zoneIds, isSnapping ? !slot.isSnapFloatOfUser(last) : slot.engineDecided});
        }
        QList<PhosphorEngine::WaitingPlace> list;
        for (auto place = places.cbegin(); place != places.cend(); ++place) {
            if (place.key().desktop >= 1 && (!isSnapping || place->isFloat || !place->zoneIds.isEmpty())) {
                list.append({.screenId = record.screenId,
                             .context = place.key(),
                             .place = *place,
                             .order = place.key() == last ? slot.order : -1});
            }
        }
        if (!list.isEmpty()) {
            waiting.places.insert(it.key(), list);
        }
    }
    bool classifiedFromPlaces = false;
    for (auto it = waiting.places.cbegin(); it != waiting.places.cend(); ++it) {
        const QString& engineId = it.key();
        const QList<PhosphorEngine::WaitingPlace>& list = it.value();
        for (const PhosphorEngine::WaitingPlace& place : list) {
            // An activity-less place is shadowed when a newer place with an activity exists on the same desktop.
            if (place.context.activity.isEmpty()
                && std::ranges::any_of(list, [&place](const PhosphorEngine::WaitingPlace& other) {
                       return other.screenId == place.screenId && other.context.desktop == place.context.desktop
                           && !other.context.activity.isEmpty();
                   })) {
                continue;
            }
            const QString owner = activeEngineFor
                ? activeEngineFor(place.screenId, place.context.desktop, place.context.activity)
                : QString();
            if (!owner.isEmpty() && owner != engineId) {
                continue;
            }
            classifiedFromPlaces = true;
            if (engineId == snapId && place.place.isFloat) {
                waiting.floatsInSnapping = true;
            }
            if (place.place.isFloat && !place.place.isUnchosen) {
                waiting.isFloatOfUser = true;
            }
        }
    }
    if (!classifiedFromPlaces) {
        const QString heldBy =
            activeEngineFor ? activeEngineFor(record.screenId, record.virtualDesktop, record.activity) : snapId;
        if (heldBy == snapId) {
            const PhosphorEngine::EngineSlot snapSlot = record.slotFor(snapId);
            const bool snapFloats = snapSlot.state == WindowPlacement::stateFloating();
            waiting.floatsInSnapping = snapFloats;
            waiting.isFloatOfUser = snapFloats && snapSlot.isSnapFloatOfUser(last);
        } else {
            const PhosphorEngine::EngineSlot held = record.slotFor(heldBy);
            const bool isHeldByTiling = !held.isEmpty() && held.state != WindowPlacement::stateReleased();
            waiting.floatsInSnapping = false;
            waiting.isFloatOfUser = isHeldByTiling && held.isUserFloat();
        }
    }
    return waiting;
}

} // namespace

void WindowTracker::takeWaitingPlaces(const QString& rawWindowId)
{
    const QString windowId = shadowWindowId(rawWindowId);
    const auto record = m_service ? m_service->placementStore().peekExact(windowId) : std::nullopt;
    if (!record) {
        return;
    }
    QList<PhosphorEngine::WaitingPlaces> waiting = record->waiting;
    const QString lastMonitor = VirtualScreenId::extractPhysicalId(record->screenId);
    PhosphorScreens::ScreenManager* const mgr = m_service->screenManager();
    if (mgr && !lastMonitor.isEmpty() && !outputConnected(mgr, lastMonitor)
        && !std::ranges::contains(waiting, lastMonitor, &PhosphorEngine::WaitingPlaces::physicalId)) {
        const auto activeEngineFor = [this](const QString& screenId, int desktop, const QString& activity) -> QString {
            const QString modeId = runningModeIdFor(screenId, desktop, activity);
            const PhosphorEngine::PlacementEngineBase* const resolved = engineForModeId(modeId);
            return resolved ? resolved->engineId() : PhosphorEngine::WindowPlacement::snapEngineId();
        };
        waiting.append(placesOnMonitor(*record, lastMonitor, activeEngineFor));
    }
    QList<EvacueeLedger::Entry> entries = m_evacuees->entries.value(windowId);
    const qsizetype known = entries.size();
    for (const PhosphorEngine::WaitingPlaces& places : std::as_const(waiting)) {
        if (std::ranges::contains(entries, places.physicalId, &EvacueeLedger::Entry::physicalId)) {
            continue;
        }
        bool isParked = false;
        for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
            if (engine) {
                engine->restoreParked(windowId, places.physicalId, places.places.value(engine->engineId()));
                isParked = engine->hasParked(windowId, places.physicalId) || isParked;
            }
        }
        if (!isParked) {
            continue;
        }
        EvacueeLedger::Entry entry;
        entry.physicalId = places.physicalId;
        entry.outputUuid = places.outputUuid;
        if (places.windowState) {
            entry.hasS0 = true;
            entry.moveResizeCount = places.windowState->moveResizeCount;
            entry.maximizeMode = places.windowState->maximizeMode;
            entry.quickTileMode = places.windowState->quickTileMode;
            entry.fullscreen = places.windowState->isFullscreen;
        }
        entry.snapFloating = places.floatsInSnapping;
        entry.userFloating = places.isFloatOfUser;
        entry.isFloating = places.isFloatOfUser || places.floatsInSnapping;
        entry.isRestored = true;
        entry.owesArrival = places.physicalId == lastMonitor
            && std::ranges::contains(record->waiting, places.physicalId, &PhosphorEngine::WaitingPlaces::physicalId);
        entries.append(entry);
    }
    if (entries.size() == known) {
        return;
    }
    m_evacuees->entries.insert(windowId, entries);
    qCInfo(lcDbusWindow) << "takeWaitingPlaces:" << windowId << "has places on" << entries.size()
                         << "monitor(s) that went away";
    // The window can have left a desktop while the program did not run.
    if (m_desktopSpanQuery) {
        dropParkedOutsideSpan(rawWindowId, m_desktopSpanQuery(rawWindowId));
    }
    writeWaitingPlaces(windowId);
}

void WindowTracker::writeWaitingPlaces(const QString& rawWindowId)
{
    if (!m_service) {
        return;
    }
    const QString windowId = shadowWindowId(rawWindowId);
    const QList<SuspendedPlace> suspended = m_suspendedPlaces.value(windowId);
    QList<PhosphorEngine::WaitingPlaces> waiting;
    const QList<EvacueeLedger::Entry> entries = m_evacuees->entries.value(windowId);
    for (const EvacueeLedger::Entry& entry : entries) {
        PhosphorEngine::WaitingPlaces places;
        places.physicalId = entry.physicalId;
        places.outputUuid = entry.outputUuid;
        if (entry.hasS0) {
            places.windowState = {.moveResizeCount = entry.moveResizeCount,
                                  .maximizeMode = entry.maximizeMode,
                                  .quickTileMode = entry.quickTileMode,
                                  .isFullscreen = entry.fullscreen};
        }
        places.floatsInSnapping = entry.snapFloating;
        places.isFloatOfUser = entry.userFloating;
        for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
            QList<PhosphorEngine::WaitingPlace> list =
                engine ? engine->parkedPlaces(windowId, entry.physicalId) : QList<PhosphorEngine::WaitingPlace>{};
            if (list.isEmpty()) {
                continue;
            }
            // The float of a minimize is no place. The tile from before it is one.
            for (PhosphorEngine::WaitingPlace& place : list) {
                const PhosphorEngine::PlacementStateKey key{place.screenId, place.context.desktop,
                                                            place.context.activity};
                if (engine != m_snapEngine.data() && std::ranges::contains(suspended, key, &SuspendedPlace::key)) {
                    place.place = {};
                }
            }
            std::ranges::sort(list, {}, [](const PhosphorEngine::WaitingPlace& place) {
                return std::tuple(place.screenId, place.context.desktop, place.context.activity);
            });
            places.places.insert(engine->engineId(), list);
        }
        if (!places.places.isEmpty()) {
            waiting.append(places);
        }
    }
    if (m_service->placementStore().setWaitingPlaces(windowId, waiting)) {
        using D = PhosphorPlacement::WindowTrackingService;
        m_service->markDirty(D::DirtyWindowPlacements | D::DirtyScrollStrips);
    }
}

bool WindowTracker::beginWaitingArrival(const QString& windowId, const QString& screenId)
{
    const QString canonical = shadowWindowId(windowId);
    takeWaitingPlaces(windowId);
    const auto known = m_evacuees->entries.find(canonical);
    if (known == m_evacuees->entries.end()) {
        return false;
    }
    QList<EvacueeLedger::Entry>& entries = known.value();
    for (EvacueeLedger::Entry& entry : entries) {
        if (std::exchange(entry.owesArrival, false) && !VirtualScreenId::samePhysical(entry.physicalId, screenId)) {
            m_evacuees->evacueeFloatPending.insert(
                canonical,
                EvacueeLedger::PendingFloat{screenId, /*modeUnknown=*/true, entry.snapFloating, entry.userFloating});
        }
    }
    if (m_evacuees->adoptInProgress || !std::ranges::contains(entries, true, &EvacueeLedger::Entry::isRestored)) {
        return false;
    }
    m_evacuees->adoptInProgress = true;
    return true;
}

void WindowTracker::endWaitingArrival(const QString& windowId)
{
    m_evacuees->adoptInProgress = false;
    if (const auto entries = m_evacuees->entries.find(shadowWindowId(windowId)); entries != m_evacuees->entries.end()) {
        for (EvacueeLedger::Entry& entry : *entries) {
            entry.isRestored = false;
        }
    }
}

void WindowTracker::placeWithoutUser(const std::function<void()>& step)
{
    const QScopedValueRollback placing(m_evacuees->adoptInProgress, true);
    step();
}

void WindowTracker::leaveAbsentMonitors(const QString& windowId)
{
    const QString canonical = shadowWindowId(windowId);
    const auto record = m_service ? m_service->placementStore().peekExact(canonical) : std::nullopt;
    const QList<EvacueeLedger::Entry> entries = m_evacuees->entries.value(canonical);
    // A record that names a monitor that is back can have a new place there.
    if (record && std::ranges::any_of(entries, [&](const EvacueeLedger::Entry& entry) {
            return VirtualScreenId::samePhysical(record->screenId, entry.physicalId)
                && !outputConnected(m_service->screenManager(), entry.physicalId);
        })) {
        PhosphorEngine::PlacementEngineBase::releaseLeftRecord(m_service, canonical);
    }
    dropEvacueeParks(windowId);
}

QStringList WindowTracker::parkOutput(const QString& physicalScreenId)
{
    if (physicalScreenId.isEmpty()) {
        return {};
    }
    // Read before the engines park for custom engines that may not populate parkedPlaces.
    QSet<QString> userFloats;
    const auto addUserFloats = [&](const PhosphorEngine::PlacementEngineBase* engine, const QStringList& floats) {
        for (const QString& windowId : floats) {
            if (holdsUserFloat(engine, windowId)) {
                userFloats.insert(shadowWindowId(windowId));
            }
        }
    };
    for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (!engine || engine == m_snapEngine.data()
            || (m_cachedAutotileEngine && engine == m_cachedAutotileEngine.data())
            || (m_cachedScrollEngine && engine == m_cachedScrollEngine.data())) {
            continue;
        }
        addUserFloats(engine, engine->floatingWindows());
    }
    // Whether each window floats that an engine holds.
    QHash<QString, bool> floats;
    const PhosphorProtocol::WindowStateList states = getAllWindowStates();
    for (const PhosphorProtocol::WindowStateEntry& state : states) {
        floats.insert(state.windowId, state.isFloating);
    }
    QStringList parked;
    QSet<QString> snapParkedFloats;
    const auto isFloatOfUser = [](const PhosphorEngine::WaitingPlace& place) {
        return place.place.isFloat && !place.place.isUnchosen;
    };
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (!engine) {
            continue;
        }
        const QStringList windows = engine->parkOutput(physicalScreenId);
        for (const QString& windowId : windows) {
            const QString shadowId = shadowWindowId(windowId);
            if (engine == m_snapEngine.data()) {
                if (m_cachedSnapEngine && m_cachedSnapEngine->hasActiveParkedUserFloat(windowId, physicalScreenId)) {
                    userFloats.insert(shadowId);
                }
                if (m_cachedSnapEngine && m_cachedSnapEngine->hasActiveParkedFloat(windowId, physicalScreenId)) {
                    snapParkedFloats.insert(shadowId);
                }
            } else {
                const QList<PhosphorEngine::WaitingPlace> places = engine->parkedPlaces(windowId, physicalScreenId);
                if (std::ranges::any_of(places, isFloatOfUser)) {
                    userFloats.insert(shadowId);
                }
                if (!engine->isWindowTracked(windowId) && !floats.contains(shadowId)) {
                    floats.insert(shadowId, std::ranges::any_of(places, [](const PhosphorEngine::WaitingPlace& place) {
                                      return place.place.isFloat;
                                  }));
                }
            }
            if (!parked.contains(windowId)) {
                parked.append(windowId);
            }
        }
    }
    for (const QString& rawId : std::as_const(parked)) {
        const QString windowId = shadowWindowId(rawId);
        QList<EvacueeLedger::Entry>& entries = m_evacuees->entries[windowId];
        // Read before the prunes, which drop the float with its store (F670).
        const bool screenlessSnapFloat = m_cachedSnapEngine && !m_cachedSnapEngine->heldKeyForWindow(windowId)
            && m_cachedSnapEngine->isFloating(windowId) && !m_cachedSnapEngine->isFrozenFloat(windowId);
        const bool snapFloating = snapParkedFloats.contains(windowId) || screenlessSnapFloat;
        const bool screenlessSnapUserFloat = screenlessSnapFloat && m_cachedSnapEngine->isUserFloat(windowId)
            && !m_cachedSnapEngine->isMinimizeFloat(windowId);
        const bool userFloating = userFloats.contains(windowId) || screenlessSnapUserFloat;
        const auto known = std::find_if(entries.begin(), entries.end(), [&](const EvacueeLedger::Entry& e) {
            return e.physicalId == physicalScreenId;
        });
        if (known != entries.end()) {
            known->snapFloating = snapFloating;
            known->userFloating = userFloating;
            known->isFloating = floats.value(windowId);
            known->isRestored = false;
            known->owesArrival = false;
            // The user can have changed the window since the last time, so the next report tells its state again.
            known->hasS0 = false;
            known->leftNow = true;
        } else {
            EvacueeLedger::Entry entry;
            entry.physicalId = physicalScreenId;
            entry.snapFloating = snapFloating;
            entry.userFloating = userFloating;
            entry.isFloating = floats.value(windowId);
            entry.leftNow = true;
            entries.append(entry);
        }
        // The record's snap slot naming the output that went away goes before
        // the prunes: a restore or resnap reading it would otherwise bring the
        // window back to that output's zone while it is parked, and a window
        // touched while away must not keep it.
        if (m_service) {
            const auto rec = m_service->placementStore().peekExact(windowId);
            if (rec && VirtualScreenId::samePhysical(rec->screenId, physicalScreenId)) {
                // Another engine can hold the window while zones wait on its other desktops. A desktop on which
                // snapping parked a place keeps that one alone.
                if (m_snapEngine) {
                    const QString snapping = PhosphorEngine::WindowPlacement::snapEngineId();
                    QList<PhosphorEngine::WaitingPlace> places =
                        placesOnMonitor(*rec, physicalScreenId).places.value(snapping);
                    const auto desktopOf = [](const PhosphorEngine::WaitingPlace& place) {
                        return place.context.desktop;
                    };
                    const QList<PhosphorEngine::WaitingPlace> held =
                        m_snapEngine->parkedPlaces(windowId, physicalScreenId);
                    places.removeIf([&held, &desktopOf](const PhosphorEngine::WaitingPlace& place) {
                        return std::ranges::contains(held, place.context.desktop, desktopOf);
                    });
                    m_snapEngine->restoreParked(windowId, physicalScreenId, places);
                }
                m_service->releaseEngineSlot(windowId, PhosphorEngine::WindowPlacement::snapEngineId());
            }
        }
        writeWaitingPlaces(windowId);
    }
    if (!parked.isEmpty()) {
        qCInfo(lcDbusWindow) << "parkOutput:" << physicalScreenId << "parked" << parked.size() << "window(s)";
    }
    return parked;
}

void WindowTracker::releaseParkedSlots(const QString& physicalScreenId)
{
    if (!m_service) {
        return;
    }
    // After the tiling prunes, whose teardown captured each window's slot into
    // its record: those slots name the output that went away (F697).
    const QList<PhosphorEngine::PlacementEngineBase*> engines = registeredEngines();
    for (auto it = m_evacuees->entries.cbegin(); it != m_evacuees->entries.cend(); ++it) {
        for (PhosphorEngine::PlacementEngineBase* engine : engines) {
            if (engine && engine != m_snapEngine.data() && engine->hasParked(it.key(), physicalScreenId)) {
                m_service->releaseEngineSlot(it.key(), engine->engineId());
            }
        }
    }
}

void WindowTracker::setOutputRetirer(std::function<void(const QString&)> retirer)
{
    m_evacuees->retirer = std::move(retirer);
}

void WindowTracker::setContextModeResolver(
    std::function<PhosphorZones::AssignmentEntry::Mode(const QString&, int, const QString&)> resolver)
{
    m_contextModeResolver = std::move(resolver);
}

void WindowTracker::setContextModeIdResolver(std::function<QString(const QString&, int, const QString&)> resolver)
{
    m_contextModeIdResolver = std::move(resolver);
}

PhosphorProtocol::OutputSettleVerdictList
WindowTracker::reportOutputSettle(const PhosphorProtocol::OutputSettleRowList& rows)
{
    PhosphorProtocol::OutputSettleVerdictList verdicts;
    PhosphorScreens::ScreenManager* mgr = m_service ? m_service->screenManager() : nullptr;
    QSet<QString> reassertedScreens;
    for (const OutputSettleRow& row : rows) {
        if (const QString error = row.validationError(); !error.isEmpty()) {
            qCWarning(lcDbusWindow) << "reportOutputSettle: rejecting row:" << error;
            continue;
        }
        // One retire primitive, whichever side learns of the removal first:
        // the effect's settle can name an output the daemon's own
        // screen-removed handler has not reached yet (F690).
        if (!row.sourceConnected && m_evacuees->retirer && outputConnected(mgr, row.sourceScreenId)) {
            m_evacuees->retirer(row.sourceScreenId);
        }
        const QString windowId = shadowWindowId(row.windowId);
        takeWaitingPlaces(row.windowId);
        OutputSettleVerdict verdict;
        verdict.windowId = row.windowId;

        auto entriesIt = m_evacuees->entries.find(windowId);
        if (entriesIt != m_evacuees->entries.end()) {
            QList<EvacueeLedger::Entry>& entries = entriesIt.value();
            QStringList leftNow;
            for (EvacueeLedger::Entry& entry : entries) {
                // This report says where the window is, and floats it there.
                entry.owesArrival = false;
                if (std::exchange(entry.leftNow, false)) {
                    leftNow.append(entry.physicalId);
                }
                // S0 is written once after each departure (F766).
                if (row.hasS0 && !entry.hasS0 && VirtualScreenId::samePhysical(entry.physicalId, row.s0ScreenId)) {
                    entry.hasS0 = true;
                    entry.outputUuid = row.s0Uuid;
                    entry.moveResizeCount = row.s0MoveResizeCount;
                    entry.maximizeMode = row.s0MaximizeMode;
                    entry.quickTileMode = row.s0QuickTileMode;
                    entry.fullscreen = row.s0Fullscreen;
                }
            }
            // What the user did before the window left this output ends its places on the others that are away. The
            // place that it has here is newer.
            if (!leftNow.isEmpty()) {
                entries.removeIf([&](const EvacueeLedger::Entry& e) {
                    if (leftNow.contains(e.physicalId) || !e.hasS0 || stateEqualsS0(row, e)) {
                        return false;
                    }
                    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
                        if (engine) {
                            engine->dropParked(windowId, e.physicalId, 0, QString());
                        }
                    }
                    Q_EMIT parkDropped(row.windowId, e.outputUuid);
                    return true;
                });
            }
            // Returned to the output it was parked for, by uuid when known (a
            // connector renamed on a re-dock keeps its uuid, F748).
            const auto returned = std::find_if(entries.begin(), entries.end(), [&](const EvacueeLedger::Entry& e) {
                return !e.outputUuid.isEmpty() && !row.outputUuid.isEmpty()
                    ? e.outputUuid == row.outputUuid
                    : VirtualScreenId::samePhysical(e.physicalId, row.screenId);
            });
            const bool touched = std::any_of(entries.cbegin(), entries.cend(),
                                             [&](const EvacueeLedger::Entry& e) {
                                                 return e.hasS0 && !stateEqualsS0(row, e);
                                             })
                || !row.kwinOnly;
            // Read before the touched arm drops the entries.
            const bool snapFloating = std::any_of(entries.cbegin(), entries.cend(), [](const EvacueeLedger::Entry& e) {
                return e.snapFloating;
            });
            const bool userFloating = std::any_of(entries.cbegin(), entries.cend(), [](const EvacueeLedger::Entry& e) {
                return e.userFloating;
            });
            if (returned != entries.end() && !touched) {
                // KWin returned it untouched: back into its parked place.
                const QString parkedFor = returned->physicalId;
                if (readoptEvacuee(row.windowId, rowScreen(mgr, row), parkedFor)) {
                    verdict.verdict = OutputSettleVerdict::Readopt;
                    verdict.screenId = rowScreen(mgr, row);
                }
            } else if (!touched) {
                // Untouched, but not (yet) back on that output: the output is
                // still gone, or KWin put it on another real one. The park
                // stays and the window floats where it is (F746, F768).
                floatEvacuee(row, snapFloating, userFloating);
                verdict.verdict = OutputSettleVerdict::EvacueeFloat;
                verdict.screenId = rowScreen(mgr, row);
            } else {
                // Touched while away: the park is dropped, and the crossing
                // is the user's move unless its source is the output going
                // away, which still makes it an evacuee.
                leaveAbsentMonitors(windowId);
                if (!row.sourceConnected) {
                    floatEvacuee(row, snapFloating, userFloating);
                    verdict.verdict = OutputSettleVerdict::EvacueeFloat;
                    verdict.screenId = rowScreen(mgr, row);
                } else {
                    verdict.verdict = OutputSettleVerdict::UserMove;
                }
            }
        } else if (!row.sourceConnected) {
            // KWin moved it off an output that went away, and no engine had
            // it to park: an evacuee all the same.
            floatEvacuee(row, false, false);
            verdict.verdict = OutputSettleVerdict::EvacueeFloat;
            verdict.screenId = rowScreen(mgr, row);
        } else if (pulledBackOntoParkedOutput(*m_evacuees, windowId, row.screenId) || row.kwinOnly) {
            // KWin moved a window the daemon placed: the placement is
            // re-asserted (a placement verb while the output was away, and
            // KWin pulled it back onto that output, F1049; or a window KWin
            // reverted in place, F770). kwinOnly is the effect's word that the
            // user did not move it, so a Move to Screen from the keyboard or
            // window menu must not arrive as kwinOnly (F1009).
            const QString screen = reassertEvacuee(row, reassertedScreens);
            if (!screen.isEmpty()) {
                verdict.verdict = OutputSettleVerdict::Reassert;
                verdict.screenId = screen;
            }
            // Only the output it was pulled back onto is done: a pull-back
            // onto another one it was parked for is still to come (F1107).
            if (auto mark = m_evacuees->placedAfterEvacuation.find(windowId);
                mark != m_evacuees->placedAfterEvacuation.end()) {
                mark->removeIf([&row](const QString& physicalId) {
                    return VirtualScreenId::samePhysical(physicalId, row.screenId);
                });
                if (mark->isEmpty()) {
                    m_evacuees->placedAfterEvacuation.erase(mark);
                }
            }
        } else {
            verdict.verdict = OutputSettleVerdict::UserMove;
        }
        qCInfo(lcDbusWindow) << "reportOutputSettle:" << row.windowId << "on" << row.screenId << "from"
                             << row.sourceScreenId << "connected=" << row.sourceConnected << "verdict"
                             << verdict.verdict;
        writeWaitingPlaces(windowId);
        verdicts.append(verdict);
    }
    // A placement mark lives while an output it names is away. Once all are
    // back this settle has read KWin's pull-backs, and a later crossing is the
    // user's own (F1049).
    m_evacuees->placedAfterEvacuation.removeIf([mgr](const auto& it) {
        return std::all_of(it.value().cbegin(), it.value().cend(), [mgr](const QString& physicalId) {
            return outputConnected(mgr, physicalId);
        });
    });
    return verdicts;
}

void WindowTracker::retireSeatedEntries(const QString& windowId, const QString& parkedPhysicalId, bool seated)
{
    const QString canonical = shadowWindowId(windowId);
    const QList<PhosphorEngine::PlacementEngineBase*> engines = registeredEngines();
    QList<EvacueeLedger::Entry>& entries = m_evacuees->entries[canonical];
    for (auto it = entries.begin(); it != entries.end();) {
        if (it->physicalId != parkedPhysicalId) {
            ++it;
            continue;
        }
        // Every seat is said, ahead of any drop: alone when a context stays
        // parked there (a place granted for later), followed by parkDropped
        // when the entry retires. An arrival that seated nothing (its context
        // runs another mode now) is placed by its open, and the effect must
        // not give back a float as at a re-seat (F1147).
        if (seated) {
            Q_EMIT parkReseated(windowId, it->outputUuid);
        }
        // Retired only once no engine keeps a context of it parked there (F771).
        const bool stillParked = std::any_of(engines.cbegin(), engines.cend(), [&](auto* engine) {
            return engine && engine->hasParked(canonical, parkedPhysicalId);
        });
        if (stillParked) {
            ++it;
            continue;
        }
        Q_EMIT parkDropped(windowId, it->outputUuid);
        it = entries.erase(it);
    }
    if (entries.isEmpty()) {
        m_evacuees->entries.remove(canonical);
    }
    writeWaitingPlaces(canonical);
}

bool WindowTracker::readoptEvacuee(const QString& windowId, const QString& onScreen, const QString& parkedPhysicalId)
{
    const QString canonical = shadowWindowId(windowId);
    // Back on the output it left: the float it could not take where KWin had
    // put it is moot, and a later announce must not float it out of its
    // place (F1046).
    m_evacuees->evacueeFloatPending.remove(canonical);
    const auto guard = qScopeGuard([this, before = std::exchange(m_evacuees->adoptInProgress, true)] {
        m_evacuees->adoptInProgress = before;
    });
    const QString returnedPhysical = VirtualScreenId::extractPhysicalId(onScreen);
    // The float hold it took where KWin had put it goes first, silently.
    const QList<PhosphorEngine::PlacementEngineBase*> engines = registeredEngines();
    for (PhosphorEngine::PlacementEngineBase* engine : engines) {
        if (engine) {
            engine->releaseWindowOffScreen(canonical, onScreen);
        }
    }
    // The output can come back with another id, and the parked places go there.
    if (const auto places = m_suspendedPlaces.find(canonical); places != m_suspendedPlaces.end()) {
        for (SuspendedPlace& place : *places) {
            PhosphorEngine::renamePlacementKeyValue(place.key, parkedPhysicalId, returnedPhysical);
        }
    }
    if (const auto record = m_minimizeSuspensionRecords.find(canonical); record != m_minimizeSuspensionRecords.end()) {
        PhosphorEngine::PlacementStateKey key{record->screenId, 0, QString()};
        PhosphorEngine::renamePlacementKeyValue(key, parkedPhysicalId, returnedPhysical);
        record->screenId = key.screenId;
    }
    bool seated = false;
    for (PhosphorEngine::PlacementEngineBase* engine : engines) {
        if (engine) {
            seated = engine->readoptParked(canonical, parkedPhysicalId, returnedPhysical) || seated;
        }
    }
    // No engine holds it floating any more: the daemon's float bit and the
    // subscribers follow (F716).
    bool floatingSomewhere = m_cachedSnapEngine && m_cachedSnapEngine->isFloating(canonical);
    if (!floatingSomewhere) {
        for (const PhosphorEngine::PlacementEngineBase* engine : engines) {
            if (engine && engine != m_snapEngine.data() && isFloatingIn(engine, canonical)) {
                floatingSomewhere = true;
                break;
            }
        }
    }
    if (!floatingSomewhere && m_service && m_service->isWindowFloating(canonical)) {
        m_service->setWindowFloating(canonical, false);
        relayWindowFloatingChanged(windowId, false, onScreen);
    }
    retireSeatedEntries(windowId, parkedPhysicalId, seated);
    if (seated) {
        captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
        qCInfo(lcDbusWindow) << "readoptEvacuee:" << windowId << "re-seated on" << onScreen;
        // The record has the tile of a minimized window, which it takes at the end of the minimize.
        PhosphorScreens::ScreenManager* const mgr = m_service ? m_service->screenManager() : nullptr;
        if (mgr && m_windowRegistry && m_windowRegistry->minimizedState(canonical).value_or(false)) {
            suspendMinimizedInView(mgr->virtualScreenIdsFor(returnedPhysical));
        }
    }
    return seated;
}

bool WindowTracker::holdsUserFloat(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId) const
{
    const auto placement = engine ? engine->capturePlacement(windowId) : std::nullopt;
    if (!placement) {
        return false;
    }
    const PhosphorEngine::EngineSlot slot = placement->slotFor(engine->engineId());
    return slot.state == PhosphorEngine::WindowPlacement::stateFloating() && !slot.engineDecided;
}

bool WindowTracker::isFloatingIn(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId) const
{
    if (!engine || engine == m_snapEngine.data()) {
        return false;
    }
    // The capture of an engine cannot answer this: it tells a float past the window limit as a tile.
    if (m_cachedAutotileEngine && engine == m_cachedAutotileEngine.data()) {
        return m_cachedAutotileEngine->isWindowFloatingInAutotile(windowId);
    }
    if (m_cachedScrollEngine && engine == m_cachedScrollEngine.data()) {
        return m_cachedScrollEngine->isWindowFloatingInScroll(windowId);
    }
    return engine->isWindowFloating(windowId);
}

const PhosphorEngine::PlacementEngineBase* WindowTracker::tilingEngineOf(const QString& windowId) const
{
    QList<const PhosphorEngine::PlacementEngineBase*> engines;
    for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (engine && engine != m_snapEngine.data()) {
            engines.append(engine);
        }
    }
    for (const PhosphorEngine::PlacementEngineBase* engine : engines) {
        const QString screenId = engine->heldScreenForWindow(windowId);
        if (!screenId.isEmpty() && engine->isActiveOnScreen(screenId)) {
            return engine;
        }
    }
    if (m_cachedSnapEngine && m_service && m_cachedSnapEngine->isActiveOnScreen(m_service->screenForWindow(windowId))) {
        return nullptr;
    }
    const auto holder = std::ranges::find_if(engines, [&](const PhosphorEngine::PlacementEngineBase* engine) {
        return isFloatingIn(engine, windowId);
    });
    return holder == engines.end() ? nullptr : *holder;
}

std::optional<bool> WindowTracker::isHeldFloatOfEngine(const QString& windowId) const
{
    const PhosphorEngine::PlacementEngineBase* const engine = tilingEngineOf(windowId);
    if (!isFloatingIn(engine, windowId)) {
        return std::nullopt;
    }
    return !holdsUserFloat(engine, windowId);
}

bool WindowTracker::isUnchosenFloat(const QString& windowId) const
{
    const std::optional<bool> isOfEngine = isHeldFloatOfEngine(windowId);
    return isOfEngine ? *isOfEngine : m_cachedSnapEngine && !m_cachedSnapEngine->isUserFloat(windowId);
}

void WindowTracker::noteEngineFloatOnRelease(const QString& windowId)
{
    if (const std::optional<bool> isEngineFloat = isHeldFloatOfEngine(windowId)) {
        m_releasedFloats.insert(shadowWindowId(windowId), *isEngineFloat);
    } else {
        forgetReleasedEngineFloat(windowId);
    }
}

void WindowTracker::forgetReleasedEngineFloat(const QString& windowId)
{
    m_releasedFloats.remove(shadowWindowId(windowId));
}

void WindowTracker::markHeldFloatAsEngine(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId)
{
    if (m_cachedAutotileEngine && engine == m_cachedAutotileEngine.data()) {
        m_cachedAutotileEngine->markEngineFloat(windowId);
    } else if (m_cachedScrollEngine && engine == m_cachedScrollEngine.data()) {
        m_cachedScrollEngine->markEngineFloat(windowId);
    }
    captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
}

void WindowTracker::markHeldFloatAsUser(const PhosphorEngine::PlacementEngineBase* engine, const QString& windowId)
{
    if (m_cachedAutotileEngine && engine == m_cachedAutotileEngine.data()) {
        m_cachedAutotileEngine->markUserFloat(windowId);
    } else if (m_cachedScrollEngine && engine == m_cachedScrollEngine.data()) {
        m_cachedScrollEngine->markUserFloat(windowId);
    }
    captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
}

void WindowTracker::floatEvacuee(const OutputSettleRow& row, bool snapFloating, bool userFloating)
{
    const QString windowId = shadowWindowId(row.windowId);
    PhosphorScreens::ScreenManager* mgr = m_service ? m_service->screenManager() : nullptr;
    const QString screen = rowScreen(mgr, row);
    // The window's own context where it landed: the one in view (0), one
    // hidden desktop, or nullopt when it is on several hidden desktops or on
    // another activity, whose mode cannot be told.
    PhosphorZones::LayoutRegistry* const layouts = layoutRegistry();
    const QString activity = layouts ? layouts->currentActivity() : QString();
    std::optional<int> ownDesktop = 0;
    if (!row.placeableNow) {
        ownDesktop = WindowTrackingInternal::ownDesktopOn(
            windowDesktopContext(windowId), WindowTrackingInternal::shownDesktop(*this, screen), activity);
    }
    // The mode that context runs, not the one in view: a hidden desktop can
    // run another (F1105), and a tiling mode switched off or disabled there
    // runs snapping, as it would in view (F1122).
    bool tiling = false;
    if (ownDesktop && *ownDesktop >= 1) {
        const QString modeId = runningModeIdFor(screen, *ownDesktop, activity);
        tiling = !modeId.isEmpty() && modeId != PhosphorLayout::ModeId::Snapping;
    } else if (ownDesktop) {
        for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
            if (engine && engine != m_snapEngine.data() && engine->isActiveOnScreen(screen)) {
                tiling = true;
                break;
            }
        }
    }
    // @p snapFloating is the float the park saw, which the prune of the
    // output's stores has dropped by now.
    const bool snapHeldFloating = m_snapEngine && m_service && (snapFloating || m_service->isWindowFloating(windowId));
    if (!ownDesktop || (!row.placeableNow && tiling)) {
        // Minimized, or out of view in a tiling context or one whose mode is
        // not known: adopted floating at its first arrival where it landed
        // instead of being placed, and an unknown mode is the arrival's to
        // decide (F643, F1047, F1105).
        m_evacuees->evacueeFloatPending.insert(
            windowId, EvacueeLedger::PendingFloat{screen, !ownDesktop, snapHeldFloating, userFloating});
        return;
    }
    // A snap float applies no geometry, so one that cannot be placed yet is
    // stated now, in its own desktop's store (F1047).
    const bool snapFloat = !tiling && snapHeldFloating;
    const auto guard = qScopeGuard([this, before = std::exchange(m_evacuees->adoptInProgress, true)] {
        m_evacuees->adoptInProgress = before;
    });
    if (tiling) {
        // Floats where KWin put it; the tiles already there do not move.
        applyFloatForScreen(row.windowId, screen, true, QString(),
                            userFloating ? FloatCause::Bridge : FloatCause::Verdict);
        // The float bit of a window that floated before does not change, so nothing else captures the float where it
        // landed.
        captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
    } else if (snapFloat) {
        // A snap float keeps floating on the output it landed on, with a
        // residence there and no home on the output it left (F670, F639).
        // On the tiling opt-out the receive takes it as a free window, as no
        // engine owns a float there, and its park still waits for its return.
        PhosphorEngine::IPlacementEngine::HandoffContext ctx;
        ctx.windowId = row.windowId;
        ctx.toScreenId = screen;
        ctx.toDesktop = *ownDesktop;
        ctx.wasFloating = true;
        ctx.isEngineFloat = isUnchosenFloat(windowId);
        m_snapEngine->handoffReceive(ctx);
    }
}

QString WindowTracker::reassertEvacuee(const OutputSettleRow& row, QSet<QString>& reassertedScreens)
{
    const QString windowId = shadowWindowId(row.windowId);
    // A zone: applied again on the screen it is stored for, whatever
    // "Re-snap on resolution change" says. Only where snapping runs that
    // screen and may place there: snap keeps frozen memory on a screen a
    // tiling engine took over, and re-applying that zone rect there would
    // fight the tile the arms below re-assert. A geometry re-apply is a
    // placement, so none with snapping off or in a disabled context either,
    // as getUpdatedWindowGeometries holds.
    if (m_cachedSnapEngine && !m_cachedSnapEngine->zoneForWindow(windowId).isEmpty() && m_service) {
        const QString screen = m_service->screenForWindow(windowId);
        const QStringList zones = m_service->zonesForWindow(windowId);
        const bool snapPlacesHere = m_cachedSnapEngine->isActiveOnScreen(screen)
            && (!m_settings || m_settings->snappingEnabled())
            && !isPersistedContextDisabled(screen, currentDesktopForScreen(screen),
                                           m_layoutManager ? m_layoutManager->currentActivity() : QString());
        const QRect geo = snapPlacesHere ? m_service->resolveZoneGeometry(zones, screen) : QRect();
        if (geo.isValid()) {
            Q_EMIT applyGeometryRequested(row.windowId, geo.x(), geo.y(), geo.width(), geo.height(), zones.first(),
                                          screen, false,
                                          static_cast<int>(PhosphorProtocol::PlacementPurpose::Restatement));
            return screen;
        }
    }
    // A tile or a column: its screen laid out again, once per settle.
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (!engine || engine == m_snapEngine.data()) {
            continue;
        }
        const QString screen = engine->screenForTrackedWindow(windowId);
        if (!screen.isEmpty()) {
            if (!reassertedScreens.contains(screen)) {
                reassertedScreens.insert(screen);
                if (m_cachedScrollEngine && engine == m_cachedScrollEngine.data()) {
                    m_cachedScrollEngine->forceReemit(screen);
                } else {
                    engine->retile(screen);
                }
            }
            return screen;
        }
    }
    // A free window the daemon placed while the output was away: back to
    // where it was before KWin pulled it.
    if (m_evacuees->placedAfterEvacuation.contains(windowId) && row.baseline().isValid()) {
        const QString screen = row.sourceScreenId;
        Q_EMIT applyGeometryRequested(row.windowId, row.baseX, row.baseY, row.baseWidth, row.baseHeight, QString(),
                                      screen, false, static_cast<int>(PhosphorProtocol::PlacementPurpose::Restatement));
        return screen;
    }
    return QString();
}

bool WindowTracker::hasPendingEvacuee(const QString& windowId) const
{
    if (windowId.isEmpty() || !m_evacuees) {
        return false;
    }
    const QString canonical = shadowWindowId(windowId);
    return m_evacuees->entries.contains(canonical) || m_evacuees->evacueeFloatPending.contains(canonical);
}

bool WindowTracker::adoptPendingEvacueeFloat(const QString& windowId, const QString& screenId)
{
    const auto it = m_evacuees->evacueeFloatPending.constFind(shadowWindowId(windowId));
    if (it == m_evacuees->evacueeFloatPending.constEnd()) {
        return false;
    }
    // Taken on any arrival: one on another output than where it landed moved
    // meanwhile, and a tiling float arriving where snapping runs is not owed
    // it (float is per mode), so neither floats (F1047). One whose context's
    // mode was not known floats as an evacuee of the mode it arrives in: in
    // place on a tiling screen, and in snapping only if snap held it floating
    // (F1105).
    const EvacueeLedger::PendingFloat pending = it.value();
    m_evacuees->evacueeFloatPending.erase(it);
    // Nor on the tiling opt-out, where no engine owns a float (user decision
    // autotile_none_float_owner): the bit the park left in snap's global
    // holder goes too, and the window arrives not floating.
    PhosphorZones::LayoutRegistry* const layouts = layoutRegistry();
    if (WindowTrackingInternal::isOptOutContext(*this, screenId, 0, layouts ? layouts->currentActivity() : QString())) {
        WindowTrackingInternal::dropOptOutFloat(*this, windowId, screenId);
        return false;
    }
    bool tilingHere = false;
    for (const PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (engine && engine != m_snapEngine.data() && engine->isActiveOnScreen(screenId)) {
            tilingHere = true;
            break;
        }
    }
    const bool owed = tilingHere || (pending.modeUnknown && pending.snapFloat);
    if (!VirtualScreenId::samePhysical(pending.screenId, screenId) || !owed) {
        return false;
    }
    OutputSettleRow row;
    row.windowId = windowId;
    row.screenId = screenId;
    floatEvacuee(row, pending.snapFloat, pending.userFloating);
    return true;
}

bool WindowTracker::readoptOnArrival(const QString& windowId, const QString& screenId)
{
    // The belt behind the effect's own skip: a window announced on the output
    // it is parked for, after an effect reload lost the records that would
    // have classified it, goes back into its parked place.
    const auto it = m_evacuees->entries.constFind(shadowWindowId(windowId));
    if (it == m_evacuees->entries.constEnd()) {
        return false;
    }
    for (const EvacueeLedger::Entry& entry : it.value()) {
        if (VirtualScreenId::samePhysical(entry.physicalId, screenId)) {
            return readoptEvacuee(windowId, screenId, entry.physicalId);
        }
    }
    return false;
}

void WindowTracker::dropPlacesOfRemovedActivities()
{
    const QStringList activities = m_activityManager ? m_activityManager->activities() : QStringList();
    if (m_service && !activities.isEmpty()) {
        m_service->forgetUserFloatsOfOtherActivities(activities);
    }
}

void WindowTracker::dropParkedOutsideSpan(const QString& windowId, const PhosphorEngine::DesktopSpan& span)
{
    takeWaitingPlaces(windowId);
    const QString canonical = shadowWindowId(windowId);
    if (!span.known || !m_evacuees->entries.contains(canonical)) {
        return;
    }
    // A desktop or activity the window left while away is a move: its parked
    // context there goes (F689, memory_clears_on_move).
    const QList<PhosphorEngine::PlacementEngineBase*> engines = registeredEngines();
    // A record that still names the monitor would give the places that end here again.
    const auto record = m_service ? m_service->placementStore().peekExact(canonical) : std::nullopt;
    const QString recorded = record ? VirtualScreenId::extractPhysicalId(record->screenId) : QString();
    QList<PhosphorEngine::PlacementEngineBase*> told;
    if (!recorded.isEmpty() && !outputConnected(m_service->screenManager(), recorded)) {
        std::ranges::copy_if(engines, std::back_inserter(told), [&](const auto* engine) {
            return engine && engine->hasParked(canonical, recorded);
        });
    }
    const int desktops = m_virtualDesktopManager ? m_virtualDesktopManager->desktopCount() : 0;
    for (int desktop = 1; desktop <= desktops; ++desktop) {
        if (span.coversDesktop(desktop)) {
            continue;
        }
        for (PhosphorEngine::PlacementEngineBase* engine : engines) {
            if (engine) {
                engine->dropParked(canonical, QString(), desktop, QString());
            }
        }
    }
    if (m_activityManager && !span.activity.isEmpty()) {
        for (const QString& activity : m_activityManager->activities()) {
            if (span.coversActivity(activity)) {
                continue;
            }
            for (PhosphorEngine::PlacementEngineBase* engine : engines) {
                if (engine) {
                    engine->dropParked(canonical, QString(), 0, activity);
                }
            }
        }
    }
    // Only the engines that lost their last place. A float that the user made in another mode stays in the record.
    for (const PhosphorEngine::PlacementEngineBase* engine : std::as_const(told)) {
        if (engine->hasParked(canonical, recorded)) {
            continue;
        }
        PhosphorEngine::PlacementEngineBase::forgetRecordedUserFloats(
            m_service, canonical, engine->engineId(), [&span](const PhosphorEngine::PlacementStateKey& key) {
                return !span.coversKey(key);
            });
        const auto left = m_service->placementStore().peekExact(canonical);
        const PhosphorEngine::EngineSlot slot = left ? left->slotFor(engine->engineId()) : PhosphorEngine::EngineSlot{};
        if (slot.placeByContext.isEmpty() && slot.state != PhosphorEngine::WindowPlacement::stateFloating()) {
            m_service->releaseEngineSlot(canonical, engine->engineId());
        }
    }
    // An output with nothing parked left is retired from the ledger.
    QList<EvacueeLedger::Entry>& entries = m_evacuees->entries[canonical];
    for (auto it = entries.begin(); it != entries.end();) {
        const bool stillParked = std::any_of(engines.cbegin(), engines.cend(), [&](auto* engine) {
            return engine && engine->hasParked(canonical, it->physicalId);
        });
        if (stillParked) {
            ++it;
            continue;
        }
        Q_EMIT parkDropped(windowId, it->outputUuid);
        it = entries.erase(it);
    }
    if (entries.isEmpty()) {
        m_evacuees->entries.remove(canonical);
    }
    writeWaitingPlaces(canonical);
}

void WindowTracker::dropEvacueeParks(const QString& windowId)
{
    const QString canonical = shadowWindowId(windowId);
    m_evacuees->evacueeFloatPending.remove(canonical);
    m_evacuees->placedAfterEvacuation.remove(canonical);
    const auto it = m_evacuees->entries.find(canonical);
    if (it == m_evacuees->entries.end()) {
        writeWaitingPlaces(canonical);
        return;
    }
    for (PhosphorEngine::PlacementEngineBase* engine : registeredEngines()) {
        if (engine) {
            engine->dropParked(canonical, QString(), 0, QString());
        }
    }
    for (const EvacueeLedger::Entry& entry : std::as_const(it.value())) {
        Q_EMIT parkDropped(windowId, entry.outputUuid);
    }
    m_evacuees->entries.erase(it);
    writeWaitingPlaces(canonical);
    qCInfo(lcDbusWindow) << "dropEvacueeParks:" << windowId << "touched, closed or gone while its output was away";
}

void WindowTracker::endWaitAtSnap(const QString& windowId, const PhosphorEngine::PlacementStateKey& key)
{
    const QString canonical = shadowWindowId(windowId);
    const QString physicalId = VirtualScreenId::extractPhysicalId(key.screenId);
    if (m_evacuees->adoptInProgress || !m_cachedSnapEngine->hasParked(canonical, physicalId)) {
        return;
    }
    placeWithoutUser([&] {
        m_cachedSnapEngine->dropParkedBeside(canonical, key);
        const bool seated = m_cachedSnapEngine->readoptParked(canonical, physicalId, physicalId);
        retireSeatedEntries(windowId, physicalId, seated);
    });
    captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
}

void WindowTracker::noteEvacueeTouched(const QString& windowId, const QString& placedOnScreen)
{
    if (m_evacuees->adoptInProgress) {
        return;
    }
    const QString canonical = shadowWindowId(windowId);
    const auto it = m_evacuees->entries.constFind(canonical);
    if (it == m_evacuees->entries.constEnd()) {
        return;
    }
    // A placement on the output it is parked for is its own return, not a touch.
    const bool onParkedOutput =
        !placedOnScreen.isEmpty() && std::any_of(it->cbegin(), it->cend(), [&](const EvacueeLedger::Entry& e) {
            return VirtualScreenId::samePhysical(e.physicalId, placedOnScreen);
        });
    if (onParkedOutput) {
        return;
    }
    // Added to a mark an earlier placement left, and only for outputs still
    // away: one already back has had its pull-back (F1107). KWin pulls its
    // windows back inside the Workspace::updateOutputs call that adds the
    // output, before any client hears of it, so a placement made once the
    // daemon sees the output lands after that pull-back (F1125).
    PhosphorScreens::ScreenManager* const mgr = m_service ? m_service->screenManager() : nullptr;
    QStringList awayOutputs = m_evacuees->placedAfterEvacuation.value(canonical);
    for (const EvacueeLedger::Entry& entry : it.value()) {
        if (!outputConnected(mgr, entry.physicalId) && !awayOutputs.contains(entry.physicalId)) {
            awayOutputs.append(entry.physicalId);
        }
    }
    leaveAbsentMonitors(windowId);
    if (!awayOutputs.isEmpty()) {
        m_evacuees->placedAfterEvacuation.insert(canonical, awayOutputs);
    }
}

void WindowTracker::clearEvacueeTouches()
{
    if (!m_evacuees) {
        return;
    }
    for (const QMetaObject::Connection& c : std::as_const(m_evacuees->touchConnections)) {
        disconnect(c);
    }
    m_evacuees->touchConnections.clear();
}

void WindowTracker::wireEvacueeTouches()
{
    clearEvacueeTouches();
    // A snap commit off the output a window is parked for is a daemon
    // placement while it was away (F686).
    if (m_cachedSnapEngine) {
        m_evacuees->touchConnections.append(
            connect(m_cachedSnapEngine, &PhosphorSnapEngine::SnapEngine::windowSnapStateChanged, this,
                    [this](const QString& windowId, const PhosphorProtocol::WindowStateEntry& state) {
                        if (state.changeType == QLatin1String("snapped")) {
                            noteEvacueeTouched(windowId, state.screenId);
                        }
                    }));
        m_evacuees->touchConnections.append(connect(m_cachedSnapEngine, &PhosphorSnapEngine::SnapEngine::snappedByUser,
                                                    this, &WindowTracker::endWaitAtSnap));
    }
    // A float verb on it: the engines announce user floats on this channel
    // only (the passive channel carries their own transitions). A minimize
    // or unminimize is a suspension float, not a placement, and KWin still
    // returns a window that was minimized while away.
    const auto connectFloatTouch = [this](PhosphorEngine::PlacementEngineBase* engine) {
        if (!engine) {
            return;
        }
        m_evacuees->touchConnections.append(connect(engine, &PhosphorEngine::PlacementEngineBase::windowFloatingChanged,
                                                    this,
                                                    [this](const QString& windowId, bool, const QString& screenId) {
                                                        if (m_service && m_service->isSuspensionFloat(windowId)) {
                                                            return;
                                                        }
                                                        noteEvacueeTouched(windowId, screenId);
                                                    }));
    };
    connectFloatTouch(m_snapEngine.data());
    connectFloatTouch(m_autotileEngine.data());
    connectFloatTouch(m_scrollEngine.data());
    for (const QPointer<PhosphorEngine::PlacementEngineBase>& engine : std::as_const(m_wiredCustomEngines)) {
        connectFloatTouch(engine.data());
    }
}

} // namespace PhosphorEngineRuntime
