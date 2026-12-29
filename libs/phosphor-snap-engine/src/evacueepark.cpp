// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The snap engine's evacuee park (see IPlacementEngine's evacuee park
// section). When an output disconnects, KWin moves its windows to another
// one; their zones and floats there are parked here before the removed-screen
// prune drops the stores, and an untouched window KWin brings back is
// re-seated from the park as a re-statement.

#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include "evacueepark_p.h"
#include "snapenginelogging.h"
#include <PhosphorEngine/IWindowRegistry.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>

#include <QSet>
#include <QStringList>

#include <algorithm>
#include <optional>

namespace PhosphorSnapEngine {

using PhosphorEngine::SnapIntent;
namespace VirtualScreenId = PhosphorIdentity::VirtualScreenId;

namespace {

/// @p screenId carried onto @p returnedPhysical, on the bare output when the
/// returned output no longer has that virtual screen.
QString translateOntoOutput(const QString& screenId, const QString& returnedPhysical,
                            PhosphorScreens::ScreenManager* mgr)
{
    const QString screen = VirtualScreenId::onOutput(screenId, returnedPhysical);
    return screen == returnedPhysical || !mgr || mgr->screenGeometry(screen).isValid() ? screen : returnedPhysical;
}

/// What @p ctx, parked for @p physicalScreenId, holds in the form of a record. A minimize is no place, but the zone
/// from before it is one.
PhosphorEngine::DesktopPlace placeOf(const ParkedSnapContext& ctx, const QString& physicalScreenId)
{
    QStringList zones = ctx.zoneIds;
    if (ctx.floating) {
        zones = VirtualScreenId::samePhysical(ctx.preFloatScreen, physicalScreenId) ? ctx.preFloatZones : QStringList{};
    }
    return {ctx.floating && !ctx.isMinimizeFloat, zones, !ctx.isUserFloat};
}

} // namespace

QStringList SnapEngine::parkOutput(const QString& physicalScreenId)
{
    if (physicalScreenId.isEmpty()) {
        return {};
    }
    if (!m_evacueePark) {
        m_evacueePark = std::make_unique<SnapEvacueePark>();
    }
    QHash<QString, QVector<ParkedSnapContext>>& parked = m_evacueePark->byOutput[physicalScreenId];
    QStringList windows;
    const auto& allStates = m_states.states();
    for (auto it = allStates.constBegin(); it != allStates.constEnd(); ++it) {
        SnapState* state = it.value();
        if (!state || it.key().screenId.isEmpty()
            || !VirtualScreenId::samePhysical(it.key().screenId, physicalScreenId)) {
            continue;
        }
        QStringList here = state->snappedWindows();
        for (const QString& windowId : state->floatingWindows()) {
            if (!here.contains(windowId)) {
                here.append(windowId);
            }
        }
        for (const QString& windowId : std::as_const(here)) {
            // A leftover in a store the window is not a member of is not
            // memory of a context it held.
            if (!m_states.hasMembership(windowId, it.key())) {
                continue;
            }
            if (!windows.contains(windowId)) {
                // A second park of the same output replaces the first.
                parked[windowId].clear();
                windows.append(windowId);
            }
            ParkedSnapContext ctx;
            ctx.key = it.key();
            ctx.zoneIds = state->zonesForWindow(windowId);
            ctx.floating = state->isFloating(windowId);
            ctx.isMinimizeFloat = state->isMinimizeFloat(windowId);
            ctx.isUserFloat = state->isUserFloat(windowId);
            ctx.isFrozenFloat = state->isFrozenFloat(windowId);
            ctx.preFloatZones = state->preFloatZones(windowId);
            ctx.preFloatScreen = state->preFloatScreen(windowId);
            ctx.autoSnapped = state->isAutoSnapped(windowId);
            parked[windowId].append(ctx);
            if (ctx.floating && !ctx.isFrozenFloat) {
                m_evacueePark->suppressFloatFalse.insert(windowId);
            }
        }
    }
    if (parked.isEmpty()) {
        m_evacueePark->byOutput.remove(physicalScreenId);
    }
    if (!windows.isEmpty()) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "SnapEngine::parkOutput:" << physicalScreenId << "parked" << windows.size() << "window(s)";
    }
    return windows;
}

bool SnapEngine::readoptParked(const QString& windowId, const QString& parkedPhysicalId,
                               const QString& returnedPhysicalId)
{
    if (!m_evacueePark || windowId.isEmpty() || returnedPhysicalId.isEmpty()) {
        return false;
    }
    auto outIt = m_evacueePark->byOutput.find(parkedPhysicalId);
    if (outIt == m_evacueePark->byOutput.end()) {
        return false;
    }
    const QString canonical = canonicalWindowId(windowId);
    const auto winIt = outIt->constFind(canonical);
    if (winIt == outIt->constEnd()) {
        return false;
    }
    const QVector<ParkedSnapContext> contexts = winIt.value();
    outIt->remove(canonical);
    if (outIt->isEmpty()) {
        m_evacueePark->byOutput.erase(outIt);
    }

    PhosphorScreens::ScreenManager* mgr = m_windowTracker ? m_windowTracker->screenManager() : nullptr;
    // Each context goes back into its OWN store. stateForWindowOnScreen pins
    // the activity in view, so a context parked under another activity landed
    // in the one showing and counted the window as a zone occupant there
    // (F1016). A move onto another screen re-homes first, as it does there.
    const auto seat = [this, &windowId, &canonical](const PhosphorEngine::PlacementStateKey& key) -> SnapState* {
        if (key.activity == currentActivity()) {
            return stateForWindowOnScreen(windowId, key.screenId, key.desktop);
        }
        if (const auto primary = m_states.windowKey(canonical); primary && primary->screenId != key.screenId) {
            migrateWindowToKey(windowId, key);
        }
        SnapState* state = ensureStateForKey(key);
        m_states.addMembership(canonical, key);
        return state;
    };
    // Whether the compositor shows the window on the desktop and activity in
    // view on the screen of @p key. A span that the registry does not know,
    // or a window on every desktop, counts as shown.
    const auto windowShownOn = [this, &windowId](const PhosphorEngine::PlacementStateKey& key) {
        const auto ctx = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
        const std::optional<QSet<int>> desktops = ctx ? ctx->desktopSet() : std::nullopt;
        if (!desktops) {
            return true;
        }
        const PhosphorEngine::PlacementStateKey shown = currentKeyForScreen(key.screenId);
        if (!desktops->contains(shown.desktop)) {
            return false;
        }
        const QStringList activities = !ctx->activities.isEmpty()
            ? ctx->activities
            : (ctx->activity.isEmpty() ? QStringList{} : QStringList{ctx->activity});
        return activities.isEmpty() || shown.activity.isEmpty() || activities.contains(shown.activity);
    };
    int seated = 0;
    // The zone of a window that was seated out of view in one context,
    // re-stated once the loop ends.
    struct HiddenRestatement
    {
        QStringList zoneIds;
        QString screen;
    };
    std::optional<HiddenRestatement> hiddenRestatement;
    QList<PhosphorEngine::WaitingPlace> unseated;
    // The user sees what the window gets on the desktop in view in snapping, so an
    // older place does not move it from there later. When another mode runs that
    // desktop, keep the snapping place in the record as frozen memory for a return
    // to snapping.
    const auto keepForLater = [&](const PhosphorEngine::PlacementStateKey& key, const ParkedSnapContext& ctx) {
        if (key != currentKeyForScreen(key.screenId)
            || !isContextModeSnapping(key.screenId, key.desktop, key.activity)) {
            unseated.append({key.screenId, {key.desktop, key.activity}, placeOf(ctx, parkedPhysicalId)});
        }
    };
    for (const ParkedSnapContext& ctx : contexts) {
        const QString screen = translateOntoOutput(ctx.key.screenId, returnedPhysicalId, mgr);
        const int desktop = ctx.key.desktop;
        const QString& activity = ctx.key.activity;
        const PhosphorEngine::PlacementStateKey key{screen, desktop, activity};
        // The context must still be snapping, and a zone must still be in the
        // layout it runs: a desktop flipped to tiling or given another layout
        // while the output was away gets nothing back. Nor does one where
        // snapping is switched off or disabled, or a window snapping now
        // leaves alone, as the desktop carry refuses them (F445, F1017).
        // The place of a context out of view waits in the record instead.
        // "Snapping" is the mode the context runs, as the daemon resolves it
        // (a tiling assignment with tiling off or disabled there snaps, an
        // opt-out tiling context does not), not its raw assignment (F1137).
        if (!isContextModeSnapping(screen, desktop, activity) || !snapsInContext(key)
            || isWindowExcluded(windowId, screen)) {
            keepForLater(key, ctx);
            continue;
        }
        const bool inView = key == currentKeyForScreen(screen);
        if (ctx.floating) {
            SnapState* state = seat(key);
            state->setFloatingOnScreen(windowId, screen, desktop);
            state->setMinimizeFloat(windowId, ctx.isMinimizeFloat);
            state->setUserFloat(windowId, ctx.isUserFloat);
            state->setFrozenFloat(windowId, false);
            // The home only when it was on this same output and its zones are
            // in the layout the context runs now.
            if (!ctx.preFloatZones.isEmpty() && VirtualScreenId::samePhysical(ctx.preFloatScreen, parkedPhysicalId)
                && PhosphorZones::LayoutUtils::contextLayoutHoldsZones(m_layoutManager, screen, desktop, activity,
                                                                       ctx.preFloatZones)) {
                state->addPreFloatZone(windowId, ctx.preFloatZones);
                state->addPreFloatScreen(windowId, translateOntoOutput(ctx.preFloatScreen, returnedPhysicalId, mgr));
            }
            if (inView && m_windowTracker) {
                m_windowTracker->setWindowFloating(windowId, true);
                Q_EMIT windowFloatingChanged(windowId, true, screen);
            }
        } else if (!ctx.zoneIds.isEmpty()
                   && PhosphorZones::LayoutUtils::contextLayoutHoldsZones(m_layoutManager, screen, desktop, activity,
                                                                          ctx.zoneIds)) {
            if (inView) {
                // A re-statement: no last-used, no focus.
                if (ctx.zoneIds.size() > 1) {
                    commitMultiZoneSnap(windowId, ctx.zoneIds, screen, SnapIntent::AutoReplaced, desktop);
                } else {
                    commitSnap(windowId, ctx.zoneIds.first(), screen, SnapIntent::AutoReplaced, desktop);
                }
                const QRect geo = m_windowTracker ? m_windowTracker->resolveZoneGeometry(ctx.zoneIds, screen) : QRect();
                if (geo.isValid()) {
                    Q_EMIT restatementGeometryRequested(windowId, geo.x(), geo.y(), geo.width(), geo.height(),
                                                        ctx.zoneIds.first(), screen);
                }
            } else {
                // Out of view: the assignment straight into that context's
                // store, as a cross-desktop handoff does, and its record,
                // which names the context's activity.
                SnapState* state = seat(key);
                if (ctx.zoneIds.size() > 1) {
                    state->assignWindowToZones(windowId, ctx.zoneIds, screen, desktop);
                } else {
                    state->assignWindowToZone(windowId, ctx.zoneIds.first(), screen, desktop);
                }
                if (m_windowTracker) {
                    if (auto placement = capturePlacementAtDesktop(windowId, desktop)) {
                        placement->virtualDesktop = desktop;
                        placement->activity = activity;
                        m_windowTracker->recordPlacement(std::move(*placement));
                    }
                }
                if (!windowShownOn(key)) {
                    hiddenRestatement = HiddenRestatement{ctx.zoneIds, screen};
                }
            }
        } else {
            keepForLater(key, ctx);
            continue;
        }
        if (ctx.autoSnapped) {
            seat(key)->markAsAutoSnapped(windowId);
        }
        ++seated;
    }
    // A window snapped only on a desktop out of view has its zone stated
    // too, as one in view has. While the output was away the compositor took
    // its snapped mark (title bar, border) and KWin moved and shrank it. The
    // assignment alone gives back neither. A zone apply marks the window
    // snapped again, and the compositor re-applies the zone when that desktop
    // is shown. A window seated in more contexts, or one shown on the screen, is
    // left to the context in view and to the membership pass.
    if (hiddenRestatement && seated == 1 && m_windowTracker) {
        const QRect geo = m_windowTracker->resolveZoneGeometry(hiddenRestatement->zoneIds, hiddenRestatement->screen);
        if (geo.isValid()) {
            Q_EMIT restatementGeometryRequested(windowId, geo.x(), geo.y(), geo.width(), geo.height(),
                                                hiddenRestatement->zoneIds.first(), hiddenRestatement->screen);
        }
    }
    keepUnseatedPlaces(canonical, unseated);
    if (!hasParked(canonical, QString())) {
        m_evacueePark->suppressFloatFalse.remove(canonical);
        m_globals->setFloating(canonical, false);
    }
    if (seated > 0) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine) << "SnapEngine::readoptParked:" << canonical << "re-seated from"
                                                 << parkedPhysicalId << "on" << returnedPhysicalId;
    }
    return seated > 0;
}

void SnapEngine::keepUnseatedPlaces(const QString& windowId, const QList<PhosphorEngine::WaitingPlace>& places)
{
    using PhosphorEngine::WindowPlacement;
    const auto own = m_windowTracker ? m_windowTracker->placementStore().peekExact(windowId) : std::nullopt;
    const auto isPlace = [](const PhosphorEngine::WaitingPlace& waiting) {
        return waiting.context.desktop >= 1 && (waiting.place.isFloat || !waiting.place.zoneIds.isEmpty());
    };
    const auto first = std::ranges::find_if(places, isPlace);
    if (!own || first == places.cend()) {
        return;
    }
    // A record has the places of one screen, and the window is on this one again. What the engines said of the other
    // screen is not the state here.
    const QList<PhosphorEngine::PlacementStateKey> held = m_states.membershipsForWindow(windowId);
    const auto isBack = std::ranges::find_if(held, [&](const PhosphorEngine::PlacementStateKey& key) {
        return std::ranges::contains(places, key.screenId, &PhosphorEngine::WaitingPlace::screenId);
    });
    const QString screenId = isBack == held.cend() ? first->screenId : isBack->screenId;
    if (own->screenId != screenId) {
        WindowPlacement returned;
        returned.windowId = own->windowId;
        returned.appId = own->appId;
        returned.screenId = screenId;
        returned.virtualDesktop = first->context.desktop;
        returned.activity = first->context.activity;
        PhosphorEngine::EngineSlot released;
        released.state = WindowPlacement::stateReleased();
        for (const QString& engine : own->engines.keys()) {
            returned.engines.insert(engine, released);
        }
        returned.engines.insert(engineId(), released);
        m_windowTracker->recordPlacement(std::move(returned));
    }
    for (const PhosphorEngine::WaitingPlace& waiting : places) {
        if (isPlace(waiting) && waiting.screenId == screenId) {
            m_windowTracker->recordPlace(windowId, engineId(), screenId, waiting.context, waiting.place);
        }
    }
}

void SnapEngine::dropParked(const QString& windowId, const QString& physicalScreenId, int desktop,
                            const QString& activity)
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return;
    }
    const QString canonical = canonicalWindowId(windowId);
    auto& byOutput = m_evacueePark->byOutput;
    for (auto outIt = byOutput.begin(); outIt != byOutput.end();) {
        if (!physicalScreenId.isEmpty() && outIt.key() != physicalScreenId) {
            ++outIt;
            continue;
        }
        if (auto winIt = outIt->find(canonical); winIt != outIt->end()) {
            QVector<ParkedSnapContext>& contexts = winIt.value();
            contexts.erase(std::remove_if(contexts.begin(), contexts.end(),
                                          [desktop, &activity](const ParkedSnapContext& ctx) {
                                              return (desktop == 0 || ctx.key.desktop == desktop)
                                                  && (activity.isEmpty() || ctx.key.activity == activity);
                                          }),
                           contexts.end());
            if (contexts.isEmpty()) {
                outIt->erase(winIt);
            }
        }
        outIt = outIt->isEmpty() ? byOutput.erase(outIt) : std::next(outIt);
    }
    if (!hasParked(windowId, QString())) {
        m_evacueePark->suppressFloatFalse.remove(canonical);
    }
}

void SnapEngine::dropParkedBeside(const QString& windowId, const PhosphorEngine::PlacementStateKey& key)
{
    const QString physicalId = VirtualScreenId::extractPhysicalId(key.screenId);
    if (!hasParked(windowId, physicalId)) {
        return;
    }
    PhosphorScreens::ScreenManager* const mgr = m_windowTracker ? m_windowTracker->screenManager() : nullptr;
    dropParkedContextsOf(*m_evacueePark, physicalId, canonicalWindowId(windowId), [&](const ParkedSnapContext& ctx) {
        return translateOntoOutput(ctx.key.screenId, physicalId, mgr) != key.screenId
            || (ctx.key.desktop == key.desktop && ctx.key.activity == key.activity);
    });
}

bool SnapEngine::hasParked(const QString& windowId, const QString& physicalScreenId) const
{
    if (!m_evacueePark || windowId.isEmpty()) {
        return false;
    }
    const QString canonical = canonicalWindowId(windowId);
    for (auto outIt = m_evacueePark->byOutput.cbegin(); outIt != m_evacueePark->byOutput.cend(); ++outIt) {
        if ((physicalScreenId.isEmpty() || outIt.key() == physicalScreenId) && outIt->contains(canonical)) {
            return true;
        }
    }
    return false;
}

bool SnapEngine::hasActiveParkedFloat(const QString& windowId, const QString& physicalScreenId) const
{
    if (!m_evacueePark || windowId.isEmpty() || physicalScreenId.isEmpty()) {
        return false;
    }
    const auto outIt = m_evacueePark->byOutput.constFind(physicalScreenId);
    if (outIt == m_evacueePark->byOutput.cend()) {
        return false;
    }
    const auto winIt = outIt->constFind(canonicalWindowId(windowId));
    if (winIt == outIt->cend()) {
        return false;
    }
    return std::ranges::any_of(winIt.value(), [](const ParkedSnapContext& ctx) {
        return ctx.floating && !ctx.isFrozenFloat;
    });
}

bool SnapEngine::hasActiveParkedUserFloat(const QString& windowId, const QString& physicalScreenId) const
{
    if (!m_evacueePark || windowId.isEmpty() || physicalScreenId.isEmpty()) {
        return false;
    }
    const auto outIt = m_evacueePark->byOutput.constFind(physicalScreenId);
    if (outIt == m_evacueePark->byOutput.cend()) {
        return false;
    }
    const auto winIt = outIt->constFind(canonicalWindowId(windowId));
    if (winIt == outIt->cend()) {
        return false;
    }
    return std::ranges::any_of(winIt.value(), [](const ParkedSnapContext& ctx) {
        return ctx.floating && !ctx.isMinimizeFloat && ctx.isUserFloat && !ctx.isFrozenFloat;
    });
}

QList<PhosphorEngine::WaitingPlace> SnapEngine::parkedPlaces(const QString& windowId,
                                                             const QString& physicalScreenId) const
{
    QList<PhosphorEngine::WaitingPlace> places;
    if (!m_evacueePark) {
        return places;
    }
    const auto contexts = m_evacueePark->byOutput.value(physicalScreenId).value(canonicalWindowId(windowId));
    for (const ParkedSnapContext& ctx : contexts) {
        const PhosphorEngine::DesktopPlace place = placeOf(ctx, physicalScreenId);
        if (ctx.key.desktop >= 1 && (place.isFloat || !place.zoneIds.isEmpty())) {
            places.append(
                {.screenId = ctx.key.screenId, .context = {ctx.key.desktop, ctx.key.activity}, .place = place});
        }
    }
    return places;
}

void SnapEngine::restoreParked(const QString& windowId, const QString& physicalScreenId,
                               const QList<PhosphorEngine::WaitingPlace>& places)
{
    const auto isPlace = [](const PhosphorEngine::WaitingPlace& waiting) {
        return waiting.place.isFloat || !waiting.place.zoneIds.isEmpty();
    };
    if (windowId.isEmpty() || physicalScreenId.isEmpty() || !std::ranges::any_of(places, isPlace)) {
        return;
    }
    if (!m_evacueePark) {
        m_evacueePark = std::make_unique<SnapEvacueePark>();
    }
    QVector<ParkedSnapContext>& contexts = m_evacueePark->byOutput[physicalScreenId][canonicalWindowId(windowId)];
    for (const PhosphorEngine::WaitingPlace& waiting : places) {
        ParkedSnapContext ctx;
        ctx.key = {waiting.screenId, waiting.context.desktop, waiting.context.activity};
        if (!isPlace(waiting) || std::ranges::contains(contexts, ctx.key, &ParkedSnapContext::key)) {
            continue;
        }
        if (waiting.place.isFloat) {
            ctx.floating = true;
            ctx.isUserFloat = !waiting.place.isUnchosen;
            ctx.preFloatZones = waiting.place.zoneIds;
            ctx.preFloatScreen = waiting.screenId;
        } else {
            ctx.zoneIds = waiting.place.zoneIds;
        }
        contexts.append(ctx);
    }
}

} // namespace PhosphorSnapEngine
