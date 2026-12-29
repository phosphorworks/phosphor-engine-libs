// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Per-desktop membership for snapping: which of a screen's desktops a window
// may hold its own zone assignment on.
//
// The third arm of the same change the scroll and tile engines carry, and the
// one that differs most. Those engines PLACE a window, so adopting one into a
// desktop means inserting it into that desktop's layout. Snapping places a
// window only when the user drops it into a zone or when it moves to another
// desktop (the carry below), so adoption here only grants the window a store
// of its own on the desktop in view. What it buys is that the next snap writes
// THERE instead of overwriting the zone the window occupies on the desktop it
// came from, which is what made a sticky window share one zone across every
// desktop.
//
// An adopted membership starts with no data of its own. The one exception is
// a zone the durable record remembers for that desktop: a window snapped there
// that lost the live store to a mode handoff gets that zone back (the adopt
// arm of applyMembershipWork). Otherwise the window reads as neither snapped
// nor floating there for this engine until the user snaps or floats it there
// or a carry brings a zone or a float. Float is per store in snapping, the
// same way it is per engine across modes, so a window floated on desktop 1 is
// not floating on desktop 2.
//
// A switch puts a window shown on several desktops back where the desktop
// entered has it: the re-apply at the end of applyMembershipWork re-states
// its zone there, or its float.
//
// The eviction in stateForWindowOnScreen is the other half: it spares stores
// the window is a member of, so the two assignments coexist instead of the
// newer one wiping the older.

#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorSnapEngine/INavigationStateProvider.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/IWindowRegistry.h>
#include <PhosphorEngine/OwnWorkspaceHoldLookup.h>
#include <PhosphorEngine/ScreenRename.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>

#include "pendingcarries_p.h"
#include "snapenginelogging.h"

#include <QHash>
#include <QList>
#include <QRect>
#include <QSet>
#include <QString>
#include <QVector>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace PhosphorSnapEngine {

using PhosphorEngine::DesktopSpan;
using PhosphorEngine::MembershipReconcileResult;
using PhosphorEngine::PlacementStateKey;

void SnapEngine::installContextResolver()
{
    // Without this the container's primary resolution falls back to a window's
    // FIRST membership, so a window snapped on desktop 1 and then on desktop 2
    // resolves to desktop 1's store both times — and the second snap overwrites
    // the first rather than living beside it. The global-scalar holder sits
    // under the empty key and is never a membership, so it is unaffected.
    m_states.setContextKeyResolver([this](const QString& screenId) {
        return currentKeyForScreen(screenId);
    });
}

QString SnapEngine::recordedActivity(const PhosphorEngine::WindowPlacement& record) const
{
    const QString now = currentActivity();
    return now.isEmpty() ? record.activity : now;
}

PhosphorEngine::DesktopSpan SnapEngine::spanOfWindow(const PhosphorEngine::WindowDesktopContext& window)
{
    DesktopSpan span;
    span.sticky = window.sticky.value_or(false);
    span.desktops = span.sticky ? QSet<int>{} : window.desktopSet().value_or(QSet<int>{});
    span.known = span.sticky || !span.desktops.isEmpty();
    span.activity = window.activity;
    span.activities = window.activities;
    return span;
}

void SnapEngine::takeOtherPlaces(const QString& rawWindowId, const PhosphorEngine::WindowPlacement& record,
                                 const PlacementStateKey& shown)
{
    // The caller gives the window the place where it shows, and holds it there.
    // The others go into their stores now: the occupancy of their zones counts
    // on each desktop, and a switch to one finds the place.
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto window = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    DesktopSpan span = window ? spanOfWindow(*window) : DesktopSpan{};
    if (!span.known) {
        // Nothing tells where the window is not (F263).
        span.sticky = true;
        span.known = true;
    }
    PhosphorEngine::WindowPlacement here = record;
    here.screenId = shown.screenId;
    // The older form names no activity, and can be the record of another window. Its zones count in the one of @p
    // shown, and go along from there when the window is in another one.
    const bool isOlderForm = here.slotFor(engineId()).placeByContext.isEmpty();
    if (isOlderForm) {
        here.activity = shown.activity;
    }
    RecordedPlaces places = recordedKeys(here, span);
    // The place of a desktop that the window is not on ends, so that a later
    // capture does not revive it. A desktop with another layout keeps its
    // place in the record: the user may switch that layout back (#1104).
    places.removeIf([&](const auto& entry) {
        const int desktop = entry.first.desktop;
        if (span.coversDesktop(desktop)) {
            return entry.first == shown
                || !(isOlderForm ? canHoldPlace(windowId, entry.first, entry.second) : span.coversKey(entry.first));
        }
        forgetPlace(windowId, entry.first, span);
        return true;
    });
    takePlaces(windowId, places, span);
}

void SnapEngine::forgetPlace(const QString& windowId, const PlacementStateKey& key, const DesktopSpan& span)
{
    if (!m_windowTracker) {
        return;
    }
    // A window that left the desktop left it in all activities.
    const bool isOnDesktop = span.coversDesktop(key.desktop);
    m_windowTracker->forgetDesktopZones(windowId, engineId(), key.desktop,
                                        isOnDesktop ? std::optional(key.activity) : std::nullopt);
    m_windowTracker->forgetUserFloats(
        windowId, engineId(), [&key, isOnDesktop](const PhosphorEngine::DesktopContext& context) {
            return context.desktop == key.desktop && (!isOnDesktop || context.activity == key.activity);
        });
}

bool SnapEngine::canHoldPlace(const QString& windowId, const PlacementStateKey& key,
                              const PhosphorEngine::DesktopPlace& place) const
{
    if (!snapsInContext(key) || isWindowExcludedAt(windowId, key.screenId, key.desktop)
        || (!place.isFloat && place.zoneIds.isEmpty())) {
        return false;
    }
    if (!isContextModeSnapping(key.screenId, key.desktop, key.activity)) {
        return false;
    }
    return place.isFloat
        || PhosphorZones::LayoutUtils::contextLayoutHoldsZones(m_layoutManager, key.screenId, key.desktop, key.activity,
                                                               place.zoneIds);
}

void SnapEngine::restorePlace(const QString& windowId, const PlacementStateKey& key,
                              const PhosphorEngine::DesktopPlace& place)
{
    SnapState* const state = ensureStateForKey(key);
    if (!state) {
        return;
    }
    if (place.isFloat) {
        state->setFloatingOnScreen(windowId, key.screenId, key.desktop);
        state->setUserFloat(windowId, !place.isUnchosen);
        if (!place.zoneIds.isEmpty()) {
            state->addPreFloatZone(windowId, place.zoneIds);
            state->addPreFloatScreen(windowId, key.screenId);
        }
    } else {
        state->assignWindowToZones(windowId, place.zoneIds, key.screenId, key.desktop);
    }
    qCInfo(lcSnapEngine) << "Restored the recorded" << (place.isFloat ? "float" : "zone(s)") << "of" << windowId
                         << "on desktop" << key.desktop << "of" << key.screenId;
}

bool SnapEngine::holdsOnlyBeside(const QString& windowId, const PlacementStateKey& key) const
{
    const QList<PlacementStateKey> held = m_states.membershipsForWindow(canonicalWindowId(windowId));
    return !held.isEmpty() && std::ranges::all_of(held, [&key](const PlacementStateKey& other) {
        return other.screenId == key.screenId && other != key;
    });
}

struct SnapEngine::PendingMembership
{
    QString windowId;
    QList<PlacementStateKey> stale;
    bool adopt = false;
    /// Snapping holds the window nowhere, and its record names a place here.
    bool isFromRecord = false;
    /// Where the window is NOW, so the pass can re-home a snap it is taking
    /// off a desktop rather than only letting go of it.
    DesktopSpan span;
};

namespace {

/// The desktops a window leaving @p sourceDesktop could carry its snap to:
/// the ones its span still covers, lowest number first so the choice does not
/// ride on QSet iteration order. Each one is planned on its own (CarryPlan);
/// on the ordinary move there is exactly one. 0 excludes nothing (an activity
/// move lands on the desktop it left, in the activity in view).
///
/// A sticky or unknown span yields none. Neither describes a window that has
/// moved off a desktop, and both reach this pass through paths that release
/// nothing.
QList<int> carryDestinationDesktops(const DesktopSpan& span, int sourceDesktop)
{
    QList<int> destinations;
    if (!span.known || span.sticky) {
        return destinations;
    }
    for (const int desktop : span.desktops) {
        if (desktop >= 1 && desktop != sourceDesktop) {
            destinations.append(desktop);
        }
    }
    std::sort(destinations.begin(), destinations.end());
    return destinations;
}

/// A zone set on one destination desktop: the window's own there (kept), or
/// the slot the carry gives it.
struct ZoneLanding
{
    int desktop = 0;
    QStringList zones;
    QRect rect;
    bool kept = false;
};

/// What a window gets in an activity that is not in view.
struct HiddenPlace
{
    PlacementStateKey key;
    PhosphorEngine::DesktopPlace place;
    bool isMinimizeFloat = false;
};

/// One window's share of a desktop carry (ledger-pass37 EJ), planned before
/// the release wipes the stores it reads.
struct CarryPlan
{
    bool sourceFloating = false; // the window floated in a store the plan read
    QSet<int> floatSourced; // destinations planned from a store it floated in
    std::optional<PhosphorEngine::ZoneAssignmentEntry> applied; // the one apply, through the batch
    QList<std::pair<int, QStringList>> silentZones; // pinned per-key writes, no apply
    QList<int> floats; // float bit and residence
    QSet<int> minimizeFloats; // the floats that a minimize made
    QSet<int> userFloats; // the floats that the user made with a command
    QHash<int, QStringList> preFloats; // a suspension float's pre-float slot
    QSet<int> wrote; // desktops given state
    bool zoneAfter = false; // a zone remains on this screen
    bool keptOrWrote = false;
    int statedDesktop = 0; // the desktop whose state the window is stated in (0: none)
    bool statedFloating = false;
    bool statedZoned = false;
    QList<HiddenPlace> hiddenPlaces; // a move to an activity not in view
};

/// What a carried window needs once the batch has run.
struct CarryAfter
{
    QString windowId;
    int recordDesktop = 0; // the desktop its record is refreshed at (0: none)
    std::optional<bool> floatStatement;
    bool focus = false;
};

} // namespace

QList<PlacementStateKey> SnapEngine::staleContexts(const QString& windowId, const QString& screenId,
                                                   const DesktopSpan& span) const
{
    QList<PlacementStateKey> stale = m_states.membershipsForWindow(windowId);
    stale.removeIf([&](const PlacementStateKey& key) {
        return key.screenId != screenId || span.coversKey(key);
    });
    // The first one with a place gives it. What the user sees counts before the other activities.
    std::stable_partition(stale.begin(), stale.end(), [this](const PlacementStateKey& key) {
        return key.activity == currentActivity();
    });
    return stale;
}

void SnapEngine::collectMembershipWork(const QString& windowId, const QString& screenId,
                                       const PlacementStateKey& currentKey, const DesktopSpan& span,
                                       QList<PendingMembership>& pending) const
{
    // An UNKNOWN span (the registry has not stamped a desktop for the window
    // yet) adopts nothing and releases nothing: reading it as "every desktop"
    // put windows into every desktop the user visited.
    if (!span.known) {
        return;
    }
    PendingMembership entry;
    entry.windowId = windowId;
    entry.span = span;
    entry.stale = staleContexts(windowId, screenId, span);
    entry.adopt = span.coversKey(currentKey) && !m_states.hasMembership(windowId, currentKey);
    if (entry.adopt || !entry.stale.isEmpty()) {
        pending.append(entry);
    }
}

MembershipReconcileResult SnapEngine::applyMembershipWork(const QString& screenId, const PlacementStateKey& currentKey,
                                                          const QList<PendingMembership>& pending,
                                                          const QString& onlyWindow,
                                                          const PhosphorEngine::DesktopSpanQuery& spanOf)
{
    MembershipReconcileResult result;
    // A window that is snapped on the desktop it is being moved OFF is MOVING,
    // not un-snapping: the compositor relocates it and changes nothing about
    // its geometry, so left alone it sits on the destination desktop at a rect
    // that belongs to the layout it came from — the "ghost layout" of
    // discussion #1104, reached by KWin's own move-to-desktop shortcut and by
    // a drop in the desktop overview. The daemon's own cross-desktop move
    // (tryCrossDesktopMove) answers this by keeping the zones the window holds
    // on the destination desktop, else landing it in the positionally-
    // equivalent zone of that desktop's layout; this is the same answer for
    // the moves it does not drive (a destination keeping its own zone or float
    // is re-stated, not overwritten). Collected here and emitted as ONE batch
    // after the loop, since the commit it goes through mutates the very stores
    // this loop walks.
    QVector<PhosphorEngine::ZoneAssignmentEntry> carried;
    QList<CarryAfter> after;
    // Windows this pass already placed or stated: the re-apply below leaves
    // them alone, so a window gets at most one apply per pass.
    QSet<QString> statedThisPass;
    // The whole span on a shared layout, its first zone's slot on another
    // (span_carry_kwin_desktop_move, F959). Mirrors
    // calculateResnapFromPreviousLayout's span policy.
    const auto slotFor = [this, &screenId](const QStringList& zones, int toDesktop,
                                           const QString& toActivity) -> std::pair<QStringList, QRect> {
        if (zones.isEmpty()) {
            return {};
        }
        // Asked of the zones and not of the layouts: the desktop that the window
        // leaves can have a new layout since the window got them (#1104).
        if (PhosphorZones::LayoutUtils::contextLayoutHoldsZones(m_layoutManager, screenId, toDesktop, toActivity,
                                                                zones)) {
            return {zones, m_windowTracker->resolveZoneGeometry(zones, screenId)};
        }
        const auto [zoneId, geometry] = resolveCrossDesktopZone(zones.first(), screenId, toDesktop, toActivity);
        if (zoneId.isEmpty()) {
            return {};
        }
        return {QStringList{zoneId}, geometry};
    };
    // Planned before the release below wipes the stores it reads.
    const auto planCarry = [this, &screenId, &currentKey,
                            &slotFor](const PendingMembership& entry) -> std::optional<CarryPlan> {
        if (!m_layoutManager || !m_windowTracker) {
            return std::nullopt;
        }
        // Snapping switched off, or a window snapping leaves alone, carries
        // nothing: the carry is a placement like any other (F445).
        if (snappingSwitchedOff() || isWindowExcluded(entry.windowId, screenId)) {
            return std::nullopt;
        }
        // A floating window carries its float: it keeps its frame, and floats
        // on the desktops it goes to (float_home_cross_desktop, F608); a
        // minimize suspension carries its pre-float slot too, so the restore
        // lands in the layout it arrives in (F953).
        CarryPlan plan;
        QStringList zones;
        QStringList preFloat;
        PlacementStateKey source;
        bool found = false;
        bool activityMove = false;
        bool isUserFloat = false;
        bool isMinimizeFloat = false;
        const bool intoView = entry.span.coversActivity(currentActivity());
        // What the window has in an activity out of view goes along at once, in
        // the layout that runs there. The first showing puts the window there.
        for (const PlacementStateKey& stale : entry.stale) {
            const SnapState* const state = m_states.stateForKey(stale);
            if (!state || !isContextModeSnapping(screenId, stale.desktop, stale.activity)) {
                continue;
            }
            QList<PhosphorEngine::DesktopContext> targets;
            if (entry.span.coversDesktop(stale.desktop)) {
                const QStringList activities =
                    entry.span.activities.isEmpty() ? QStringList{entry.span.activity} : entry.span.activities;
                for (const QString& activity : activities) {
                    if (!activity.isEmpty() && activity != currentActivity()) {
                        targets.append({stale.desktop, activity});
                    }
                }
            } else if (stale.activity != currentActivity() && entry.span.coversActivity(stale.activity)) {
                for (const int desktop : carryDestinationDesktops(entry.span, stale.desktop)) {
                    targets.append({desktop, stale.activity});
                }
            }
            const bool isFloating = state->isFloating(entry.windowId);
            const bool isMinimized = isFloating && state->isMinimizeFloat(entry.windowId);
            const QStringList from = isMinimized ? state->preFloatZones(entry.windowId)
                : isFloating                     ? QStringList{}
                                                 : state->zonesForWindow(entry.windowId);
            for (const PhosphorEngine::DesktopContext& target : std::as_const(targets)) {
                // Its own place there waits for the layout that has the zone.
                if (keepsPlaceInRecord(entry.windowId, {screenId, target.desktop, target.activity}, entry.stale)) {
                    continue;
                }
                const QStringList slot = slotFor(from, target.desktop, target.activity).first;
                if (isFloating || !slot.isEmpty()) {
                    plan.hiddenPlaces.append({{screenId, target.desktop, target.activity},
                                              {isFloating, slot, !state->isUserFloat(entry.windowId)},
                                              isMinimized});
                }
            }
        }
        for (const PlacementStateKey& stale : entry.stale) {
            const SnapState* state = m_states.stateForKey(stale);
            if (!state) {
                continue;
            }
            // A key can go stale because the window changed ACTIVITY rather
            // than desktop (DesktopSpan mismatches on either axis). A move
            // across both at once is left alone.
            const bool otherActivity = stale.activity != currentActivity();
            if (!intoView || (otherActivity && !entry.span.coversDesktop(stale.desktop))) {
                continue;
            }
            // A LIVE snap, not frozen memory, judged in the context it left.
            // A desktop that has since been given a tiling mode keeps its snap
            // assignments for a return to snapping, and the window was tiled
            // there, not snapped, when it moved: carrying that zone would place
            // a window on its own terms against the engine that was managing it.
            if (!isContextModeSnapping(screenId, stale.desktop, stale.activity)) {
                continue;
            }
            // Onto the same desktop of the activity in view, an activity move
            // is carried like a desktop move, under currentActivity(), which
            // is where the commit lands (F550).
            if (state->isFloating(entry.windowId)) {
                plan.sourceFloating = true;
                preFloat = state->preFloatZones(entry.windowId);
                isMinimizeFloat = state->isMinimizeFloat(entry.windowId);
                isUserFloat = state->isUserFloat(entry.windowId);
            } else {
                zones = state->zonesForWindow(entry.windowId);
                if (zones.isEmpty()) {
                    continue;
                }
            }
            source = stale;
            activityMove = otherActivity;
            found = true;
            break;
        }
        if (!found) {
            if (!plan.hiddenPlaces.isEmpty()) {
                return plan;
            }
            return std::nullopt;
        }
        // What the window held on one desktop of the context it left.
        struct CarrySource
        {
            bool floating = false;
            QStringList zones;
            QStringList preFloat;
            bool isMinimizeFloat = false;
            bool isUserFloat = false;
        };
        const CarrySource firstFound{plan.sourceFloating, zones, preFloat, isMinimizeFloat, isUserFloat};
        // An activity move plans each desktop from the store the window held
        // on that desktop of the activity it left: its own zone there, or its
        // float. The store found first above would otherwise decide for every
        // desktop it arrives on, so a window floating on one desktop and
        // snapped on another arrived floating on both, or snapped on both,
        // by the order its memberships were made in. A desktop it held
        // nothing on gets nothing.
        QHash<int, CarrySource> ownSources;
        if (activityMove) {
            for (const PlacementStateKey& stale : entry.stale) {
                if (stale.activity != source.activity || !entry.span.coversDesktop(stale.desktop)
                    || !isContextModeSnapping(screenId, stale.desktop, stale.activity)) {
                    continue;
                }
                const SnapState* state = m_states.stateForKey(stale);
                if (!state) {
                    continue;
                }
                if (state->isFloating(entry.windowId)) {
                    ownSources.insert(stale.desktop,
                                      {true, QStringList{}, state->preFloatZones(entry.windowId),
                                       state->isMinimizeFloat(entry.windowId), state->isUserFloat(entry.windowId)});
                    plan.sourceFloating = true;
                } else if (const QStringList held = state->zonesForWindow(entry.windowId); !held.isEmpty()) {
                    ownSources.insert(stale.desktop, {false, held, QStringList{}, false});
                }
            }
        }
        const auto sourceFor = [&ownSources, &firstFound](int desktop) -> const CarrySource& {
            const auto own = ownSources.constFind(desktop);
            return own != ownSources.constEnd() ? *own : firstFound;
        };
        QList<int> destinations = carryDestinationDesktops(entry.span, activityMove ? 0 : source.desktop);
        if (activityMove) {
            destinations.removeIf([&ownSources](int desktop) {
                return !ownSources.contains(desktop);
            });
        }
        const int viewDesktop = entry.span.coversKey(currentKey) ? currentKey.desktop : 0;
        QList<ZoneLanding> zoned;
        QSet<int> keptFloats;
        QList<int> noSlot;
        for (const int desktop : destinations) {
            const CarrySource& from = sourceFor(desktop);
            if (from.floating) {
                plan.floatSourced.insert(desktop);
            }
            // The very key the commit will write (stateForWindowOnScreen pins
            // {screen, desktop, currentActivity()}), so "what does it hold
            // over there" is asked of the store the carry would land in.
            const PlacementStateKey key{screenId, desktop, currentActivity()};
            if (const SnapState* there = m_states.stateForKey(key);
                there && holdsWindowInState(entry.windowId, there)) {
                // It keeps the state it has there (F611, F619).
                if (const QStringList own = there->zonesForWindow(entry.windowId); !own.isEmpty()) {
                    zoned.append({desktop, own, m_windowTracker->resolveZoneGeometry(own, screenId), true});
                    continue;
                }
                if (there->isFloating(entry.windowId)) {
                    keptFloats.insert(desktop);
                    continue;
                }
            }
            if (!isContextModeSnapping(screenId, desktop, currentActivity())) {
                continue; // tiling or scrolling owns the arrival on that desktop
            }
            // Its own place there waits for the layout that has the zone.
            if (keepsPlaceInRecord(entry.windowId, key, entry.stale)) {
                continue;
            }
            // A desktop the user disabled snapping on, or one running no
            // layout, takes nothing, like a desktop another mode owns (F445).
            if ((m_shouldRestorePredicate && !m_shouldRestorePredicate(screenId, desktop, currentActivity()))
                || !m_layoutManager->layoutForScreen(screenId, desktop, currentActivity())) {
                continue;
            }
            if (from.floating) {
                plan.floats.append(desktop);
                plan.wrote.insert(desktop);
                if (from.isUserFloat) {
                    plan.userFloats.insert(desktop);
                }
                if (from.isMinimizeFloat) {
                    plan.minimizeFloats.insert(desktop);
                    if (const QStringList mapped = slotFor(from.preFloat, desktop, currentActivity()).first;
                        !mapped.isEmpty()) {
                        plan.preFloats.insert(desktop, mapped);
                    }
                }
                continue;
            }
            const auto [slotZones, rect] = slotFor(from.zones, desktop, currentActivity());
            if (!slotZones.isEmpty() && rect.isValid()) {
                zoned.append({desktop, slotZones, rect, false});
                plan.wrote.insert(desktop);
            } else {
                noSlot.append(desktop);
            }
        }
        // A zone remains on this screen: one kept or given above, or one in a
        // membership the move did not take.
        const QList<PlacementStateKey> held = m_states.membershipsForWindow(entry.windowId);
        plan.zoneAfter = !zoned.isEmpty() || std::any_of(held.cbegin(), held.cend(), [&](const PlacementStateKey& key) {
            const SnapState* state =
                key.screenId == screenId && !entry.stale.contains(key) ? m_states.stateForKey(key) : nullptr;
            return state && !state->zonesForWindow(entry.windowId).isEmpty();
        });
        // Snapping over there, but its layout has no slot in this window's
        // position (zone 3 of a grid, moved onto a two-zone layout). A layout
        // switch answers that with the window's pre-snap geometry, and so does
        // this, on the desktop in view (F779), or on the first such desktop
        // when the window is visible on none here and keeps no zone (F535).
        // Any other such desktop takes nothing, so the zones the window holds
        // on its other desktops are left alone (F477).
        int restoreDesktop = 0;
        if (viewDesktop != 0 && noSlot.contains(viewDesktop)) {
            restoreDesktop = viewDesktop;
        } else if (viewDesktop == 0 && !noSlot.isEmpty() && !plan.zoneAfter) {
            restoreDesktop = noSlot.first();
        }
        std::optional<QRect> freeGeometry;
        if (restoreDesktop != 0) {
            freeGeometry = m_windowTracker->validatedUnmanagedGeometry(entry.windowId, screenId);
            if (!freeGeometry || !freeGeometry->isValid()) {
                qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: no equivalent zone and no pre-snap geometry for"
                                     << entry.windowId << "— it stays where the compositor left it";
                restoreDesktop = 0;
            } else {
                plan.wrote.insert(restoreDesktop);
            }
        }
        // At most one apply per window per pass. With a desktop in view it is
        // that desktop's: a slot given there, or the pre-snap rect; a zone or
        // float it keeps there is what it already shows, and a float given
        // there keeps its frame. Visible nowhere here, it is the lowest zone,
        // kept or given (a kept one is a re-statement the effect parks for the
        // hidden desktop, L11.11), else the pre-snap rect.
        int appliedAt = -1;
        for (int i = 0; i < zoned.size(); ++i) {
            const ZoneLanding& landing = zoned.at(i);
            const bool applicable = landing.rect.isValid()
                && (!landing.kept
                    || PhosphorZones::LayoutUtils::contextLayoutHoldsZones(m_layoutManager, screenId, landing.desktop,
                                                                           currentActivity(), landing.zones));
            if (viewDesktop != 0 ? (landing.desktop == viewDesktop && !landing.kept) : applicable) {
                appliedAt = i;
                break;
            }
        }
        if (appliedAt >= 0) {
            const ZoneLanding& landing = zoned.at(appliedAt);
            PhosphorEngine::ZoneAssignmentEntry assign;
            assign.windowId = entry.windowId;
            assign.targetZoneId = landing.zones.first();
            if (landing.zones.size() > 1) {
                assign.targetZoneIds = landing.zones;
            }
            assign.targetGeometry = landing.rect;
            assign.targetScreenId = screenId;
            // The destination desktop, not the one in view: the commit pins
            // the assignment to the context the window moved to.
            assign.virtualDesktop = landing.desktop;
            // The window's own slot carried along: a re-statement (F461).
            assign.restatement = true;
            plan.applied = assign;
        } else if (restoreDesktop != 0) {
            PhosphorEngine::ZoneAssignmentEntry restore;
            restore.windowId = entry.windowId;
            restore.targetZoneId = PhosphorEngine::RestoreSentinel;
            restore.targetGeometry = *freeGeometry;
            restore.targetScreenId = screenId;
            // Pinned: the batch's restore arm floats the window on this
            // desktop and leaves its zones on the others alone.
            restore.virtualDesktop = restoreDesktop;
            restore.restatement = true;
            plan.applied = restore;
        }
        // Every other slot is written into its store with no apply, the same
        // per-key write the seed and the adoption make.
        for (int i = 0; i < zoned.size(); ++i) {
            if (i != appliedAt && !zoned.at(i).kept) {
                plan.silentZones.append({zoned.at(i).desktop, zoned.at(i).zones});
            }
        }
        plan.keptOrWrote = !zoned.isEmpty() || !keptFloats.isEmpty() || !plan.wrote.isEmpty();
        // The desktop whose state the window is stated in: the one in view,
        // else the lowest that has state now.
        const auto hasState = [&](int desktop) {
            return keptFloats.contains(desktop) || plan.wrote.contains(desktop)
                || std::any_of(zoned.cbegin(), zoned.cend(), [desktop](const ZoneLanding& landing) {
                       return landing.desktop == desktop;
                   });
        };
        if (viewDesktop != 0) {
            plan.statedDesktop = hasState(viewDesktop) ? viewDesktop : 0;
        } else {
            for (const int desktop : destinations) {
                if (hasState(desktop)) {
                    plan.statedDesktop = desktop;
                    break;
                }
            }
        }
        if (plan.statedDesktop != 0) {
            const int stated = plan.statedDesktop;
            plan.statedFloating =
                keptFloats.contains(stated) || plan.floats.contains(stated) || stated == restoreDesktop;
            plan.statedZoned = std::any_of(zoned.cbegin(), zoned.cend(), [stated](const ZoneLanding& landing) {
                return landing.desktop == stated;
            });
        }
        return plan;
    };
    for (const PendingMembership& entry : pending) {
        const std::optional<CarryPlan> plan = planCarry(entry);
        const int viewDesktop = entry.span.coversKey(currentKey) ? currentKey.desktop : 0;
        // The window is being carried into the very context the adopt arm
        // below would restore a remembered zone in. The carry wins outright
        // (the user has just moved the window, so its slot is the one that
        // carries over), so the remembered restore would be a write nothing
        // keeps and a log line claiming a restore that did not stand.
        const bool carriedIntoCurrentContext = plan && viewDesktop != 0 && plan->wrote.contains(viewDesktop);
        // A move supersedes a float-back still owed.
        if (!entry.stale.isEmpty() && m_pendingCarries) {
            m_pendingCarries->owedFloatBacks.remove(entry.windowId);
        }
        for (const PlacementStateKey& stale : entry.stale) {
            if (SnapState* state = m_states.stateForKey(stale)) {
                // The zone assignment on a desktop the window has left is not
                // a float-back: it is still snapped on the desktops its span
                // does cover, so there is nothing to restore here.
                state->removeWindowData(entry.windowId);
            }
            m_states.removeMembership(entry.windowId, stale);
            takeUntold(m_pendingCarries.get(), entry.windowId, stale);
            // Forgetting a desktop has to be explicit: the store MERGES
            // zonesByDesktop, so a capture that simply stops naming this
            // desktop leaves the old zone on disk forever and a later restart
            // would resurrect the window onto a desktop it no longer occupies.
            // Through the tracker's wrapper, not the store: only the wrapper
            // marks the placements dirty, and a forget that stays in memory
            // never reaches disk — which is where this one has to land.
            forgetPlace(entry.windowId, stale, entry.span);
            if (plan && plan->zoneAfter) {
                // Not reported while a zone remains on this screen: the daemon
                // answers a release by telling the effect the window occupies
                // no zone.
                qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: moving" << entry.windowId << "off desktop"
                                     << stale.desktop << "of" << stale.screenId << "— it keeps a zone on this screen";
                continue;
            }
            result.released.append({entry.windowId, stale});
            qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: released" << entry.windowId << "from desktop"
                                 << stale.desktop << "of" << stale.screenId << "— its span no longer covers it";
        }
        // The plan read everything it needs from the source store, which the
        // release just emptied; a destination key is never a stale one.
        if (plan) {
            for (const auto& [desktop, zones] : std::as_const(plan->silentZones)) {
                stateForWindowOnScreen(entry.windowId, screenId, desktop)
                    ->assignWindowToZones(entry.windowId, zones, screenId, desktop);
            }
            for (const int desktop : std::as_const(plan->floats)) {
                SnapState* state = stateForWindowOnScreen(entry.windowId, screenId, desktop);
                state->setFloatingOnScreen(entry.windowId, screenId, desktop);
                state->setMinimizeFloat(entry.windowId, plan->minimizeFloats.contains(desktop));
                state->setUserFloat(entry.windowId, plan->userFloats.contains(desktop));
                if (const QStringList slot = plan->preFloats.value(desktop); !slot.isEmpty()) {
                    state->addPreFloatZone(entry.windowId, slot);
                    state->addPreFloatScreen(entry.windowId, screenId);
                }
            }
            for (const auto& [key, place, isMinimizeFloat] : std::as_const(plan->hiddenPlaces)) {
                const SnapState* const there = m_states.stateForKey(key);
                if ((!there || !holdsWindowInState(entry.windowId, there))
                    && canHoldPlace(entry.windowId, key, place)) {
                    restorePlace(entry.windowId, key, place);
                    m_states.stateForKey(key)->setMinimizeFloat(entry.windowId, isMinimizeFloat);
                    m_states.addMembership(entry.windowId, key);
                    addUntold(pendingCarriesOf(m_pendingCarries), entry.windowId, key);
                    // A capture can refuse the window while its screen tiles.
                    if (m_windowTracker && (!isMinimizeFloat || !place.zoneIds.isEmpty())) {
                        m_windowTracker->recordPlace(
                            entry.windowId, engineId(), screenId, {key.desktop, key.activity},
                            {place.isFloat && !isMinimizeFloat, place.zoneIds, place.isUnchosen});
                    }
                }
            }
        }
        if (entry.adopt) {
            // Membership, plus the zone the durable record remembers for this
            // desktop, if any. An unsnapped window on this desktop stays
            // unsnapped, and the store exists so that snapping it later lands
            // in ITS OWN assignment; but a window whose per-desktop map names
            // a zone here was snapped here and lost the live store to a mode
            // handoff (a screen that went to tiling and came back releases
            // every context it took), so its zone is put back and re-applied
            // below rather than waiting for the user to snap it again.
            SnapState* state = ensureStateForKey(currentKey);
            m_states.addMembership(entry.windowId, currentKey);
            // Not for a window snapping leaves alone, which the carry refuses
            // too (F445, F340).
            if (state && m_windowTracker && !carriedIntoCurrentContext && snapsInContext(currentKey)
                && !isWindowExcluded(entry.windowId, screenId) && state->zonesForWindow(entry.windowId).isEmpty()) {
                if (const auto rec = m_windowTracker->placementStore().peekExact(entry.windowId)) {
                    const PhosphorEngine::EngineSlot slot = rec->slotFor(engineId());
                    const PhosphorEngine::DesktopContext here{currentKey.desktop, recordedActivity(*rec)};
                    // The places are those of the screen of the record.
                    PhosphorEngine::DesktopPlace place{false, slot.zonesByDesktop.value(here.desktop)};
                    if (rec->screenId == screenId) {
                        place = slot.placeIn(here).value_or(PhosphorEngine::DesktopPlace{false, slot.zonesIn(here)});
                    }
                    // Only into the layout this desktop runs NOW: the zone
                    // was assigned under whatever layout the desktop had
                    // when the window snapped there, and the layout may have
                    // been switched since (discussion #1104).
                    if ((place.isFloat || !place.zoneIds.isEmpty())
                        && canHoldPlace(entry.windowId, currentKey, place)) {
                        restorePlace(entry.windowId, currentKey, place);
                        if (entry.isFromRecord) {
                            // The other desktops too, so that a change of the window's desktops finds them.
                            addUntold(pendingCarriesOf(m_pendingCarries), entry.windowId, currentKey);
                            takeOtherPlaces(entry.windowId, *rec, currentKey);
                        }
                    } else if (!place.zoneIds.isEmpty()) {
                        qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: not restoring" << entry.windowId
                                             << "to remembered zone(s)" << place.zoneIds << "on desktop"
                                             << currentKey.desktop << "— not in the layout that desktop runs";
                    }
                }
            }
            result.adopted.append({entry.windowId, currentKey});
            qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: adopted" << entry.windowId << "into desktop"
                                 << currentKey.desktop << "of" << currentKey.screenId;
        }
        // Carried nowhere, and snapping holds no zone or float of the window on
        // this screen any more: a record that still says snapped lets go of its
        // snap slot. A single-desktop window's zone lives in the flat slot,
        // which the per-desktop forget above never touches, and a later
        // snapping pass or a restart would read it back as the zone of the
        // desktop it moved to (F624). Where snapping has no membership left,
        // every other state goes too.
        if (!(plan && plan->keptOrWrote) && !entry.stale.isEmpty() && m_windowTracker) {
            const QString screen = entry.stale.first().screenId;
            const QList<PlacementStateKey> left = m_states.membershipsForWindow(entry.windowId);
            const bool isHeld = std::any_of(left.cbegin(), left.cend(), [&](const PlacementStateKey& key) {
                const SnapState* const state = key.screenId == screen ? m_states.stateForKey(key) : nullptr;
                return state && (state->isFloating(entry.windowId) || !state->zonesForWindow(entry.windowId).isEmpty());
            });
            const bool isMember = std::any_of(left.cbegin(), left.cend(), [&screen](const PlacementStateKey& key) {
                return key.screenId == screen;
            });
            const auto own = m_windowTracker->placementStore().peekExact(entry.windowId);
            const bool saysSnapped =
                own && own->slotFor(engineId()).state == PhosphorEngine::WindowPlacement::stateSnapped();
            if (!isMember || (!isHeld && saysSnapped)) {
                m_windowTracker->releaseSlotKeepingPlaces(entry.windowId, engineId());
            }
        }
        if (!plan || !plan->keptOrWrote) {
            continue;
        }
        CarryAfter carry;
        carry.windowId = entry.windowId;
        if (plan->applied) {
            carried.append(*plan->applied);
            statedThisPass.insert(entry.windowId);
        }
        // The batch's restore arm records its own float; any other write
        // refreshes the record once, at the desktop the window is stated in.
        const bool restoring = plan->applied && plan->applied->targetZoneId == PhosphorEngine::RestoreSentinel;
        if (plan->applied && !restoring) {
            carry.recordDesktop = plan->applied->virtualDesktop;
        } else if (!restoring && !plan->wrote.isEmpty()) {
            carry.recordDesktop = plan->wrote.contains(plan->statedDesktop)
                ? plan->statedDesktop
                : *std::min_element(plan->wrote.cbegin(), plan->wrote.cend());
        }
        // The float state the effect shows is that of the desktop the window
        // is stated in. A batch entry states its own (the commit, the restore
        // arm). A kept or carried float says so here, and so does a kept zone
        // after a float source, whose float the release ended before any
        // commit could see it (F776).
        if (!plan->applied && plan->statedFloating) {
            carry.floatStatement = true;
        } else if (plan->sourceFloating && plan->statedZoned) {
            carry.floatStatement = false;
        }
        // Nothing told the zone of a window that the record gave back, so the end
        // of its float is not the whole statement.
        const bool isZoneUntold = carry.floatStatement == false
            && hasUntold(m_pendingCarries.get(), entry.windowId,
                         PlacementStateKey{screenId, plan->statedDesktop, currentKey.activity});
        if (carry.floatStatement && !isZoneUntold) {
            statedThisPass.insert(entry.windowId);
        }
        // A float kept on a desktop out of view, by a window that was snapped
        // (a floating source keeps its frame): no apply goes now (EJ), and its
        // frame stands on the zone it left, so the float-back is owed for that
        // desktop's first showing (F780). So is the restore arm's float onto
        // such a desktop: its apply reaches a suspended client, which drops a
        // grow (F1019). A shrink that landed moved the frame, and the debt
        // lapses on the showing. The source asked is the owed desktop's own.
        const int owedDesktop = restoring ? plan->applied->virtualDesktop : plan->statedDesktop;
        if ((restoring || (!plan->applied && plan->statedFloating)) && !plan->floatSourced.contains(owedDesktop)
            && viewDesktop == 0 && m_navState) {
            if (const QRect frame = m_navState->frameGeometry(entry.windowId); frame.isValid()) {
                pendingCarriesOf(m_pendingCarries)
                    .owedFloatBacks.insert(entry.windowId,
                                           {PlacementStateKey{screenId, owedDesktop, currentActivity()}, frame});
            }
        }
        // A window arriving on the desktop in view is an arrival, focused
        // like an open when "Focus new windows" is on (focus_new_windows_rule,
        // F564).
        carry.focus = entry.adopt && carriedIntoCurrentContext && !m_movesFromRecord;
        after.append(carry);
    }

    if (!carried.isEmpty()) {
        // Through the ordinary resnap batch, so a carried window gets the whole
        // commit — the assignment in the DESTINATION desktop's store (pinned by
        // the entry's virtualDesktop), zone occupancy, the effect's zone mirror
        // and the geometry itself. The float-back needs nothing more: the
        // batch's restore arm floats the window where it lands and records it
        // there. A pre-snap rect that grows the window rides the suspended-
        // client limitation the move-to-desktop shortcut has always had, which
        // leaves it where the compositor put it, and the shrink direction lands.
        qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: carrying" << carried.size()
                             << "window(s) into the layout of the desktop they moved to on" << screenId;
        emitBatchedResnap(carried);
    }
    for (const CarryAfter& carry : std::as_const(after)) {
        // Same record refresh the in-app cross-desktop move does: the store
        // would otherwise keep the desktop the window was moved off, and the
        // next login would restore it there. A carry onto a desktop nobody is
        // looking at needs no park request: the effect parks a window whose
        // zone apply lands on a hidden desktop and re-applies the zone when it
        // is shown, and a move request would have pinned a window on several
        // desktops to one.
        if (carry.recordDesktop >= 1 && m_windowTracker) {
            if (auto placement = capturePlacementAtDesktop(carry.windowId, carry.recordDesktop)) {
                placement->virtualDesktop = carry.recordDesktop;
                m_windowTracker->recordPlacement(std::move(*placement));
            } else {
                qCDebug(lcSnapEngine) << "reconcileDesktopMemberships: capturePlacement miss for" << carry.windowId
                                      << "— placement-store desktop not updated to" << carry.recordDesktop;
            }
        }
        if (carry.floatStatement) {
            Q_EMIT windowFloatingChanged(carry.windowId, *carry.floatStatement, screenId);
        }
        if (carry.focus) {
            if (auto* settings = snapSettings(); settings && settings->focusNewWindows()) {
                Q_EMIT activateWindowRequested(carry.windowId);
            }
        }
    }

    // A window that holds a zone in the context just entered AND a place in
    // another context is sitting at that context's geometry right now (it is
    // one window), so its own assignment here has to be re-applied. Only
    // those: the windows shown in no other context did not move, and
    // re-committing every one of them on every switch was churn the effect had
    // to absorb for nothing. Computed AFTER the arms above, not before: a
    // window adopted into this desktop by this very pass has to count. On a
    // restart that is the entire population — the membership map is rebuilt
    // from scratch, so every multi-desktop window is adopted here rather than
    // arriving already a member. On a per-window reconcile only that window:
    // the other windows did not move (F777).
    // Only on a screen this engine is active on: a screen a tiling engine
    // owns keeps its snap memberships as frozen memory for a return to
    // snapping, and re-committing them here would fight the tiling engine's
    // own placement on every desktop switch (seen live: the window bounced
    // between its tile and its old zone).
    // Not with snapping switched off or disabled in this context (F445), and
    // only zones the layout this context runs now holds: a hidden desktop's
    // layout may have changed since the window was snapped there (F982).
    QSet<QString> reapply;
    if (const SnapState* currentState =
            isActiveOnScreen(screenId) && snapsInContext(currentKey) ? m_states.stateForKey(currentKey) : nullptr) {
        // Another of the window's member stores holds a zone (@p zone) or the
        // float bit.
        const auto otherMembershipHolds = [this, &currentKey](const QString& windowId, bool zone) {
            const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
            return std::any_of(held.cbegin(), held.cend(), [&](const PlacementStateKey& key) {
                const SnapState* state = key == currentKey ? nullptr : m_states.stateForKey(key);
                return state && (zone ? state->isWindowSnapped(windowId) : state->isFloating(windowId));
            });
        };
        // The frame stands where management left it, not where the user put
        // it: on the zone rect of another of its desktops, or on the frame the
        // window last settled at under a zone or a tile. The settled frame
        // answers for a size-increment client that stops short of its zone
        // (F293) and for another mode's tile, which is no zone of this
        // engine's (F470).
        const auto frameLeftByManagement = [this, &screenId, &currentKey](const QString& windowId) {
            if (!m_navState) {
                return false;
            }
            const QRect frame = m_navState->frameGeometry(windowId);
            if (!frame.isValid()) {
                return false;
            }
            if (m_navState->isSettledManagedFrame(windowId, frame)) {
                return true;
            }
            if (!m_windowTracker) {
                return false;
            }
            const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
            return std::any_of(held.cbegin(), held.cend(), [&](const PlacementStateKey& key) {
                const SnapState* state = key == currentKey ? nullptr : m_states.stateForKey(key);
                const QStringList zones = state ? state->zonesForWindow(windowId) : QStringList{};
                return !zones.isEmpty() && m_windowTracker->resolveZoneGeometry(zones, screenId) == frame;
            });
        };
        // Whether the context (@p desktop, @p activity) of this screen runs a
        // mode other than snapping, hidden or not.
        const auto runsAnotherMode = [this, &screenId](int desktop, const QString& activity) {
            return !isContextModeSnapping(screenId, desktop, activity);
        };
        // Shown in a context besides this one: another desktop, or another
        // activity that runs another mode on one of the window's desktops. A
        // context another mode runs grants no new snap membership, so the
        // membership count alone misses a window another engine placed there
        // (#1151: back from a scrolling desktop, the window still stood at its
        // strip rect). An activity running snapping is no such context: it
        // grants a membership of its own when it shows the window. Counted
        // regardless of mode, a window on every activity read as shown
        // elsewhere in any session running activities, a single one included,
        // and every such window was re-committed or re-stated floating on
        // every plain desktop switch. A window on every activity is measured
        // against the activities this engine has been in, the only ones
        // another engine can have placed it in. Only on a screen-wide
        // pass, which a desktop switch, an activity switch and a returning
        // output's desktop seed run, each the end of a stay in another
        // context. A per-window pass answers an edit of the window's own
        // desktop set, which leaves it standing where the desktop in view put
        // it (F477).
        const auto shownElsewhere = [this, &spanOf, &onlyWindow, &currentKey,
                                     &runsAnotherMode](const QString& windowId) {
            if (!spanOf || !onlyWindow.isEmpty()) {
                return false;
            }
            const DesktopSpan span = spanOf(windowId);
            if (!span.known) {
                return false;
            }
            if (span.sticky || span.desktops.size() > 1) {
                return true;
            }
            if (currentKey.activity.isEmpty()) {
                return false;
            }
            // Every candidate, a named list's as well as an every-activity
            // window's, is measured against the activities this engine has
            // been in: one never entered cannot have had another engine
            // place the window there.
            const QStringList otherActivities = span.activities.size() > 1
                ? span.activities
                : (span.activity.isEmpty() ? m_enteredActivities.values() : QStringList{});
            return std::any_of(otherActivities.cbegin(), otherActivities.cend(), [&](const QString& activity) {
                return activity != currentKey.activity && m_enteredActivities.contains(activity)
                    && std::any_of(span.desktops.cbegin(), span.desktops.cend(), [&](int desktop) {
                           return runsAnotherMode(desktop, activity);
                       });
            });
        };
        const QStringList candidates = onlyWindow.isEmpty() ? m_states.trackedWindowIds() : QStringList{onlyWindow};
        for (const QString& windowId : candidates) {
            if (statedThisPass.contains(windowId) || !m_states.hasMembership(windowId, currentKey)) {
                continue;
            }
            const bool otherSnapMemberships = m_states.membershipsForWindow(windowId).size() >= 2;
            // Nothing told the state of a window that the record gave back.
            const bool isRestored = takeUntold(m_pendingCarries.get(), windowId, currentKey);
            if (!otherSnapMemberships && !isRestored && !shownElsewhere(windowId)) {
                continue;
            }
            // A window snapping leaves alone is neither put back nor stated,
            // as the carry refuses it (F445, F340).
            if (isWindowExcluded(windowId, screenId)) {
                continue;
            }
            QStringList zones = currentState->zonesForWindow(windowId);
            if (!zones.isEmpty() && isRestored && isWindowBusyForLateReclaim(windowId)) {
                // Undo the unannounced restorePlace so SnapState matches the
                // compositor and a second visit while busy does not yank the
                // window. The waiting zone stays in the placement record.
                if (SnapState* mutableState = m_states.stateForKey(currentKey)) {
                    mutableState->unassignWindow(windowId);
                }
                zones.clear();
            }
            if (!zones.isEmpty()) {
                // Shown elsewhere with no other snap store, a window whose
                // frame still stands on its zone here was not moved there, and
                // re-committing it on every switch would be churn (F36).
                bool standsOnItsZone = false;
                if (!otherSnapMemberships && !isRestored && m_navState && m_windowTracker) {
                    const QRect frame = m_navState->frameGeometry(windowId);
                    standsOnItsZone = frame.isValid() && frame == m_windowTracker->resolveZoneGeometry(zones, screenId);
                }
                if (!standsOnItsZone
                    && PhosphorZones::LayoutUtils::contextLayoutHoldsZones(
                        m_layoutManager, currentKey.screenId, currentKey.desktop, currentKey.activity, zones)) {
                    reapply.insert(windowId);
                }
                continue;
            }
            if (!onlyWindow.isEmpty()) {
                continue;
            }
            // Entering a context where the window floats, or holds nothing,
            // states that context: the effect keeps whatever the context it
            // came from said (F742, F778), and another mode there said tiled
            // (F35). The float statement is this store's own; the unsnap and
            // unfloat statements answer another snap store's zone or float, so
            // a window with no other snap store makes neither. The float-back
            // goes back on only when the frame stands where management left it
            // (F777); a frame elsewhere is the user's. A window that holds
            // nothing here stays where it stands (F778).
            const bool floating = currentState->isFloating(windowId);
            if (floating) {
                Q_EMIT windowFloatingChanged(windowId, true, screenId);
                // Such a window gets its place when the state ends.
                const bool isHiddenOrFilled = m_windowRegistry
                    && (m_windowRegistry->minimizedState(windowId).value_or(false)
                        || m_windowRegistry->fillsOutputState(windowId).value_or(false));
                if (!isHiddenOrFilled && m_windowTracker && frameLeftByManagement(windowId)) {
                    if (const auto back = m_windowTracker->validatedUnmanagedGeometry(windowId, screenId);
                        back && back->isValid()) {
                        Q_EMIT restatementGeometryRequested(windowId, back->x(), back->y(), back->width(),
                                                            back->height(), QString(), screenId);
                    }
                }
            } else if (otherMembershipHolds(windowId, /*zone=*/true)) {
                Q_EMIT windowSnapStateChanged(windowId,
                                              PhosphorProtocol::WindowStateEntry{windowId, QString(), screenId, false,
                                                                                 QStringLiteral("unsnapped"),
                                                                                 QStringList{}, false});
            }
            if (!floating && otherMembershipHolds(windowId, /*zone=*/false)) {
                Q_EMIT windowFloatingChanged(windowId, false, screenId);
            }
        }
        // The float-backs owed to this context now that it shows (F780): only
        // while the window still floats here and its frame has not moved since
        // the carry (a frame elsewhere is the user's). A minimized window keeps
        // its debt for a later showing.
        if (m_pendingCarries && m_navState && m_windowTracker) {
            auto& owed = m_pendingCarries->owedFloatBacks;
            for (auto it = owed.begin(); it != owed.end();) {
                const QString windowId = it.key();
                if (!(it->key == currentKey) || (!onlyWindow.isEmpty() && windowId != onlyWindow)
                    || (m_windowRegistry && m_windowRegistry->minimizedState(windowId).value_or(false))) {
                    ++it;
                    continue;
                }
                const QRect carriedFrame = it->frame;
                it = owed.erase(it);
                if (statedThisPass.contains(windowId) || !m_states.hasMembership(windowId, currentKey)
                    || !currentState->isFloating(windowId) || m_navState->frameGeometry(windowId) != carriedFrame
                    || isWindowExcluded(windowId, screenId)) {
                    continue;
                }
                if (const auto back = m_windowTracker->validatedUnmanagedGeometry(windowId, screenId);
                    back && back->isValid()) {
                    qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: re-stating the float-back of" << windowId
                                         << "kept floating on desktop" << currentKey.desktop << "while it was hidden";
                    Q_EMIT restatementGeometryRequested(windowId, back->x(), back->y(), back->width(), back->height(),
                                                        QString(), screenId);
                }
            }
        }
    }
    if (!reapply.isEmpty()) {
        // Scoped to this screen: the other outputs' assignments did not move,
        // and a whole-session resnap would fight whatever they are doing.
        qCInfo(lcSnapEngine) << "reconcileDesktopMemberships: re-applying" << reapply.size() << "window(s) on"
                             << screenId << "for desktop" << currentKey.desktop
                             << "— windows shown in another context are snapped here";
        // A re-statement batch: no "nothing to resnap" OSD on a desktop
        // switch, no Snap Assist (F461).
        QVector<PhosphorEngine::ZoneAssignmentEntry> entries = calculateResnapFromCurrentAssignments(screenId, reapply);
        for (PhosphorEngine::ZoneAssignmentEntry& entry : entries) {
            entry.restatement = true;
        }
        emitBatchedResnap(entries);
    }
    return result;
}

MembershipReconcileResult SnapEngine::reconcileDesktopMemberships(const QString& screenId,
                                                                  const PhosphorEngine::DesktopSpanQuery& spanOf)
{
    if (!spanOf || screenId.isEmpty()) {
        return {};
    }
    // A screen a tiling engine owns has no snap placements to grant: the
    // zones belong to its layout, and a membership minted here would be a
    // store nothing snaps into. The release arm still runs, so a window that
    // left a desktop of a screen that has since switched mode stops being an
    // occupant of its old zone there.
    const bool snapping = isActiveOnScreen(screenId);
    const PlacementStateKey currentKey = currentKeyForScreen(screenId);

    // Snapshot: the arms mutate the membership map and create stores.
    QList<PendingMembership> pending;
    for (const QString& windowId : m_states.trackedWindowIds()) {
        const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
        const bool onThisScreen = std::any_of(held.cbegin(), held.cend(), [&screenId](const auto& key) {
            return key.screenId == screenId;
        });
        if (!onThisScreen) {
            continue;
        }
        collectMembershipWork(windowId, screenId, currentKey, spanOf(windowId), pending);
        if (!snapping && !pending.isEmpty()) {
            pending.last().adopt = false;
            if (pending.last().stale.isEmpty()) {
                pending.removeLast();
            }
        }
    }
    // After a restart, a window that started on a tiling desktop is not known
    // here. Its record tells what it has on this one.
    if (snapping && m_windowTracker) {
        const QList<PhosphorEngine::WindowPlacement> records = m_windowTracker->placementStore().records();
        for (const PhosphorEngine::WindowPlacement& record : records) {
            if (record.screenId != screenId) {
                continue;
            }
            const QString windowId = canonicalWindowId(record.windowId);
            const PhosphorEngine::DesktopContext context{currentKey.desktop, recordedActivity(record)};
            if (!record.slotFor(engineId()).placeIn(context) || !m_states.membershipsForWindow(windowId).isEmpty()) {
                continue;
            }
            // One that is minimized waits until it shows. One that moved
            // while the host did not run, also to another screen, waits for
            // its restore or its next change.
            const DesktopSpan span = spanOf(windowId);
            if ((m_windowRegistry && m_windowRegistry->minimizedState(windowId).value_or(false))
                || hasLeftOneOf(recordedKeys(record, span), span)
                || (m_leftScreenPredicate && m_leftScreenPredicate(windowId, /*isVisit=*/true))) {
                continue;
            }
            // A closed window has no span, and nothing is adopted for it.
            const qsizetype before = pending.size();
            collectMembershipWork(windowId, screenId, currentKey, span, pending);
            if (pending.size() > before) {
                pending.last().isFromRecord = true;
            }
        }
    }
    return applyMembershipWork(screenId, currentKey, pending, QString(), spanOf);
}

MembershipReconcileResult SnapEngine::reconcileWindowMemberships(const QString& windowId,
                                                                 const PhosphorEngine::DesktopSpanQuery& spanOf)
{
    if (!spanOf || windowId.isEmpty()) {
        return {};
    }
    const QString canonical = canonicalWindowId(windowId);
    // A window is on exactly one screen: every membership shares it, and the
    // first one names it. An untracked window has no context to reconcile;
    // it gains its first membership when it is snapped or floated, and the
    // screen-wide pass on the next switch does the rest.
    QString screenId;
    for (const PlacementStateKey& key : m_states.membershipsForWindow(canonical)) {
        if (!key.screenId.isEmpty()) {
            screenId = key.screenId;
            break;
        }
    }
    if (screenId.isEmpty()) {
        return {};
    }
    const PlacementStateKey currentKey = currentKeyForScreen(screenId);
    QList<PendingMembership> pending;
    collectMembershipWork(canonical, screenId, currentKey, spanOf(canonical), pending);
    if (!isActiveOnScreen(screenId) && !pending.isEmpty()) {
        pending.last().adopt = false;
        if (pending.last().stale.isEmpty()) {
            pending.removeLast();
        }
    }
    return applyMembershipWork(screenId, currentKey, pending, canonical, spanOf);
}

void SnapEngine::rekeyMembershipsToRecordedScreens(const QString& physicalScreenId)
{
    if (physicalScreenId.isEmpty()) {
        return;
    }
    const QString prefix = physicalScreenId + PhosphorIdentity::VirtualScreenId::Separator;
    const auto onMonitor = [&](const QString& screenId) {
        return screenId == physicalScreenId || screenId.startsWith(prefix);
    };
    // A split or an un-split rewrites the screen VALUES in place and leaves
    // each store filed under the monitor's old id. Left there, the next
    // pinned commit on the new id reads as a move off the monitor
    // (stateForWindowOnScreen's cross-screen arm) and releases the window's
    // other desktops (F105). Each membership moves to the key for the screen
    // its store records, desktop and activity kept, with the zone carried
    // verbatim: nothing is released, and the caller's prune judges the zones
    // afterwards. Collected first, because ensureStateForKey creates stores.
    struct Rekey
    {
        QString windowId;
        PlacementStateKey from;
        PlacementStateKey to;
    };
    QList<Rekey> moves;
    // A membership whose store records no screen for the window (an adopted
    // one that holds nothing yet) has nothing of its own to go by. A window
    // is on exactly one screen, so it follows the screen its other
    // memberships record (F432); left under the old id, it could be the
    // primary a float lands in while the re-apply reads another store.
    QList<std::pair<QString, PlacementStateKey>> unrecorded;
    QHash<QString, QString> recordedScreenOf;
    m_states.forEachMembership([&](const QString& windowId, const PlacementStateKey& key) {
        if (!onMonitor(key.screenId)) {
            return;
        }
        const SnapState* state = m_states.stateForKey(key);
        if (!state) {
            return;
        }
        QString recorded = state->screenForWindow(windowId);
        if (recorded.isEmpty()) {
            recorded = state->preFloatScreen(windowId);
        }
        if (recorded.isEmpty()) {
            unrecorded.append({windowId, key});
            return;
        }
        if (!onMonitor(recorded)) {
            return;
        }
        recordedScreenOf.insert(windowId, recorded);
        if (recorded != key.screenId) {
            moves.append({windowId, key, PlacementStateKey{recorded, key.desktop, key.activity}});
        }
    });
    for (const auto& [windowId, key] : std::as_const(unrecorded)) {
        const QString screen = recordedScreenOf.value(windowId);
        if (!screen.isEmpty() && screen != key.screenId) {
            moves.append({windowId, key, PlacementStateKey{screen, key.desktop, key.activity}});
        }
    }
    for (const Rekey& move : moves) {
        SnapState* from = m_states.stateForKey(move.from);
        SnapState* to = ensureStateForKey(move.to);
        if (!from || !to) {
            continue;
        }
        from->migrateWindowTo(to, move.windowId, move.to.screenId);
        m_states.migrate(move.windowId, move.from, move.to);
        rekeyUntold(m_pendingCarries.get(), move.windowId, move.from, move.to);
    }
    if (!moves.isEmpty()) {
        qCInfo(lcSnapEngine) << "rekeyMembershipsToRecordedScreens:" << moves.size() << "membership(s) re-filed on"
                             << physicalScreenId;
    }
}

void SnapEngine::renameScreen(const QString& oldPhysicalId, const QString& newPhysicalId)
{
    if (oldPhysicalId.isEmpty() || newPhysicalId.isEmpty() || oldPhysicalId == newPhysicalId) {
        return;
    }
    // An EDID twin's identifier flip (F189): the facade has already rewritten
    // the screen values, and each store still filed under the old id would
    // read the next pinned commit as a move off the monitor. Same shape as
    // rekeyMembershipsToRecordedScreens: collected first, since
    // ensureStateForKey creates stores, and nothing is released.
    const QString oldPrefix = oldPhysicalId + PhosphorIdentity::VirtualScreenId::Separator;
    struct Rekey
    {
        QString windowId;
        PlacementStateKey from;
        PlacementStateKey to;
    };
    QList<Rekey> moves;
    m_states.forEachMembership([&](const QString& windowId, const PlacementStateKey& key) {
        QString to;
        if (key.screenId == oldPhysicalId) {
            to = newPhysicalId;
        } else if (key.screenId.startsWith(oldPrefix)) {
            to = newPhysicalId + key.screenId.mid(oldPhysicalId.size());
        } else {
            return;
        }
        moves.append({windowId, key, PlacementStateKey{to, key.desktop, key.activity}});
    });
    for (const Rekey& move : std::as_const(moves)) {
        SnapState* from = m_states.stateForKey(move.from);
        SnapState* to = ensureStateForKey(move.to);
        if (!from || !to) {
            continue;
        }
        from->migrateWindowTo(to, move.windowId, move.to.screenId);
        m_states.migrate(move.windowId, move.from, move.to);
    }
    // The carries that wait for a context of this screen follow it too.
    // Left under the old id, they wait for a context that never shows. They
    // are the zones that a window on its own workspace gets back and a
    // float-back owed on a hidden desktop.
    if (m_pendingCarries) {
        PhosphorEngine::renameOwnWorkspaceHoldScreen(m_pendingCarries->ownWorkspaceHolds, oldPhysicalId, newPhysicalId);
        for (OwedFloatBack& owed : m_pendingCarries->owedFloatBacks) {
            if (const QString renamed =
                    PhosphorEngine::screenIdAfterRename(owed.key.screenId, oldPhysicalId, newPhysicalId);
                !renamed.isEmpty()) {
                owed.key.screenId = renamed;
            }
        }
        for (QSet<PlacementStateKey>& keys : m_pendingCarries->untold) {
            QSet<PlacementStateKey> renamedKeys;
            renamedKeys.reserve(keys.size());
            for (PlacementStateKey key : std::as_const(keys)) {
                if (const QString renamed =
                        PhosphorEngine::screenIdAfterRename(key.screenId, oldPhysicalId, newPhysicalId);
                    !renamed.isEmpty()) {
                    key.screenId = renamed;
                }
                renamedKeys.insert(std::move(key));
            }
            keys = std::move(renamedKeys);
        }
    }
    // The output's per-output desktop and the last screen that had focus,
    // which navigation without a screen hint falls back to.
    m_context.renameScreen(oldPhysicalId, newPhysicalId);
    PhosphorEngine::renameScreenIdValue(m_lastActiveScreenId, oldPhysicalId, newPhysicalId);
    for (PendingOverflowMove& pending : m_pendingOverflowMoves) {
        PhosphorEngine::renameScreenIdValue(pending.sourceScreenId, oldPhysicalId, newPhysicalId);
        PhosphorEngine::renameScreenIdValue(pending.targetScreenId, oldPhysicalId, newPhysicalId);
    }
    if (!moves.isEmpty()) {
        qCInfo(lcSnapEngine) << "renameScreen:" << moves.size() << "membership(s) re-filed from" << oldPhysicalId
                             << "to" << newPhysicalId;
    }
}

bool SnapEngine::isWindowBusyForLateReclaim(const QString& windowId) const
{
    const QString canonical = canonicalWindowId(windowId);
    if (!m_interactiveDragWindow.isEmpty() && m_interactiveDragWindow == canonical) {
        return true;
    }
    if (m_windowRegistry
        && (m_windowRegistry->minimizedState(canonical).value_or(false)
            || m_windowRegistry->fillsOutputState(canonical).value_or(false))) {
        return true;
    }
    return false;
}

void SnapEngine::reclaimWaitingZonesForContexts(const QList<PlacementStateKey>& contexts)
{
    if (!m_windowTracker || !m_layoutManager || !m_windowRegistry || contexts.isEmpty() || snappingSwitchedOff()) {
        return;
    }
    if (m_desktopNumbersPredicate && !m_desktopNumbersPredicate()) {
        return;
    }
    const QList<PhosphorEngine::WindowPlacement> records = m_windowTracker->placementStore().records();
    if (records.isEmpty()) {
        return;
    }

    QVector<PhosphorEngine::ZoneAssignmentEntry> inViewBatch;
    for (const PlacementStateKey& key : contexts) {
        if (key.screenId.isEmpty() || key.desktop < 1) {
            continue;
        }
        if (!isContextModeSnapping(key.screenId, key.desktop, key.activity) || !snapsInContext(key)) {
            continue;
        }
        const bool inView = key == currentKeyForScreen(key.screenId);
        QSet<QString> claimed;
        for (const PhosphorEngine::WindowPlacement& record : records) {
            if (record.screenId != key.screenId || record.windowId.isEmpty()) {
                continue;
            }
            const QString windowId = canonicalWindowId(record.windowId);
            if (claimed.contains(windowId)) {
                continue;
            }
            const auto desktopCtx = m_windowRegistry->desktopContext(windowId);
            if (!desktopCtx) {
                continue;
            }
            const DesktopSpan span = spanOfWindow(*desktopCtx);
            if (!span.known || !span.coversKey(key)) {
                continue;
            }
            const QList<PlacementStateKey> held = m_states.membershipsForWindow(windowId);
            const bool heldOnOtherScreen = std::ranges::any_of(held, [&key](const PlacementStateKey& other) {
                return !other.screenId.isEmpty() && other.screenId != key.screenId;
            });
            if (heldOnOtherScreen) {
                continue;
            }
            if (m_leftScreenPredicate) {
                if (m_leftScreenPredicate(windowId, /*isVisit=*/false)) {
                    continue;
                }
            } else if (m_navState && m_windowTracker->screenManager()) {
                const QRect frame = m_navState->frameGeometry(windowId);
                if (frame.isValid()) {
                    const QString frameScreen = m_windowTracker->screenManager()->effectiveScreenAt(frame.center());
                    if (!frameScreen.isEmpty() && frameScreen != key.screenId) {
                        continue;
                    }
                }
            }
            const SnapState* state = m_states.stateForKey(key);
            if ((state && m_states.hasMembership(windowId, key)
                 && (state->isWindowSnapped(windowId) || state->isFloating(windowId)))
                || (m_globals && m_globals->isFloating(windowId))) {
                continue;
            }
            if (isWindowBusyForLateReclaim(windowId) || isWindowExcludedAt(windowId, key.screenId, key.desktop)) {
                continue;
            }
            const PhosphorEngine::EngineSlot slot = record.slotFor(engineId());
            const PhosphorEngine::DesktopContext here{key.desktop,
                                                      key.activity.isEmpty() ? recordedActivity(record) : key.activity};
            QStringList waitingZones;
            if (const auto storedPlace = slot.placeIn(here)) {
                if (storedPlace->isFloat) {
                    continue;
                }
                waitingZones = storedPlace->zoneIds;
            } else if (slot.placeByContext.isEmpty()
                       && (record.activity.isEmpty() || here.activity.isEmpty() || record.activity == here.activity)) {
                if (!slot.zonesByDesktop.isEmpty()) {
                    waitingZones = slot.zonesByDesktop.value(here.desktop);
                } else if (slot.state == PhosphorEngine::WindowPlacement::stateSnapped()
                           && (record.virtualDesktop == 0 || record.virtualDesktop == key.desktop)) {
                    waitingZones = slot.zoneIds;
                }
            }
            if (waitingZones.isEmpty()) {
                continue;
            }
            const PhosphorEngine::DesktopPlace place{false, waitingZones};
            if (!canHoldPlace(windowId, key, place)) {
                continue;
            }
            if (inView) {
                const QRect geo = m_windowTracker->resolveZoneGeometry(waitingZones, key.screenId);
                if (!geo.isValid()) {
                    continue;
                }
                claimed.insert(windowId);
                restorePlace(windowId, key, place);
                m_states.addMembership(windowId, key);
                takeUntold(m_pendingCarries.get(), windowId, key);
                PhosphorEngine::ZoneAssignmentEntry entry;
                entry.windowId = windowId;
                entry.targetZoneId = waitingZones.first();
                entry.targetZoneIds = waitingZones;
                entry.targetGeometry = geo;
                entry.targetScreenId = key.screenId;
                entry.virtualDesktop = key.desktop;
                entry.restatement = true;
                inViewBatch.append(std::move(entry));
            } else {
                claimed.insert(windowId);
                restorePlace(windowId, key, place);
                m_states.addMembership(windowId, key);
                addUntold(pendingCarriesOf(m_pendingCarries), windowId, key);
            }
            qCInfo(lcSnapEngine) << "reclaimWaitingZonesForContexts: reclaimed" << waitingZones << "for" << windowId
                                 << "on desktop" << key.desktop << "of" << key.screenId
                                 << (inView ? "(in view)" : "(hidden)");
        }
    }

    if (!inViewBatch.isEmpty()) {
        emitBatchedResnap(inViewBatch);
    }
}

void SnapEngine::clearWaitingZone(const QString& rawWindowId, const QString& screenHint)
{
    if (!m_windowTracker || rawWindowId.isEmpty()) {
        return;
    }
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto rec = m_windowTracker->placementStore().peekExact(windowId);
    if (!rec) {
        return;
    }
    QString screenId = screenHint;
    if (screenId.isEmpty() && m_navState && m_windowTracker->screenManager()) {
        const QRect frame = m_navState->frameGeometry(windowId);
        if (frame.isValid()) {
            screenId = m_windowTracker->screenManager()->effectiveScreenAt(frame.center());
        }
    }
    if (screenId.isEmpty()) {
        screenId = rec->screenId;
    }
    if (screenId.isEmpty() || screenId != rec->screenId) {
        return;
    }
    const PlacementStateKey key = currentKeyForScreen(screenId);
    if (key.desktop < 1 || !isContextModeSnapping(key.screenId, key.desktop, key.activity)) {
        return;
    }
    const SnapState* state = m_states.stateForKey(key);
    if (state && m_states.hasMembership(windowId, key) && state->isWindowSnapped(windowId)) {
        return;
    }
    const PhosphorEngine::EngineSlot slot = rec->slotFor(engineId());
    const PhosphorEngine::DesktopContext here{key.desktop, recordedActivity(*rec)};
    const std::optional<PhosphorEngine::DesktopPlace> storedPlace = slot.placeIn(here);
    const bool legacyMatchesActivity =
        rec->activity.isEmpty() || here.activity.isEmpty() || rec->activity == here.activity;
    const bool hasLegacyWaitingPlace = slot.placeByContext.isEmpty() && legacyMatchesActivity
        && (!slot.zonesByDesktop.isEmpty()
                ? !slot.zonesByDesktop.value(here.desktop).isEmpty()
                : (slot.state == PhosphorEngine::WindowPlacement::stateSnapped() && !slot.zoneIds.isEmpty()
                   && (rec->virtualDesktop == 0 || rec->virtualDesktop == key.desktop)));
    const bool hasWaitingPlace =
        storedPlace ? (!storedPlace->isFloat && !storedPlace->zoneIds.isEmpty()) : hasLegacyWaitingPlace;
    if (!hasWaitingPlace) {
        return;
    }
    m_windowTracker->forgetDesktopZones(windowId, engineId(), key.desktop, here.activity);
    if (const auto after = m_windowTracker->placementStore().peekExact(windowId)) {
        const PhosphorEngine::EngineSlot afterSlot = after->slotFor(engineId());
        const bool noSnappedPlace =
            std::ranges::none_of(afterSlot.placeByContext, [](const PhosphorEngine::DesktopPlace& p) {
                return !p.isFloat && !p.zoneIds.isEmpty();
            });
        if (afterSlot.state == PhosphorEngine::WindowPlacement::stateSnapped() && noSnappedPlace
            && afterSlot.zonesByDesktop.isEmpty()) {
            m_windowTracker->releaseSlotKeepingPlaces(windowId, engineId());
        }
    }
    takeUntold(m_pendingCarries.get(), windowId, key);
    qCInfo(lcSnapEngine) << "clearWaitingZone: forgot waiting zone of" << windowId << "on desktop" << key.desktop
                         << "of" << key.screenId;
}

} // namespace PhosphorSnapEngine
