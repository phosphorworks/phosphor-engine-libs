// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QJsonArray>
#include <QJsonValue>
#include <QScopedValueRollback>
#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/ICrossSurfaceResolver.h>
#include <PhosphorEngine/OverflowTarget.h>
#include <PhosphorSnapEngine/ISnapSettings.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include "pendingcarries_p.h"
#include "snapenginelogging.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <tuple>
#include <utility>

namespace PhosphorSnapEngine {

using PhosphorEngine::SnapIntent;
using PhosphorEngine::SnapResult;

// ═══════════════════════════════════════════════════════════════════════════════
// windowOpened — delegates to resolveWindowRestore() and applies the result
// ═══════════════════════════════════════════════════════════════════════════════

// No daemon path calls this: the tiling adaptor's lifecycle engines are
// autotile and scrolling, and a snap window's open restore runs through the
// adaptor facade (SnapAdaptor::resolveWindowRestore) the KWin effect calls. The
// IPlacementEngine override stays for the interface's sake and for the tests.
void SnapEngine::windowOpened(const QString& windowId, const QString& screenId, int minWidth, int minHeight)
{
    Q_UNUSED(minWidth)
    Q_UNUSED(minHeight)

    if (windowId.isEmpty() || screenId.isEmpty()) {
        return;
    }

    // Guard: skip a window that is already snapped, so a second open never
    // double-assigns it.
    if (const SnapState* openState = stateForWindow(windowId); openState && openState->isWindowSnapped(windowId)) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine)
            << "SnapEngine::windowOpened: window" << windowId << "already snapped, skipping";
        return;
    }

    // The disabled-context gate lives inside resolveWindowRestore so the
    // direct D-Bus path (SnapAdaptor::resolveWindowRestore, used by the
    // KWin effect's per-window restore call) is covered by the same check
    // — see the predicate gate near the top of resolveWindowRestore below.
    SnapResult result = resolveWindowRestore(windowId, screenId, false);
    if (!result.shouldSnap) {
        return;
    }

    // Apply: mark as auto-snapped first so the flag persists through
    // commitSnap (AutoRestored intent leaves it alone). Then commit via
    // the unified orchestration — clear floating, assign to zone(s),
    // emit windowSnapStateChanged / windowFloatingClearedForSnap as
    // appropriate. When the result came from the placement store,
    // resolveWindowRestore already consumed (took) the record. Last-used-zone
    // update is skipped by AutoRestored intent.
    // Mark on the store the window is about to be committed into (result.screenId),
    // so the auto-snapped flag lives with the window's other per-screen state.
    // Pinned to the result's desktop (a background-desktop restore) so the
    // mark lands in the store the commit below writes into.
    stateForWindowOnScreen(windowId, result.screenId, result.virtualDesktop)->markAsAutoSnapped(windowId);
    const QStringList zoneIds = result.zoneIds.isEmpty() ? QStringList{result.zoneId} : result.zoneIds;
    if (zoneIds.size() > 1) {
        commitMultiZoneSnap(windowId, zoneIds, result.screenId, SnapIntent::AutoRestored, result.virtualDesktop);
    } else {
        commitSnap(windowId, zoneIds.first(), result.screenId, SnapIntent::AutoRestored, result.virtualDesktop);
    }

    // Emit geometry for KWin effect to apply
    Q_EMIT applyGeometryRequested(windowId, result.geometry.x(), result.geometry.y(), result.geometry.width(),
                                  result.geometry.height(), result.zoneId, result.screenId, false);

    qCInfo(PhosphorSnapEngine::lcSnapEngine)
        << "SnapEngine::windowOpened: snapped" << windowId << "to zone" << result.zoneId << "on" << result.screenId;
}

// ═══════════════════════════════════════════════════════════════════════════════
// resolveWindowRestore — WindowPlacementStore restore + auto-snap fallback chain
//
// A matched SnapToZone placement rule has highest priority: it overrides any
// remembered placement. It is APPLIED inside the WindowPlacementStore block, AFTER
// the store re-binds the window's record to the live id, so the rule decides WHERE
// the window snaps while the store still preserves its float-back geometry for a
// later Meta+F. With no rule, the store restores the snapped or floated record
// (snapping's two states); with neither, the fallback chain runs (2. empty zone,
// 3. last zone — the SnapToZone rule is chain level 1, matching the body's
// numbering), and a no-match window defaults to floated. Persisted session
// restore is served by the store block, not a chain level.
//
// Mostly decision logic: returns a SnapResult for the caller to apply geometry.
// Side effects: marks floated windows, but not a free one, floating
// (setFloatingOnScreen + windowFloatingChanged) on the floated-restore branch,
// the float-by-rule terminal and the no-match default; geometryRestoreRequested
// for the floated position restore; sizeRestoreRequested (via
// restoreFreeSizeForUnplaced) on a first-placement float verdict that does not
// move the window, so it gets its remembered free size back where it stands.
// The geometry and size emits precede windowFloatingChanged on every terminal:
// the effect's float handler releases first-frame suppression when no
// reposition is in flight, so the reposition has to be stamped first.
// The caller (windowOpened or WTA D-Bus facade) handles zone assignment and
// geometry application.
//
// Screen mode semantics (the reopen contract: restores happen where a window
// opens):
//   - A window opening on a screen another engine runs is that engine's; snap
//     restores nothing there.
//   - The window's OWN record (same instance) restores only on the virtual
//     screen it names. Recorded on any other screen, the window "left its
//     screen": nothing is restored, every engine slot of the record is
//     released, and no sibling record stands in.
//   - A FIFO record (another instance of the app) restores only on the opening
//     KWin output: on this very screen, or a SNAPPED record on another virtual
//     screen of the same output that also runs snapping. A FLOATED record is
//     screen-local: only on the screen it names.
//   - SnapToZone placement rules resolve on the window's CURRENT screen; a
//     screen constraint is a ScreenId match on the rule itself.
//   - The empty-zone (level 2) and last-zone (level 3) fallbacks target the
//     caller screen, so they run only when it is in snap mode, and never for a
//     window that left its screen (it takes the float default in place).
// ═══════════════════════════════════════════════════════════════════════════════

int SnapEngine::restoreDesktopFor(const QString& windowId, const PhosphorEngine::WindowPlacement& rec,
                                  const QString& restoreScreen) const
{
    // The desktop the window is actually being placed onto, which is not the
    // screen's current one when the compositor restores it onto a background
    // desktop: session restore puts each window back on its saved desktop,
    // and the registry has that stamped before this resolve runs. Reading the
    // screen instead granted the membership, stamped the assignment and
    // counted the zone occupancy on whatever desktop the user happened to be
    // looking at.
    const int screenDesktop = currentVirtualDesktopForScreen(restoreScreen);
    if (m_windowRegistry) {
        if (const auto ctx = m_windowRegistry->desktopContext(windowId)) {
            if (ctx->sticky.value_or(false)) {
                return screenDesktop; // on every desktop: the one in view is the one to apply
            }
            if (ctx->virtualDesktops.size() > 1) {
                return ctx->virtualDesktops.contains(screenDesktop) ? screenDesktop : ctx->virtualDesktops.first();
            }
            if (ctx->virtualDesktop > 0) {
                return ctx->virtualDesktop;
            }
        }
    }
    // No registry answer: a multi-desktop record's own desktop is the next
    // best witness, provided the record still names a zone there.
    if (rec.virtualDesktop >= 1 && rec.slotFor(engineId()).zonesByDesktop.contains(rec.virtualDesktop)) {
        return rec.virtualDesktop;
    }
    return screenDesktop;
}

namespace {
/// Whether @p window is in @p context. A window with no known desktop is in none.
bool isWindowIn(const PhosphorEngine::WindowDesktopContext& window, const PhosphorEngine::DesktopContext& context)
{
    const std::optional<QSet<int>> desktops = window.desktopSet();
    const bool isOnDesktop = window.sticky.value_or(false) || (desktops && desktops->contains(context.desktop));
    return isOnDesktop
        && (window.activity.isEmpty() || context.activity.isEmpty() || window.activity == context.activity
            || window.activities.contains(context.activity));
}

/// In a fixed order: the first membership answers for a window out of view, and its place goes along first.
QList<PhosphorEngine::DesktopContext>
sortedContexts(const QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace>& places)
{
    QList<PhosphorEngine::DesktopContext> contexts = places.keys();
    std::ranges::sort(contexts, {}, [](const PhosphorEngine::DesktopContext& context) {
        return std::tie(context.desktop, context.activity);
    });
    return contexts;
}

/// Whether @p place says something. One whose zone ended stays in the record as an empty entry.
bool isPlace(const PhosphorEngine::DesktopPlace& place)
{
    return place.isFloat || !place.zoneIds.isEmpty();
}

/// Whether @p slot has a zone in @p context.
bool hasZoneIn(const PhosphorEngine::EngineSlot& slot, const PhosphorEngine::DesktopContext& context)
{
    return !slot.zonesIn(context).isEmpty();
}

/// The places of @p record in snapping. An older program told a zone for each desktop, but no activity: they count in
/// that of the record.
QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace>
recordedPlaces(const PhosphorEngine::WindowPlacement& record)
{
    const PhosphorEngine::EngineSlot slot = record.slotFor(PhosphorEngine::WindowPlacement::snapEngineId());
    if (!slot.placeByContext.isEmpty()) {
        return slot.placeByContext;
    }
    QHash<PhosphorEngine::DesktopContext, PhosphorEngine::DesktopPlace> places;
    for (auto it = slot.zonesByDesktop.constBegin(); it != slot.zonesByDesktop.constEnd(); ++it) {
        places.insert({it.key(), record.activity}, {false, it.value()});
    }
    return places;
}
} // namespace

std::optional<PhosphorEngine::WindowPlacement> SnapEngine::recordOnItsScreen(const QString& windowId) const
{
    if (!m_windowTracker) {
        return std::nullopt;
    }
    auto own = m_windowTracker->placementStore().peekExact(windowId);
    // The state of an older program is not that of one known desktop, so the restore alone reads it.
    if (!own || own->screenId.isEmpty() || own->slotFor(engineId()).placeByContext.isEmpty()) {
        return std::nullopt;
    }
    // A monitor that is not connected is not one that the window left.
    const PhosphorScreens::ScreenManager* const screens = m_windowTracker->screenManager();
    const QList<PhosphorEngine::PlacementStateKey> held = m_states.membershipsForWindow(windowId);
    if ((screens && !screens->physicalScreenFor(own->screenId).isValid())
        || std::ranges::any_of(held, [&own](const PhosphorEngine::PlacementStateKey& key) {
               return key.screenId != own->screenId;
           })) {
        return std::nullopt;
    }
    return own;
}

std::optional<PhosphorEngine::WindowPlacement> SnapEngine::recordToTake(const QString& windowId) const
{
    auto own = isEnabled() ? recordOnItsScreen(windowId) : std::nullopt;
    return own && !isWindowExcluded(windowId, own->screenId) ? own : std::nullopt;
}

void SnapEngine::takeRecordedPlaces(const QString& rawWindowId, const PhosphorEngine::DesktopSpan& span)
{
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto own = recordOnItsScreen(windowId);
    // Only the restore judges a window on another screen that snapping holds nowhere.
    const bool isHeld = !m_states.membershipsForWindow(windowId).isEmpty();
    if (!own || !span.known
        || (!isHeld && m_leftScreenPredicate && m_leftScreenPredicate(windowId, /*isVisit=*/false))) {
        return;
    }
    if (!isEnabled() || isWindowExcluded(windowId, own->screenId)) {
        endLeftPlaces(windowId, span);
        return;
    }
    const RecordedPlaces places = recordedKeys(*own, span);
    if (!hasLeftOneOf(places, span)) {
        // A window that shows again gets its place now. Without one that it can have here, its restore decides.
        const auto here =
            std::ranges::find(places, currentKeyForScreen(own->screenId), &RecordedPlaces::value_type::first);
        if (isHeld || here == places.end() || !canHoldPlace(windowId, here->first, here->second)
            || (m_windowRegistry && m_windowRegistry->minimizedState(windowId).value_or(false))) {
            return;
        }
    }
    takePlaces(windowId, places, span);
}

SnapEngine::RecordedPlaces SnapEngine::recordedKeys(const PhosphorEngine::WindowPlacement& record,
                                                    const PhosphorEngine::DesktopSpan& span) const
{
    // A place without an activity counts in the activity that shows the window, else in its own one.
    const QString shown = span.coversActivity(currentActivity()) ? currentActivity() : span.activity;
    const QString counting = shown.isEmpty() ? record.activity : shown;
    const bool leftActivity = !record.activity.isEmpty() && !span.coversActivity(record.activity);
    const auto recorded = recordedPlaces(record);
    RecordedPlaces keys;
    for (const PhosphorEngine::DesktopContext& context : sortedContexts(recorded)) {
        const PhosphorEngine::DesktopPlace place = recorded.value(context);
        // As in EngineSlot::placeIn(), it counts only where the activity has none of its own.
        const bool isReplaced =
            context.activity.isEmpty() && !counting.isEmpty() && recorded.contains({context.desktop, counting});
        if (!isPlace(place) || isReplaced) {
            continue;
        }
        // While no activity is known, the stores have none for the last one.
        const bool isLast = currentActivity().isEmpty() && context.activity == record.activity && !leftActivity;
        const QString activity = context.activity.isEmpty() ? shown : isLast ? QString() : context.activity;
        keys.append({{record.screenId, context.desktop, activity}, place});
    }
    return keys;
}

bool SnapEngine::hasLeftOneOf(const RecordedPlaces& places, const PhosphorEngine::DesktopSpan& span)
{
    return span.known && !std::ranges::all_of(places, [&span](const auto& entry) {
               return span.coversKey(entry.first);
           });
}

void SnapEngine::takePlaces(const QString& windowId, const RecordedPlaces& places,
                            const PhosphorEngine::DesktopSpan& span)
{
    for (const auto& [key, place] : places) {
        // A member without a zone or a float has not got its place yet. The move itself judges a context that the
        // window left.
        const SnapState* const state = m_states.hasMembership(windowId, key) ? m_states.stateForKey(key) : nullptr;
        if (!(state && (state->isFloating(windowId) || state->isWindowSnapped(windowId)))
            && (!span.coversKey(key) || canHoldPlace(windowId, key, place))) {
            restorePlace(windowId, key, place);
            m_states.addMembership(windowId, key);
            pendingCarriesOf(m_pendingCarries).untold.insert(windowId);
        }
    }
}

bool SnapEngine::keepsPlaceInRecord(const QString& windowId, const PhosphorEngine::PlacementStateKey& key,
                                    const QList<PhosphorEngine::PlacementStateKey>& stale) const
{
    const auto own = m_windowTracker ? m_windowTracker->placementStore().peekExact(windowId) : std::nullopt;
    if (!own || own->screenId != key.screenId) {
        return false;
    }
    const PhosphorEngine::EngineSlot slot = own->slotFor(engineId());
    const PhosphorEngine::DesktopContext context{key.desktop, key.activity.isEmpty() ? own->activity : key.activity};
    const bool endsWithStale =
        !slot.placeByContext.contains(context) && std::ranges::any_of(stale, [&key](const auto& left) {
            return left.desktop == key.desktop;
        });
    const auto place = endsWithStale ? std::nullopt : slot.placeIn(context);
    if (!place || !isPlace(*place) || canHoldPlace(windowId, key, *place)) {
        return false;
    }
    // A zone whose layout is gone waits for nothing.
    return place->isFloat || !m_layoutManager
        || std::ranges::any_of(m_layoutManager->layouts(), [&place](const PhosphorZones::Layout* layout) {
               return PhosphorZones::LayoutUtils::layoutHoldsZones(layout, place->zoneIds);
           });
}

bool SnapEngine::waitsOutOfView(const QString& rawWindowId, const QString& screenId) const
{
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto own = recordOnItsScreen(windowId);
    const auto window = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    if (!own || own->screenId != screenId || !window) {
        return false;
    }
    const PhosphorEngine::DesktopSpan span = spanOfWindow(*window);
    if (!span.known || span.coversKey(currentKeyForScreen(screenId))) {
        return false;
    }
    return std::ranges::any_of(recordedKeys(*own, span), [&](const auto& entry) {
        return span.coversKey(entry.first) && keepsPlaceInRecord(windowId, entry.first, {});
    });
}

void SnapEngine::forgetDeclinedZones(const QString& rawWindowId, const QString& screenId)
{
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto own = m_windowTracker ? m_windowTracker->placementStore().peekExact(windowId) : std::nullopt;
    if (!isEnabled() || !own || own->screenId != screenId || !m_managedRestorePredicate) {
        return;
    }
    const PhosphorEngine::EngineSlot slot = own->slotFor(engineId());
    QSet<int> desktops(slot.zonesByDesktop.keyBegin(), slot.zonesByDesktop.keyEnd());
    for (auto it = slot.placeByContext.constBegin(); it != slot.placeByContext.constEnd(); ++it) {
        if (!it->isFloat && !it->zoneIds.isEmpty()) {
            desktops.insert(it.key().desktop);
        }
    }
    const bool isSnapped = slot.state == PhosphorEngine::WindowPlacement::stateSnapped();
    if ((desktops.isEmpty() && !isSnapped) || isWindowExcluded(windowId, screenId)
        || m_managedRestorePredicate(windowId)) {
        return;
    }
    for (const int desktop : std::as_const(desktops)) {
        m_windowTracker->forgetDesktopZones(windowId, engineId(), desktop);
    }
    // The state of a window that was minimized tells of a float with the zone.
    if (isSnapped || hasZoneIn(slot, {own->virtualDesktop, own->activity})) {
        m_windowTracker->releaseSlotKeepingPlaces(windowId, engineId());
    }
}

SnapEngine::RequestedPlaces SnapEngine::placesForRequest(const QString& rawWindowId, const QString& screenId,
                                                         PhosphorEngine::RestoreReason reason)
{
    const QString windowId = canonicalWindowId(rawWindowId);
    // Only a genuine open asks the setting. Where the window opens on a tiling desktop, in view or not, no restore of
    // snapping follows that ends the zones.
    if (const auto record = m_windowTracker ? m_windowTracker->placementStore().peekExact(windowId) : std::nullopt;
        record && reason == PhosphorEngine::RestoreReason::Open
        && (!isSnapModeScreen(screenId)
            || (m_layoutManager
                && m_layoutManager->modeForScreen(screenId, restoreDesktopFor(windowId, *record, screenId),
                                                  currentActivity())
                    != PhosphorZones::AssignmentEntry::Mode::Snapping))) {
        forgetDeclinedZones(windowId, screenId);
    }
    const auto own = recordToTake(windowId);
    const auto window = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    if (!own || own->screenId != screenId || !window) {
        return {};
    }
    const PhosphorEngine::DesktopSpan span = spanOfWindow(*window);
    RecordedPlaces places = recordedKeys(*own, span);
    const auto isZone = [](const auto& entry) {
        return !entry.second.isFloat;
    };
    // Only a genuine open asks the setting. The floats stay.
    if (reason == PhosphorEngine::RestoreReason::Open && std::ranges::any_of(places, isZone)
        && m_managedRestorePredicate && !m_managedRestorePredicate(windowId)) {
        for (const auto& [key, place] : std::as_const(places)) {
            if (!place.isFloat) {
                m_windowTracker->forgetDesktopZones(windowId, engineId(), key.desktop);
            }
        }
        places.removeIf(isZone);
    }
    return {places, span};
}

void SnapEngine::endLeftPlaces(const QString& rawWindowId, const PhosphorEngine::DesktopSpan& span)
{
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto own = recordOnItsScreen(windowId);
    if (!own || !span.known || (m_desktopNumbersPredicate && !m_desktopNumbersPredicate())) {
        return;
    }
    bool hasEnded = false;
    for (const auto& [key, place] : recordedKeys(*own, span)) {
        if (!span.coversKey(key)) {
            forgetPlace(windowId, key, span);
            hasEnded = true;
        }
    }
    if (!hasEnded || !m_states.membershipsForWindow(windowId).isEmpty()) {
        return;
    }
    // Without a place, the record reads as one of an older program, and the next request would take its state.
    const auto left = m_windowTracker->placementStore().peekExact(windowId);
    if (left && std::ranges::none_of(left->slotFor(engineId()).placeByContext, isPlace)) {
        m_windowTracker->releaseSlotKeepingPlaces(windowId, engineId());
    }
}

void SnapEngine::endLeftPlaces(const QString& rawWindowId)
{
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto window = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    if (window) {
        endLeftPlaces(windowId, spanOfWindow(*window));
    }
}

bool SnapEngine::moveFromRecordedPlaces(const QString& rawWindowId, const RequestedPlaces& requested)
{
    const QString windowId = canonicalWindowId(rawWindowId);
    const auto& places = requested.places;
    const PhosphorEngine::DesktopSpan& span = requested.span;
    if (!m_states.membershipsForWindow(windowId).isEmpty() || !hasLeftOneOf(places, span)) {
        return false;
    }
    takePlaces(windowId, places, span);
    // The window moved some time ago, so it is no arrival that takes the focus.
    const QScopedValueRollback movesFromRecord(m_movesFromRecord, true);
    reconcileWindowMemberships(windowId, [&span](const QString&) {
        return span;
    });
    const QList<PhosphorEngine::PlacementStateKey> held = m_states.membershipsForWindow(windowId);
    if (std::ranges::none_of(held, [&](const PhosphorEngine::PlacementStateKey& key) {
            const SnapState* const state = m_states.stateForKey(key);
            return state && (state->isFloating(windowId) || state->isWindowSnapped(windowId));
        })) {
        // No place went along. A float in the state of the record would come back at the next request.
        m_windowTracker->releaseSlotKeepingPlaces(windowId, engineId());
    }
    return true;
}

bool SnapEngine::holdOutOfView(const QString& rawWindowId, const QString& screenId, const RequestedPlaces& requested)
{
    // After a restart, a window can be on a desktop or in an activity that does
    // not show, or it shows on a desktop that tiles. Snapping holds it in the
    // contexts of its places, as it did before the restart, so a move of the
    // window finds them.
    const QString windowId = canonicalWindowId(rawWindowId);
    const PhosphorEngine::DesktopSpan& span = requested.span;
    if (!span.known
        || (isSnapModeScreen(screenId)
            && span.coversKey({screenId, currentVirtualDesktopForScreen(screenId), currentActivity()}))) {
        return false;
    }
    RecordedPlaces places = requested.places;
    places.removeIf([&span](const auto& entry) {
        return !span.coversKey(entry.first);
    });
    const auto own = m_windowTracker->placementStore().peekExact(windowId);
    if (places.isEmpty() || !own) {
        // The move took all of them. Snapping would give the window its place in the activity that shows.
        return !requested.places.isEmpty() && !span.coversActivity(currentActivity());
    }
    // On the desktop where it opens, the window can get its place at once.
    const PhosphorEngine::PlacementStateKey target{screenId, restoreDesktopFor(windowId, *own, screenId),
                                                   currentActivity()};
    if (std::ranges::contains(places, target, &RecordedPlaces::value_type::first) && isSnapModeScreen(screenId)
        && span.coversKey(target)
        && (!m_layoutManager
            || m_layoutManager->modeForScreen(screenId, target.desktop, target.activity)
                == PhosphorZones::AssignmentEntry::Mode::Snapping)) {
        return false;
    }
    takePlaces(windowId, places, span);
    return true;
}

SnapResult SnapEngine::resolveWindowRestore(const QString& windowId, const QString& screenId, bool sticky,
                                            PhosphorEngine::RestoreReason reason)
{
    if (windowId.isEmpty() || screenId.isEmpty()) {
        return SnapResult::noSnap();
    }

    // For a window that snapping does not place now. The record of a window on another screen waits.
    const auto endLeftPlacesHere = [&] {
        if (const auto record = recordOnItsScreen(canonicalWindowId(windowId));
            record && record->screenId == screenId) {
            endLeftPlaces(windowId);
        }
    };

    // Global snapping kill-switch. When the user turns snapping off entirely,
    // no window may be auto-snapped on open — not via SnapToZone placement rules,
    // session restore, empty-zone auto-assign, or last-used-zone. The screen-mode gate
    // below only covers autotile-mode screens; a screen still carrying a
    // Snapping-mode layout assignment would otherwise keep auto-snapping new
    // windows even with snapping globally disabled (discussion #461 item 2).
    if (!isEnabled()) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore:" << windowId << "snapping globally disabled, skipping";
        endLeftPlacesHere();
        return SnapResult::noSnap();
    }

    using PhosphorEngine::WindowPlacement;

    // Whether the RECORDED screen of a snapped record (its own screenId, or the
    // opening screen when unscreened) still runs snapping, asked in the LIVE
    // activity the restore keys its grant and seeds under (restoreActivity
    // below), whatever activity the record was captured under. (No layout
    // manager → permissive, matching the unit-test path.)
    const auto screenIsSnapping = [&](const QString& rec, int desktop) {
        return !m_layoutManager
            || m_layoutManager->modeForScreen(rec, desktop, currentActivity())
            == PhosphorZones::AssignmentEntry::Mode::Snapping;
    };
    const auto recordedSnapScreenIsSnapping = [&](const WindowPlacement& p) {
        if (p.slotFor(WindowPlacement::snapEngineId()).state != WindowPlacement::stateSnapped()) {
            return false;
        }
        const QString screen = p.screenId.isEmpty() ? screenId : p.screenId;
        // For the window's own record, the desktop where it opens counts.
        const bool isOwn = PhosphorIdentity::WindowId::sameWindowInstance(p.windowId, windowId);
        return screenIsSnapping(screen, isOwn ? restoreDesktopFor(windowId, p, screen) : p.virtualDesktop);
    };
    // A snapped record this open may restore: on the opening screen (or
    // unscreened) when that screen snaps, else only a FIFO record on another
    // virtual screen of the SAME output that snaps too (the reopen contract;
    // the shared predicate refuses the window's own record and other outputs).
    // A re-entry never re-snaps a window snap already tracks as floating.
    // A genuine open in the login phase may also take a sibling's record
    // snapped on another connected output (the login exception, #1381): KWin
    // opened the window on its fallback output, not where the user keeps it.
    const bool loginOpen =
        reason == PhosphorEngine::RestoreReason::Open && m_loginPhasePredicate && m_loginPhasePredicate();
    const auto snappedRecordRestorable = [&](const WindowPlacement& p) {
        if (reason != PhosphorEngine::RestoreReason::Open && isFloating(windowId)) {
            return false;
        }
        if (p.screenId.isEmpty() || p.screenId == screenId) {
            return recordedSnapScreenIsSnapping(p);
        }
        const auto recordSnaps = [&](const QString& rec, int desktop, const QString&) {
            return screenIsSnapping(rec, desktop);
        };
        if (PhosphorEngine::pendingCrossScreenSnapRestore(p, windowId, screenId, recordSnaps)) {
            return true;
        }
        // Permissive without a screen manager (the unit-test path).
        const PhosphorScreens::ScreenManager* mgr = m_windowTracker ? m_windowTracker->screenManager() : nullptr;
        const auto connected = [mgr](const QString& rec) {
            return !mgr || mgr->physicalScreenFor(rec).isValid();
        };
        return loginOpen && PhosphorEngine::loginCrossOutputSnapRestore(p, windowId, screenId, connected, recordSnaps);
    };

    // Screen-mode gate (BEFORE the store branch). A window opening on a screen
    // in any non-snap mode (autotile or scrolling) is that engine's: snap must
    // not restore a record onto it (which would both wrongly snap a tiled
    // window AND overwrite its tiling record via the store's mutual-exclusivity
    // invariant). Under the reopen contract there is no exception for a
    // snapped record saved on another monitor: the window stays where it opens.
    if (!isSnapModeScreen(screenId)) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore:" << windowId << "opens on non-snap-mode screen" << screenId
            << "— snap defers to the owning engine";
        const RequestedPlaces requested = placesForRequest(windowId, screenId, reason);
        moveFromRecordedPlaces(windowId, requested);
        holdOutOfView(windowId, screenId, requested);
        return SnapResult::noSnap();
    }

    // The reopen contract on the window's OWN record: recorded on another screen
    // than the one it opens on (with a live slot), the window LEFT its screen
    // while nothing tracked it (a move while the daemon was down, a restart
    // after a move). It is not restored, every engine slot of the record is
    // released so no engine reads it as a home later, and no sibling record
    // stands in. A window snap still tracks is a re-resolve, not a leave. A
    // record on an output that is not present now stays parked (the wake-return
    // park reads it when the output comes back).
    const std::optional<WindowPlacement> own =
        m_windowTracker ? m_windowTracker->placementStore().peekExact(windowId) : std::nullopt;
    const PhosphorScreens::ScreenManager* screens = m_windowTracker ? m_windowTracker->screenManager() : nullptr;
    const bool leftScreen = own && PhosphorEngine::ownRecordLeftScreen(*own, screenId) && !isWindowTracked(windowId)
        && (!screens || screens->physicalScreenFor(own->screenId).isValid());

    // Highest-priority placement: a matched SnapToZone rule. An explicit "this app
    // snaps to these zones" directive outranks ANY remembered placement, a floated
    // position or a prior snap to a different zone. Resolved up front (after the
    // screen-mode gate, so tiled screens still own their windows) but APPLIED
    // below, AFTER the placement store has re-bound the window's record: the rule
    // overrides WHERE the window goes, while the store still preserves the
    // window's float-back geometry so a later Meta+F returns it to its remembered
    // free position rather than the zone rect. When the rule's own target context
    // is disabled, it does NOT win and we fall through to the normal store
    // restore. It stands down for a window that left its screen unless this is
    // its genuine open: after a restart, a re-enable or a sweep, a window the
    // user moved stays where they put it, rule or not.
    // Resolved ONCE: the same directive feeds the SnapToZone placement and
    // the desktop the float terminals pin their residence to. The adaptor
    // emitted the RouteToDesktop move before this resolve and the registry
    // is stamped only once the compositor has moved the window, so the
    // screen's current desktop is the one the window is LEAVING. A later
    // DesktopArrival re-drive re-homes a floating residence only from the
    // window's own floated record, so the open pass has to get it right.
    const bool ruleMayApply = !leftScreen || reason == PhosphorEngine::RestoreReason::Open;
    const PlacementDirective directive = (ruleMayApply && m_placementZonesResolver)
        ? m_placementZonesResolver(windowId, screenId)
        : PlacementDirective{};
    const SnapResult placementRuleResult =
        ruleMayApply ? calculateSnapToPlacementRule(windowId, screenId, sticky, directive) : SnapResult::noSnap();
    const int openDesktop =
        directive.targetDesktop >= 1 ? directive.targetDesktop : currentVirtualDesktopForScreen(screenId);
    // A matched RouteToDesktop can send the window to a desktop whose context
    // runs a TILING mode while the screen's CURRENT desktop runs snapping, so
    // the mode short-circuit near the top — which asks the current desktop —
    // let it through. The float terminals below pin residence to openDesktop,
    // and writing a snap float verdict (plus a free-size restore) into a
    // context another engine owns is the same visible/state desync that
    // short-circuit exists to prevent. Scoped to the FLOAT terminals: a
    // matched SnapToZone rule names its own zone and is left to the routing
    // it asked for.
    const bool routedIntoForeignMode = m_layoutManager && openDesktop >= 1
        && openDesktop != currentVirtualDesktopForScreen(screenId)
        && m_layoutManager->modeForScreen(screenId, openDesktop, currentActivity())
            != PhosphorZones::AssignmentEntry::Mode::Snapping;
    // The lineage snapshot the size restore gates on, taken before take()
    // can re-bind a FIFO-matched sibling record under this uuid.
    const bool placedBefore = m_windowTracker && placedByPreviousLineage(m_windowTracker->placementStore(), windowId);
    const bool placementRuleWins = placementRuleResult.shouldSnap
        && (!m_shouldRestorePredicate
            || m_shouldRestorePredicate(placementRuleResult.screenId,
                                        placementRuleResult.virtualDesktop >= 1
                                            ? placementRuleResult.virtualDesktop
                                            : currentVirtualDesktopForScreen(placementRuleResult.screenId),
                                        currentActivity()));

    // The leave: release every engine slot of the window's own record (snap's
    // and any tiling engine's), silently, so none of them reads as a home to
    // pull the window back to later. Released slots stay as a verdict.
    if (leftScreen) {
        releaseLeftRecord(m_windowTracker, windowId);
        qCInfo(PhosphorSnapEngine::lcSnapEngine) << "resolveWindowRestore:" << windowId << "left its recorded screen"
                                                 << own->screenId << "for" << screenId << "— not restored, released";
    }

    // Exclusion before the store branch and either rule return: an excluded
    // app is never snapped by a placement rule, a stored record, an empty zone
    // or the last zone, and taking a record here would re-bind it to a window
    // that is never snapped, so the app's next real window could not reopen
    // from it (F735). The window's own registry-aware lookup resolves the full
    // WindowQuery (class, title, frame) with the minimum-size thresholds. The
    // opening screen is the query's hint because the window is in no SnapState
    // yet, so an Exclude rule keyed on ScreenId or ActiveLayout would not
    // resolve otherwise.
    if (m_windowTracker && isWindowExcluded(windowId, screenId)) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine) << "resolveWindowRestore:" << windowId << "excluded by rule or size";
        endLeftPlacesHere();
        return SnapResult::noSnap();
    }

    // A place in the context that shows now would replace the one that a window
    // out of view has in its own.
    const auto windowNow = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    // A window that moved while the host did not run moves now, from its
    // recorded places. What follows then finds the record of that move.
    RequestedPlaces requested;
    if (placementRuleWins) {
        endLeftPlaces(windowId);
    } else {
        requested = placesForRequest(windowId, screenId, reason);
    }
    const bool movedNow = moveFromRecordedPlaces(windowId, requested);
    if (holdOutOfView(windowId, screenId, requested)) {
        return SnapResult::noSnap();
    }

    // Unified placement store — the single authoritative restore record for this
    // window. Consulted before the legacy "already has assignment" skip and the
    // snap/float chains (but after a matched SnapToZone rule, above). This
    // ordering is load-bearing: the record is the window's authoritative restore
    // answer, and the legacy skip below would otherwise answer first for any
    // window the live stores already hold (a re-resolve within one daemon
    // lifetime: windowOpened after the D-Bus resolve, a DesktopArrival
    // re-drive), so a floated record would never restore floating.
    // Mutual exclusivity (one record per window) means a snapped window never
    // resurrects a stale float (the floated→snapped→login bug). Only snap-owned
    // records on a matching screen are handled here; autotile records are left for
    // autotile's own open path. Falls through to the legacy skip + chain when the
    // store has no record (windows persisted under the old keys before migration).
    // A window that left its screen restores nothing (see leftScreen above).
    if (m_windowTracker && !leftScreen) {
        // The appId FIFO (another instance's record) serves a genuine open and
        // the two sweeps, for a window whose own record no engine ever captured.
        // A captured own record is final (its slots are the window's verdict,
        // released ones included), and DesktopArrival / Unminimize are re-entries
        // of the window's own record only: they never borrow a sibling's.
        const bool ownIsFinal = own && !own->engines.isEmpty();
        const bool fifoAllowed = !ownIsFinal
            && (reason == PhosphorEngine::RestoreReason::Open
                || reason == PhosphorEngine::RestoreReason::DaemonRestartSweep
                || reason == PhosphorEngine::RestoreReason::PendingSweep);
        const QString appId = fifoAllowed ? m_windowTracker->currentAppIdFor(windowId) : QString();
        // Whether a FLOATED record for THIS window may restore its recorded
        // position on open — the daemon resolves the
        // `snappingRestoreFloatedWindowsOnLogin` setting plus the per-window
        // RestorePosition rule. It governs the geometry MOVE only: the accept
        // predicate below keeps a floated record screen-local whatever this
        // says, so a floated window never crosses monitors on reopen. Snapped
        // records are never governed by this.
        const bool restoreFloatedPosition = m_restorePositionPredicate && m_restorePositionPredicate(windowId);
        // ONE record per window (both engines' slots + the shared free geometry).
        // take() consumes it (multi-instance FIFO); we then re-record it bound to
        // the LIVE windowId so the OTHER engine's slot and the per-screen free
        // geometry survive — without this, a snap-screen open would wipe the
        // window's autotile slot. Binding the live id is also the consumption: a
        // second instance of the same app no longer uuid-matches and takes the
        // next FIFO entry.
        auto rec = m_windowTracker->placementStore().take(
            windowId, appId,
            [&](const WindowPlacement& p) {
                // A SNAPPED record restores only where the window opens: on this
                // screen while it snaps, or (another instance's record only) on
                // another virtual screen of the same output that snaps too. A
                // record on another monitor stays for an instance that opens
                // there; a window that opens elsewhere is left where KWin put it.
                // The exception is a login open (#1381), which may take a
                // sibling's record on another connected monitor that snaps.
                // A FLOATED position is screen-local (the gate below).
                if (p.slotFor(engineId()).state == WindowPlacement::stateSnapped()) {
                    return snappedRecordRestorable(p);
                }
                // A contentless {floating, no geometry, no zones} residue record
                // (left by an earlier-closed instance captured frame-less) has nothing
                // to restore. Never CONSUME it: at MaxPerApp entries per app it would
                // otherwise be taken ahead of the window's real placement (captured
                // last at save time, so it sits at the back of the FIFO), and the
                // window would return neither to its zone nor its saved free/float
                // position. Rejecting it here also lets a genuinely-new window fall
                // through to the auto-snap chain instead of consuming a dead record
                // and short-circuiting to no-snap. (Mirrors AutotileEngine's restore
                // accept predicate, which likewise only consumes records with a real
                // autotile slot.)
                // A tiling engine's float with no position places only its own
                // window. It says nothing about another one that opens here.
                if (PhosphorIdentity::WindowId::sameWindowInstance(p.windowId, windowId) ? !p.hasRestorableContent()
                                                                                         : !p.hasPlacedContent()) {
                    return false;
                }
                // A record no engine ever captured is the pre-tile geometry
                // stub of an open, not a floated placement: consuming it as
                // one would "restore" the spawn frame it carries and skip the
                // free-size restore that exists to undo that frame. The snap
                // open path writes no such stub before resolving today; the
                // gate keeps that an accident of ordering rather than a
                // load-bearing one (takeForReopen carries the same gate).
                if (p.engines.isEmpty()) {
                    return false;
                }
                // Another window's unsnapped record that holds a float that a
                // tiling engine decided restores only that window
                // (EngineSlot::engineDecided), as in the tiling reopens. Its
                // free geometry can be the frame of that engine float.
                if (!PhosphorIdentity::WindowId::sameWindowInstance(p.windowId, windowId)
                    && std::any_of(p.engines.cbegin(), p.engines.cend(), [](const PhosphorEngine::EngineSlot& slot) {
                           return slot.engineDecided;
                       })) {
                    return false;
                }
                // A floated record is SCREEN-LOCAL: eligible only when the window
                // opens on the monitor it was recorded on (or an unscreened record).
                // Float restore must NEVER move a window to a different monitor —
                // a stale float record left by an earlier instance on another output
                // (matched via the appId FIFO, not an exact-windowId match) would
                // otherwise teleport a freshly-launched window onto a monitor it never
                // occupied, and the wrong-monitor capture that follows re-cements the
                // bad record into a self-perpetuating cross-monitor jump. The opening
                // monitor is owned by KWin's placement / session restore; the engine
                // only restores the floated POSITION within that monitor (gated on the
                // restore-floated opt-in at the geometry-move step below).
                return p.screenId.isEmpty() || p.screenId == screenId;
            },
            [&](const WindowPlacement& p) {
                // Among an app's FIFO records, restore a snapped placement this
                // open may restore ahead of an unsnapped (free/floating) sibling
                // that is merely older: snapping is the stronger restore intent.
                // Contentless residue is already excluded by the accept predicate, so
                // the second (merely-accepted) pass only ever sees real placements.
                return p.slotFor(engineId()).state == WindowPlacement::stateSnapped() && snappedRecordRestorable(p);
            });
        if (rec) {
            // Re-record the restored placement bound to the LIVE windowId so the
            // window's float-back geometry (freeGeo) and the OTHER engine's slot
            // survive the reopen. This is load-bearing for logout/login: KWin assigns
            // a NEW uuid at login, so the record matches by appId FIFO (not
            // uuid-exact). Without re-binding, a FIFO reopen CONSUMES the record and
            // the float-back is lost — floating the window after login then finds no
            // recorded free position and strands it on its zone (which a later capture
            // records as a poisoned zone-rect float-back). Re-binding appends the
            // record under the live uuid (newest in the appId bucket), so a SECOND
            // instance of the same app still takes an OLDER sibling record first on its
            // own reopen — multi-instance FIFO distribution is preserved.
            const QString restoreScreen = rec->screenId.isEmpty() ? screenId : rec->screenId;
            const PhosphorEngine::EngineSlot slot = rec->slotFor(engineId());
            // The SCREEN-LOCAL recorded position for restoreScreen — deliberately NOT
            // the anyFreeGeometry() cross-screen fallback. A free/floating reposition
            // emits global compositor coordinates: they only land the window back on
            // restoreScreen if the rect was captured on restoreScreen. Applying some
            // other screen's rect would put the window on a third monitor while the
            // floating-on-screen tracking (set to restoreScreen) says otherwise — a
            // visible/state desync. If restoreScreen has no recorded position, there is
            // nothing meaningful to restore, so the move is skipped. (Snapped restore
            // places by zone geometry and never consults this.)
            const QRect freeGeo = rec->freeGeometryFor(restoreScreen);
            // A RE-ENTRY: the window's own record, driven by anything but a
            // genuine open (a restart sweep, a pending sweep, an unminimize, a
            // desktop arrival). The window is already on screen where the user
            // left it, so the user's choices stand: no floated-position move
            // and no managed-restore veto. Read before the re-bind below
            // makes every record the window's own.
            const bool isOwnRecord = PhosphorIdentity::WindowId::sameWindowInstance(rec->windowId, windowId);
            const bool reEntry = reason != PhosphorEngine::RestoreReason::Open && isOwnRecord;
            rec->windowId = windowId;
            m_windowTracker->recordPlacement(*rec);

            // The managed-restore gate (restoreWindowsToZonesOnLogin and the
            // SetRestoreToZoneOnLogin rule, skipped for a re-entry, whose
            // window is already where the user left it) governs every zone the
            // record remembers, not only the restore desktop's. A declined
            // restore forgets every zone the record keeps per desktop: kept,
            // the first visit to another of its desktops put the window back
            // in its remembered zone through the adoption (F395). Asked only
            // where a zone is remembered, so a floated single-desktop record
            // never consults it.
            const auto managedRestoreAllowed = [&]() {
                return reEntry || !m_managedRestorePredicate || m_managedRestorePredicate(windowId);
            };
            const auto forgetRememberedDesktops = [&]() {
                for (auto it = slot.zonesByDesktop.constBegin(); it != slot.zonesByDesktop.constEnd(); ++it) {
                    m_windowTracker->forgetDesktopZones(windowId, engineId(), it.key());
                }
                for (auto it = slot.placeByContext.constBegin(); it != slot.placeByContext.constEnd(); ++it) {
                    m_windowTracker->forgetDesktopZones(windowId, engineId(), it.key().desktop);
                }
                // The state names a zone too, which a later sweep or arrival would take.
                if (slot.state == WindowPlacement::stateSnapped()) {
                    m_windowTracker->releaseSlotKeepingPlaces(windowId, engineId());
                }
            };

            // The record (and its float-back geometry) is now re-bound to the live
            // window. A matched SnapToZone rule overrides the remembered placement
            // here — the window snaps to the rule's zones while its freeGeo survives
            // in the record for a later Meta+F float.
            if (placementRuleWins) {
                // The rule gives the place on one desktop. The declined zones of the others end here.
                if (!managedRestoreAllowed()) {
                    forgetRememberedDesktops();
                }
                qCInfo(PhosphorSnapEngine::lcSnapEngine)
                    << "resolveWindowRestore: placement rule overrides stored record for" << windowId
                    << "zones=" << placementRuleResult.zoneIds << "(freeGeo preserved=" << freeGeo << ")";
                return placementRuleResult;
            }

            // The desktop the window is being placed onto, and whether the
            // record snaps it THERE. For a single-desktop record that is the
            // slot's state. A multi-desktop record answers per desktop: the map
            // names a zone for every desktop the window is snapped on, and a
            // desktop it does not name is one the window was unsnapped
            // (floated) on — the forget that maintains the map makes that
            // meaning exact — so slot.state, which only says what the desktop
            // in view at the last capture looked like, cannot decide.
            const int restoreDesktop = restoreDesktopFor(windowId, *rec, restoreScreen);
            // The LIVE activity, on purpose: the window is being restored into
            // the activity the session is in, and the caller's commit is
            // pinned there (stateForWindowOnScreen keys on currentActivity()).
            // Keying the grant and the seeds under the record's activity
            // split one window across two activity keys, and the next
            // membership pass released and forgot the record-keyed half.
            const QString restoreActivity = currentActivity();
            // The place on this desktop in this activity counts first. While no
            // activity is known, that is the one of the last save.
            const PhosphorEngine::DesktopContext here{restoreDesktop, recordedActivity(*rec)};
            auto place = slot.placeIn(here);
            if (place && !isPlace(*place)) {
                place.reset();
            }
            // Without one, it is free here. An older program recorded no places.
            // The request can have forgotten them all since.
            const PhosphorEngine::EngineSlot before =
                own && isOwnRecord ? own->slotFor(engineId()) : PhosphorEngine::EngineSlot{};
            const bool hasPlaces = (!slot.placeByContext.isEmpty() || !before.placeByContext.isEmpty()) && isOwnRecord
                && windowNow && (windowNow->sticky.value_or(false) || windowNow->desktopSet());
            const PhosphorEngine::DesktopContext recorded{rec->virtualDesktop, rec->activity};
            // The place of the window ended, for example with its activity.
            const bool hasNoPlaceLeft = isOwnRecord && slot.state == WindowPlacement::stateReleased();
            // An older program told the zone of each desktop, but no activity.
            const bool hasOldZone = slot.placeByContext.isEmpty() && slot.zonesByDesktop.contains(restoreDesktop);
            // Its snapped window does not take the zone along from a desktop that tiles.
            const bool leftOtherMode = isOwnRecord && windowNow && !isWindowIn(*windowNow, recorded)
                && slot.placeByContext.isEmpty() && slot.state == WindowPlacement::stateSnapped() && m_layoutManager
                && m_layoutManager->modeForScreen(restoreScreen, recorded.desktop, recorded.activity)
                    != PhosphorZones::AssignmentEntry::Mode::Snapping;
            const bool isFreeHere = !place && !hasOldZone && (hasPlaces || leftOtherMode || hasNoPlaceLeft);
            QStringList restoreZones;
            if (place) {
                restoreZones = place->isFloat ? QStringList{} : place->zoneIds;
            } else if (isFreeHere) {
                restoreZones.clear();
            } else if (!slot.zonesByDesktop.isEmpty()) {
                restoreZones = slot.zonesByDesktop.value(restoreDesktop);
            } else if (slot.state == WindowPlacement::stateSnapped()) {
                restoreZones = slot.zoneIds;
            }
            // A window in view that would be free opens as a new one instead, and
            // so does one whose zone here the request forgot.
            const bool hadZoneHere = !place && restoreZones.isEmpty() && hasZoneIn(before, here);
            const bool isFreeInView = isFreeHere && !leftOtherMode && windowNow
                && isWindowIn(*windowNow, {currentVirtualDesktopForScreen(screenId), currentActivity()});
            const bool opensAsNew = (hadZoneHere || isFreeInView) && !managedRestoreAllowed();
            // A tiling engine had the window, and snapping never did. Where new
            // windows get a free zone by themselves, this one does too. A float
            // of the user stays one, and so does a window that waits for a monitor
            // that is away.
            const bool isNewcomer = rec->waiting.isEmpty() && slot.isEmpty() && before.isEmpty()
                && !rec->isUserFloatInTiling() && !routedIntoForeignMode && m_layoutManager
                && restoreDesktop == currentVirtualDesktopForScreen(screenId)
                && fillsFreeZones(m_layoutManager->resolveLayoutForScreen(screenId), sticky)
                && (!m_shouldRestorePredicate || m_shouldRestorePredicate(screenId, restoreDesktop, currentActivity()));
            if (isNewcomer) {
                qCInfo(PhosphorSnapEngine::lcSnapEngine)
                    << "resolveWindowRestore:" << windowId << "comes from tiling and is new to snapping";
            } else if (!restoreZones.isEmpty() || opensAsNew) {
                // A stored snap is subject to BOTH the disabled-context gate and
                // the managed-restore gate above. Either veto falls the window
                // through to the normal auto-snap chain rather than re-applying
                // the recorded zone. The context gate asks about the desktop
                // being restored onto, and runs BEFORE any membership is granted
                // or seeded below, so a refusal leaves nothing behind.
                const bool contextAllows = !m_shouldRestorePredicate
                    || m_shouldRestorePredicate(restoreScreen, restoreDesktop, currentActivity());
                const bool managedAllows = managedRestoreAllowed();
                if (!managedAllows) {
                    forgetRememberedDesktops();
                }
                if (contextAllows && !managedAllows) {
                    // Distinct log so the managed gate (restoreWindowsToZonesOnLogin
                    // off) is identifiable separately from a disabled-context veto.
                    qCDebug(PhosphorSnapEngine::lcSnapEngine)
                        << "resolveWindowRestore:" << windowId
                        << "— managed-restore gate skipped snapped record (restoreWindowsToZonesOnLogin off)";
                }
                // The remembered zones have to belong to the layout the
                // restore context runs NOW. A window snapped into layout A's
                // zone on one desktop and reopened on a desktop running
                // layout B still resolves A's zone geometry (the id is
                // unique across layouts, so the lookup finds it), and the
                // window came back sitting in a layout the desktop no longer
                // has (discussion #1104). Same for a desktop whose layout was
                // switched while the window was closed. Not restorable to a
                // zone here: the chain below places it like a fresh window.
                const bool layoutHoldsZones = PhosphorZones::LayoutUtils::contextLayoutHoldsZones(
                    m_layoutManager, restoreScreen, restoreDesktop, restoreActivity, restoreZones);
                if (contextAllows && managedAllows && !layoutHoldsZones) {
                    qCInfo(PhosphorSnapEngine::lcSnapEngine)
                        << "resolveWindowRestore:" << windowId << "remembered zone(s)" << restoreZones
                        << "are not in the layout for desktop" << restoreDesktop << "of" << restoreScreen
                        << "— not restoring into a layout the context no longer runs";
                }
                if (contextAllows && managedAllows && layoutHoldsZones) {
                    // The restore desktop's own zones; the other desktops' go
                    // back into their own stores below.
                    const QStringList zoneIds = restoreZones;
                    const QRect geo =
                        zoneIds.isEmpty() ? QRect() : m_windowTracker->resolveZoneGeometry(zoneIds, restoreScreen);
                    if (geo.isValid()) {
                        // freeGeo already lives in the record (the single float-back
                        // store) — a later float toggle reads it directly; nothing to
                        // re-seed into a separate per-engine store.
                        // A window this daemon lifetime already committed to these
                        // zones (windowOpened after the D-Bus resolve, a
                        // DesktopArrival re-drive) needs no re-commit, which would
                        // only be a redundant apply: no-op. The move above
                        // committed them too, but this answer still has to
                        // give the compositor the rectangle.
                        const SnapState* liveState = stateForWindow(windowId);
                        if (!movedNow && liveState && liveState->isWindowSnapped(windowId)
                            && liveState->zonesForWindow(windowId) == zoneIds) {
                            qCInfo(PhosphorSnapEngine::lcSnapEngine)
                                << "resolveWindowRestore: placement(snapped) already assigned, no-op for" << windowId;
                            return SnapResult::noSnap();
                        }
                        // A multi-desktop record: the restore desktop gets its
                        // membership and the other desktops their zones. The
                        // caller's commit is pinned to restoreDesktop (the
                        // result below carries it), so it writes into THIS
                        // desktop's store whatever the screen is showing.
                        // Granted here, inside the branch that returns a snap,
                        // so a declined restore grants nothing.
                        if (!slot.zonesByDesktop.isEmpty() || !slot.placeByContext.isEmpty()) {
                            const PhosphorEngine::PlacementStateKey restoreKey{restoreScreen, restoreDesktop,
                                                                               restoreActivity};
                            ensureStateForKey(restoreKey);
                            m_states.addMembership(canonicalWindowId(windowId), restoreKey);
                            takeOtherPlaces(windowId, *rec, {restoreScreen, restoreDesktop, restoreActivity});
                        }
                        if (!PhosphorIdentity::VirtualScreenId::samePhysical(restoreScreen, screenId)) {
                            qCInfo(PhosphorSnapEngine::lcSnapEngine)
                                << "resolveWindowRestore: login open of" << windowId << "on" << screenId
                                << "restores its app's snapped record on" << restoreScreen;
                        }
                        qCInfo(PhosphorSnapEngine::lcSnapEngine) << "resolveWindowRestore: placement(snapped) for"
                                                                 << windowId << "->" << geo << "freeGeo=" << freeGeo;
                        // The desktop is pinned into the result so the commit
                        // stamps the assignment into the store of the desktop
                        // the window is actually on, which the caller's commit
                        // would otherwise read as the screen's current one.
                        return SnapResult{.shouldSnap = true,
                                          .geometry = geo,
                                          .zoneId = zoneIds.first(),
                                          .zoneIds = zoneIds,
                                          .screenId = restoreScreen,
                                          .virtualDesktop = restoreDesktop};
                    }
                }
                // Disabled context, managed-restore opt-out
                // (restoreWindowsToZonesOnLogin off), zone not in the layout
                // the context runs (#1104), or zone gone (layout edit)
                // → fall through to the legacy chain below.
            } else {
                // FLOATED restore, or that of a window that is free here (isFreeHere),
                // which gets no float. Any other non-snapped record is floated. This also absorbs
                // legacy `free` records (the retired third state): a `free` slot
                // persisted by an older build is restored as floating, the single
                // point where that mapping happens.
                //
                // This branch deliberately does NOT consult m_shouldRestorePredicate.
                // That gate refuses to auto-SNAP a window onto a context the user
                // disabled snapping for; a floated window is not being snapped into a
                // zone, so restoring its floating state is correct regardless.
                // Pinned to restoreDesktop: the float lives in that desktop's
                // store, not the one the screen happens to show.
                // Read BEFORE the float write below: this branch runs ahead of
                // the already-floating guard, so a re-resolve of the same uuid
                // (a desktop-arrival re-drive; the pending sweep skips tracked
                // windows) lands here again, and the size restore must not
                // fire a second time at a window the user may have sized since.
                // A window that is free here is no float: a move takes a float
                // along, but not this state.
                const PhosphorEngine::PlacementStateKey restoreKey{restoreScreen, restoreDesktop, restoreActivity};
                const bool alreadyFloating =
                    isFreeHere ? m_states.hasMembership(canonicalWindowId(windowId), restoreKey) : isFloating(windowId);
                SnapState* restoreState = stateForWindowOnScreen(windowId, restoreScreen, restoreDesktop);
                const bool floatedHere = restoreState->isFloating(windowId);
                if (!isFreeHere) {
                    restoreState->setFloatingOnScreen(windowId, restoreScreen, restoreDesktop);
                }
                if (!isFreeHere && !floatedHere) {
                    restoreState->setUserFloat(windowId,
                                               place ? place->isFloatOfUser() : slot.isSnapFloatOfUser(recorded));
                }
                // A window floated FROM a snapped state carries its pre-float
                // zones for the resnap path; a never-snapped floated window
                // has none. A multi-desktop record's flat zoneIds are the
                // desktop it was CAPTURED on, so they seed only when that is
                // the desktop being restored onto; restored elsewhere the
                // window had no pre-float zone there before the restart and
                // gets none now (the live path reads the map, which has no
                // entry for it).
                QStringList homeZones;
                if (place) {
                    homeZones = place->zoneIds;
                } else if (!isFreeHere && (slot.zonesByDesktop.isEmpty() || rec->virtualDesktop == restoreDesktop)) {
                    homeZones = slot.zoneIds;
                }
                if (!homeZones.isEmpty()) {
                    restoreState->addPreFloatZone(windowId, homeZones);
                    restoreState->addPreFloatScreen(windowId, restoreScreen);
                }
                // Floating on the desktop being restored onto, snapped on
                // others: the other desktops' zones go back into their own
                // stores exactly as a snapped restore's do, or the window
                // comes back floating everywhere. Under the same managed-
                // restore gate a snapped restore answers to (F395).
                // The state can still name the zone of another desktop when the
                // request forgot all others.
                const bool namesZone = isFreeHere && slot.state == WindowPlacement::stateSnapped();
                if (!slot.zonesByDesktop.isEmpty() || !slot.placeByContext.isEmpty() || namesZone) {
                    if (managedRestoreAllowed()) {
                        takeOtherPlaces(windowId, *rec, {restoreScreen, restoreDesktop, restoreActivity});
                    } else {
                        forgetRememberedDesktops();
                    }
                }
                // The geometry MOVE is gated on the unsnapped-position-restore
                // opt-in (global setting + per-window RestorePosition rule) for
                // ALL floated windows: when off, the window comes back floating
                // but stays where KWin placed it. It is also refused for a
                // recorded rect of a managed size: a window that missed its
                // first size restore closes with the zone-sized frame as its
                // "free" rect, and re-applying it would keep that record alive
                // for every later reopen (the size arm below then finds a real
                // source instead).
                // Key not trusted: this read came from the placement store
                // directly, not through validatedUnmanagedGeometry, so nothing
                // has checked that the rect's coordinates actually describe
                // restoreScreen. A mis-keyed record applied here lands the
                // window on whatever monitor it was really captured on, while
                // the floating-on-screen tracking says restoreScreen — the
                // visible/state desync the comment at the read warns about.
                // Resolved at most ONCE for the two arms below, which ask the
                // same question of the same (screen, desktop). Lazy, so a
                // re-drive that reaches neither arm — a re-entry, whose move
                // gate short-circuits, of a window already floating — pays no
                // walk at all.
                std::optional<QList<QSize>> managedSizesMemo;
                const auto managedSizes = [&]() -> const QList<QSize>& {
                    if (!managedSizesMemo) {
                        managedSizesMemo = managedSizesOnScreen(restoreScreen, restoreDesktop);
                    }
                    return *managedSizesMemo;
                };
                const bool moveRestored = !reEntry && restoreFloatedPosition && freeGeo.isValid()
                    && (!m_windowTracker || m_windowTracker->geometryBelongsToScreen(freeGeo, restoreScreen))
                    && !isManagedSize(managedSizes(), freeGeo.size());
                if (moveRestored) {
                    Q_EMIT geometryRestoreRequested(windowId, freeGeo, restoreScreen);
                } else if (!alreadyFloating) {
                    // No move, so the window stays where KWin put it, at the
                    // size the app remembers. For a KDE app whose sibling is
                    // snapped that is the zone's size (#1106), exactly as on
                    // the fresh-window terminals below: give the size back
                    // from the record just re-bound above, position untouched.
                    // Straight to the shared arm, reusing the list resolved
                    // above rather than paying restoreFreeSizeForUnplaced's
                    // second walk for the same answer.
                    restoreFreeSizeWhereItStands(m_windowTracker, windowId, restoreScreen, reason, placedBefore,
                                                 managedSizes());
                }
                // A window that is not free here floats regardless of whether a position was
                // recorded — tell the compositor (matching toggleWindowFloat /
                // setWindowFloat / handoffReceive), AFTER the geometry or size
                // emit so the effect's float handler sees the reposition
                // already in flight, and only on the transition: a re-resolve
                // of an already-floating window has nothing new to announce.
                if (!alreadyFloating && !isFreeHere) {
                    Q_EMIT windowFloatingChanged(windowId, true, restoreScreen);
                }
                qCInfo(PhosphorSnapEngine::lcSnapEngine)
                    << "resolveWindowRestore: placement" << (isFreeHere ? "(free) for" : "(floated) for") << windowId
                    << "->" << freeGeo << "move=" << moveRestored;
                return SnapResult::noSnap();
            }
        }
    }

    // Defensive guard: a window that is already snapped (its WindowPlacement
    // record was normally applied by the store block above, which committed and
    // no-op'd) must not fall through to the auto-snap policy chain and get
    // re-snapped into a different zone. Unreachable in the common path (capture
    // keeps a record for every snapped window), but cheap insurance.
    if (const SnapState* snappedState = stateForWindow(windowId);
        snappedState && snappedState->isWindowSnapped(windowId)) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore:" << windowId << "already snapped, skipping auto-snap";
        return SnapResult::noSnap();
    }

    // A window that moved with no place to take along is free, also when its
    // record is too empty for the store block above.
    if (movedNow) {
        return SnapResult::noSnap();
    }

    // No stored record matched above, so there is no float-back geometry to
    // inherit — but a matched SnapToZone rule still wins for a fresh window.
    if (placementRuleWins) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore: placement rule matched (no stored record) for" << windowId
            << "zones=" << placementRuleResult.zoneIds;
        return placementRuleResult;
    }

    // Disabled-context gate: refuse auto-snap onto a (screen, virtualDesktop,
    // activity) the user has disabled snap for. Catches BOTH windowOpened
    // and the direct D-Bus resolveWindowRestore path the KWin effect uses,
    // so a placement record saved before the toggle can no longer drag a
    // freshly opened window into a zone the user told us to stay out of.
    // Records load from disk unfiltered (isPersistedContextDisabled filters
    // only the save), so without this gate a record saved before the toggle
    // would leak through. Discussion #461 item 7.
    //
    // Placed AFTER the isWindowSnapped/consume guard so windows that are
    // already snapped still consume their appId pending entry; placed
    // BEFORE the calculate* chain so placement rules, session restore,
    // empty-zone, and last-zone fallbacks are all gated by the same predicate.
    //
    // Predicate is daemon-injected; absence means "no gating" — the
    // historical default that unit tests rely on.
    if (m_shouldRestorePredicate
        && !m_shouldRestorePredicate(screenId, currentVirtualDesktopForScreen(screenId), currentActivity())) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine) << "resolveWindowRestore: skipping" << windowId << "on" << screenId
                                                  << "— disabled-context gate rejected restore";
        return SnapResult::noSnap();
    }

    // A place given here is one on the desktop in view, and the window would take it along to its own desktop.
    if (waitsOutOfView(windowId, screenId)) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore:" << windowId << "does not show, and its recorded place waits";
        return SnapResult::noSnap();
    }

    // Floating windows are never auto-snapped — skip the chain. (A skip guard, not
    // a fallback level.) No OSD feedback here: this is the automatic window-open /
    // restore path, not an interactive float toggle — the user did not act, so a
    // "floated" toast would be spurious (and would spam at login, where the
    // retry net re-resolves every floating window, including the now-default
    // floated ones). Interactive feedback lives in toggleWindowFloat.
    if (isFloating(windowId)) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore: window" << windowId << "is floating, skipping snap";
        return SnapResult::noSnap();
    }

    // A matched "Float this app" rule opens the window floating, exactly
    // as if the user had toggled float. Runs after the exclusion gate (excluded
    // windows return earlier), the already-floating guard, and the persisted-
    // placement restore (a window the user previously snapped reopens snapped —
    // that restore returns before reaching here), but before the auto-snap chain —
    // so a rule-floated window never auto-snaps to a zone.
    // Mirrors the no-match default-float terminal at the end of this function.
    if (!routedIntoForeignMode && m_floatPredicate && m_floatPredicate(windowId, screenId)) {
        // Residence pinned to the routed open desktop (see openDesktop), size
        // emit ahead of the float emit (see the header comment).
        stateForWindowOnScreen(windowId, screenId, openDesktop)->setFloatingOnScreen(windowId, screenId, openDesktop);
        restoreFreeSizeForUnplaced(windowId, screenId, openDesktop, reason, placedBefore);
        Q_EMIT windowFloatingChanged(windowId, true, screenId);
        qCInfo(PhosphorSnapEngine::lcSnapEngine) << "resolveWindowRestore:" << windowId << "floated by rule";
        return SnapResult::noSnap();
    }

    // (SnapToZone placement rules are resolved BEFORE the placement store, near
    // the top of this function — an explicit rule outranks any remembered
    // placement. See the "highest-priority restore" block above.)

    // (Persisted session restore is now served entirely by the unified
    // WindowPlacementStore block at the top of this function — a snapped window
    // reopens from its WindowPlacement record. It is no longer a chain level.)

    // Levels 2 and 3 inherently target the caller's screen (the empty-zone /
    // last-zone lookups are scoped to screenId, not to a saved zone). If the
    // caller's screen is now in a tiling mode, skip them — stale snap zones
    // on a tiled screen must not be auto-assigned, the tiling engine owns
    // placement there.
    if (m_layoutManager) {
        const int dt = currentVirtualDesktopForScreen(screenId);
        if (m_layoutManager->modeForScreen(screenId, dt, currentActivity())
            != PhosphorZones::AssignmentEntry::Mode::Snapping) {
            qCDebug(PhosphorSnapEngine::lcSnapEngine)
                << "resolveWindowRestore:" << windowId << "caller screen" << screenId
                << "is non-snap-mode — skipping empty/last zone fallbacks";
            return SnapResult::noSnap();
        }
    }

    // A window that left its screen takes the float default below, in place:
    // the auto-snap levels would put it into a zone the user never chose.
    // 2. Auto-assign to empty zone
    const QString canonical = canonicalWindowId(windowId);
    if (const auto pendingIt = m_pendingOverflowMoves.constFind(canonical);
        pendingIt != m_pendingOverflowMoves.constEnd()) {
        const PendingOverflowMove pending = pendingIt.value();
        const int curDesktop = openDesktop >= 1 ? openDesktop : currentVirtualDesktopForScreen(screenId);
        if (screenId == pending.sourceScreenId && curDesktop == pending.sourceDesktop) {
            // Ignore source-surface re-announces while the async compositor move is in flight.
            return SnapResult::noSnap();
        }
        m_pendingOverflowMoves.remove(canonical);
    }
    if (!leftScreen) {
        // A sweep can come to this window before one that has a zone in its record.
        const bool isSweep = reason == PhosphorEngine::RestoreReason::DaemonRestartSweep
            || reason == PhosphorEngine::RestoreReason::PendingSweep;
        const QSet<QUuid> reserved = isSweep && m_windowTracker
            ? zonesOfOtherRecords(windowId, {screenId, currentVirtualDesktopForScreen(screenId), currentActivity()},
                                  /*keepsZonesForLost=*/true)
            : QSet<QUuid>{};
        SnapResult result = calculateSnapToEmptyZone(windowId, screenId, sticky, reserved);
        if (result.shouldSnap) {
            qCInfo(PhosphorSnapEngine::lcSnapEngine)
                << "resolveWindowRestore: emptyZone matched for" << windowId << "zone=" << result.zoneId;
            return result;
        }
    }

    // 2b. Overflow move (when auto-assign is on and every zone on the source
    // screen is occupied, on genuine window opens only).
    const bool genuineOpen =
        reason == PhosphorEngine::RestoreReason::Open || reason == PhosphorEngine::RestoreReason::PendingSweep;
    SnapResult overflowSnap;
    if (!leftScreen && !routedIntoForeignMode && genuineOpen
        && tryOverflowMove(windowId, screenId, openDesktop, sticky, placedBefore, overflowSnap)) {
        return overflowSnap.shouldSnap ? overflowSnap : SnapResult::noSnap();
    }

    // 3. Snap to last zone (final fallback)
    if (!leftScreen) {
        SnapResult result = calculateSnapToLastZone(windowId, screenId, sticky);
        if (result.shouldSnap) {
            qCInfo(PhosphorSnapEngine::lcSnapEngine)
                << "resolveWindowRestore: lastZone matched for" << windowId << "zone=" << result.zoneId;
            return result;
        }
    }

    // No auto-snap matched on a snap-mode screen — the window defaults to FLOATED
    // (snapping's only non-snapped state; the retired `free` default is gone). Mark
    // it floating so it has a definite state and the float toggle / minimize / save
    // paths treat it like a tiling engine's floated windows. Reached ONLY here: the
    // non-snap-mode defer, disabled-context, exclusion, already-floating and
    // already-snapped guards above all return earlier, and the non-snap-caller
    // short-circuit returns before the empty/last-zone chain — so this is always a
    // genuine snap-mode window with no zone match.
    //
    // The mode short-circuit above asks the SCREEN'S CURRENT desktop, so the
    // routed case needs its own answer, which routedIntoForeignMode supplies: a
    // window a RouteToDesktop sent onto a tiling-mode desktop is that engine's,
    // and gets no snap float residence.
    if (routedIntoForeignMode) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore:" << windowId << "routed onto desktop" << openDesktop
            << "which runs a tiling mode — leaving it to that engine";
        return SnapResult::noSnap();
    }
    stateForWindowOnScreen(windowId, screenId, openDesktop)->setFloatingOnScreen(windowId, screenId, openDesktop);
    // Floating where KWin put it, but at the size the app remembers, which
    // for an app with a snapped window is the zone's. Give it its free size,
    // ahead of the float emit (see the header comment).
    restoreFreeSizeForUnplaced(windowId, screenId, openDesktop, reason, placedBefore);
    Q_EMIT windowFloatingChanged(windowId, true, screenId);
    qCInfo(PhosphorSnapEngine::lcSnapEngine)
        << "resolveWindowRestore:" << windowId << "no snap match — defaulting to floated on" << screenId;
    return SnapResult::noSnap();
}

int SnapEngine::currentVirtualDesktop() const
{
    return m_virtualDesktopManager ? m_virtualDesktopManager->currentDesktop() : 0;
}

int SnapEngine::currentVirtualDesktopForScreen(const QString& screenId) const
{
    // Per-output virtual desktops (#648): a snapped window's context binds to the
    // desktop of the screen it lives on, not the global current desktop.
    return m_virtualDesktopManager ? m_virtualDesktopManager->currentDesktopForScreen(screenId) : 0;
}

QString SnapEngine::currentActivity() const
{
    return m_layoutManager ? m_layoutManager->currentActivity() : QString();
}

bool SnapEngine::isSnapModeScreen(const QString& screenId) const
{
    // The mode the screen RUNS when the daemon wired the router: a configured
    // tiling mode whose engine is off runs snapping (F112).
    if (m_liveModeResolver) {
        return m_liveModeResolver(screenId) == PhosphorZones::AssignmentEntry::Mode::Snapping;
    }
    // Permissive without a layout manager, matching resolveWindowRestore's
    // ownership gate (the unit-test path).
    return !m_layoutManager
        || m_layoutManager->modeForScreen(screenId, currentVirtualDesktopForScreen(screenId), currentActivity())
        == PhosphorZones::AssignmentEntry::Mode::Snapping;
}

bool SnapEngine::snappingSwitchedOff() const
{
    // Unwired settings (unit tests) leave snapping on, as isEnabled's other
    // gates do.
    const auto* s = snapSettings();
    return s && !s->snappingEnabled();
}

bool SnapEngine::snapsInContext(const PhosphorEngine::PlacementStateKey& key) const
{
    return !snappingSwitchedOff()
        && (!m_shouldRestorePredicate || m_shouldRestorePredicate(key.screenId, key.desktop, key.activity));
}

bool SnapEngine::isEnabled() const noexcept
{
    // Snapping's global master toggle is the engine's enabled state — there is
    // no per-screen "is snapping active here" notion (that is the layout-mode
    // router's job). When false, the whole snap subsystem is off, mirroring
    // AutotileEngine::isEnabled() reporting autotile's effective state.
    auto* s = snapSettings();
    return s && s->snappingEnabled();
}

// ═══════════════════════════════════════════════════════════════════════════════
// Unified placement model — capture / restore
// ═══════════════════════════════════════════════════════════════════════════════

std::optional<PhosphorEngine::WindowPlacement> SnapEngine::capturePlacement(const QString& windowId) const
{
    return capturePlacementAtDesktop(windowId, 0);
}

std::optional<PhosphorEngine::WindowPlacement> SnapEngine::capturePlacementAtDesktop(const QString& windowId,
                                                                                     int gateDesktop) const
{
    using PhosphorEngine::WindowPlacement;
    if (windowId.isEmpty() || !m_globals) {
        return std::nullopt;
    }

    // Per-mode ownership: snap captures a window only while its CURRENT screen is in
    // snapping mode. On an autotile-mode screen the window's snap state is FROZEN
    // memory (its last snap-mode placement, restored when the screen returns to
    // snapping) — autotile owns the window now. Re-capturing here would over-claim
    // (a leftover pre-tile unmanaged rect gets reported as a floated record) and
    // clobber that frozen snap record, breaking per-mode float independence. Each
    // engine remembers
    // the window's state in its OWN mode; returning nullopt leaves the snap record
    // untouched.
    // Resolve the window's own screen once: the mode gate below and the
    // captured per-output desktop (#648) both key on it. A window present on
    // several desktops and adopted into the one in view without being
    // snapped there has no residence in its primary store; its screen is the
    // one every member store names, so it is borrowed from the first.
    QString effScreen = screenForTrackedWindow(windowId);
    if (effScreen.isEmpty()) {
        for (const PhosphorEngine::PlacementStateKey& key :
             m_states.membershipsForWindow(canonicalWindowId(windowId))) {
            if (!key.screenId.isEmpty()) {
                effScreen = key.screenId;
                break;
            }
        }
    }
    if (!effScreen.isEmpty()) {
        // Prefer the injected LIVE resolver (see setLiveModeResolver): a
        // screen ENTERING a tiling mode has the cascade flipped before any
        // engine claims it, and the pre-flip presave must still capture
        // its live snap state — the raw cascade would refuse here and the
        // float/zone restore on return to snapping would have nothing to
        // read. Once the tiling engine claims the screen the resolver
        // reports the tiling mode and the frozen-memory refusal applies.
        if (gateDesktop >= 1 && m_layoutManager) {
            // Explicit-desktop gate (the cross-desktop handoff): the question
            // is whether the DESTINATION context is snapping, which the live
            // resolver cannot answer — its signature is screen-only, so it
            // reports the visible desktop's mode.
            if (m_layoutManager->modeForScreen(effScreen, gateDesktop, currentActivity())
                != PhosphorZones::AssignmentEntry::Mode::Snapping) {
                return std::nullopt;
            }
        } else if (m_liveModeResolver) {
            if (m_liveModeResolver(effScreen) != PhosphorZones::AssignmentEntry::Mode::Snapping) {
                return std::nullopt;
            }
        } else if (m_layoutManager
                   && m_layoutManager->modeForScreen(effScreen, currentVirtualDesktopForScreen(effScreen),
                                                     currentActivity())
                       != PhosphorZones::AssignmentEntry::Mode::Snapping) {
            return std::nullopt;
        }
    }

    WindowPlacement p;
    p.windowId = windowId;
    p.appId = m_windowTracker ? m_windowTracker->currentAppIdFor(windowId) : QString();
    // Bind the captured desktop to the window's OWN screen, not the global current
    // (Plasma 6.7 per-output virtual desktops, #648), so a float-back restores to
    // the right desktop on a screen that isn't the active one. This is only the
    // FALLBACK: the branches below prefer the store's RECORDED desktop, because
    // the screen's current desktop is not the window's — a window snapped or
    // floated on desktop 2 must not have its record rewritten to desktop 1 by a
    // refresh capture that happens to run after the user switched away.
    p.virtualDesktop = currentVirtualDesktopForScreen(effScreen);
    // The activity in view, unless the window holds no context there: one
    // re-seated on another activity (readoptParked) keeps that activity
    // through the daemon's capture after the re-seat (F1016).
    const QList<PhosphorEngine::PlacementStateKey> heldIn = m_states.membershipsForWindow(canonicalWindowId(windowId));
    const QString activityInView = currentActivity();
    p.activity = heldIn.isEmpty()
            || std::any_of(heldIn.cbegin(), heldIn.cend(),
                           [&activityInView](const PhosphorEngine::PlacementStateKey& key) {
                               return key.activity == activityInView;
                           })
        ? activityInView
        : heldIn.first().activity;

    // The slot carries only the snap engine's STATE + slot reference (zone IDs) —
    // NEVER a rectangle. The shared free/float geometry is set by the capture
    // orchestrator (WTA::captureWindowPlacement) from the live frame, and ONLY when
    // the state is free/floating, so a zone rect can never become the float-back.
    PhosphorEngine::EngineSlot slot;
    // Floating is checked BEFORE snapped: a floated-from-snap window keeps its
    // zone assignment (so a float-toggle can resnap it), so isWindowSnapped()
    // stays true while it floats. The active runtime state is floating — record
    // that, with the pre-float zones carried in the slot for the resnap path.
    const SnapState* state = stateForWindow(windowId);
    // What the window has on each desktop, for a tiling engine that gets one
    // later. A desktop without a place now keeps its entry: it got another mode
    // or another layout, or it was not shown since the start. The unsnap
    // removes the entry of a zone itself.
    // Without a screen, nothing here tells of the other desktops.
    slot.hasAllUserFloats = !effScreen.isEmpty();
    bool hasStoredMap = false;
    if (const auto stored = m_windowTracker ? m_windowTracker->placementStore().peekExact(windowId) : std::nullopt;
        stored && stored->screenId == effScreen) {
        const PhosphorEngine::EngineSlot storedSlot = stored->slotFor(engineId());
        slot.placeByContext = storedSlot.placeByContext;
        hasStoredMap = !storedSlot.zonesByDesktop.isEmpty();
        // An older program told no activity. Its zones become places of the
        // one in view, on the desktops where the window is now.
        if (slot.placeByContext.isEmpty()) {
            const auto window = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
            const std::optional<QSet<int>> presentOn = window ? window->desktopSet() : std::nullopt;
            for (auto it = storedSlot.zonesByDesktop.cbegin(); it != storedSlot.zonesByDesktop.cend(); ++it) {
                if (presentOn && !presentOn->contains(it.key())) {
                    continue;
                }
                slot.placeByContext.insert({it.key(), p.activity}, {false, it.value()});
            }
        }
    }
    for (const PhosphorEngine::PlacementStateKey& key : heldIn) {
        const SnapState* const perDesktop = m_states.stateForKey(key);
        if (!perDesktop || key.desktop < 1 || key.screenId != effScreen) {
            continue;
        }
        // From the time before the activity was known. The record has it.
        if (key.activity.isEmpty() && !activityInView.isEmpty()) {
            continue;
        }
        const PhosphorEngine::DesktopContext context{key.desktop, key.activity};
        const bool isUserFloat = perDesktop->isFloating(windowId) && !perDesktop->isMinimizeFloat(windowId);
        QStringList zones = perDesktop->zonesForWindow(windowId);
        if (perDesktop->isFloating(windowId) || zones.isEmpty()) {
            zones = perDesktop->preFloatZones(windowId);
        }
        if (isUserFloat || !zones.isEmpty()) {
            // While no activity is known, one state counts for all activities.
            if (context.activity.isEmpty()) {
                slot.placeByContext.removeIf([&context](const auto& entry) {
                    return entry.key().desktop == context.desktop;
                });
            }
            slot.placeByContext.insert(context, {isUserFloat, zones, !perDesktop->isUserFloat(windowId)});
        }
    }
    // For an older program, and for the app's next window: the zones by
    // desktop, those of the activity in view first. A window with one place
    // has them in zoneIds, so its record gets no map. The store merges the map,
    // so one that is there is written again.
    if (slot.placeByContext.size() > 1 || heldIn.size() > 1 || hasStoredMap) {
        for (auto it = slot.placeByContext.cbegin(); it != slot.placeByContext.cend(); ++it) {
            if (!it->isFloat && !it->zoneIds.isEmpty()
                && (it.key().activity == p.activity || !slot.zonesByDesktop.contains(it.key().desktop))) {
                slot.zonesByDesktop.insert(it.key().desktop, it->zoneIds);
            }
        }
    }
    if (isFloating(windowId)) {
        slot.state = WindowPlacement::stateFloating();
        slot.zoneIds = state ? state->preFloatZones(windowId) : QStringList{};
        // The same borrow the unsnapped-member branch below uses: a floating
        // multi-desktop window with no residence in its primary store still
        // has a screen, the one its member stores name.
        p.screenId = effScreen;
        // The RECORDED desktop wins over the screen's current one — a plain
        // setFloating (globals store) records none, hence the >= 1 guard.
        if (const int recorded = state ? state->desktopForWindow(windowId) : 0; recorded >= 1) {
            p.virtualDesktop = recorded;
        }
    } else if (state && state->isWindowSnapped(windowId)) {
        slot.state = WindowPlacement::stateSnapped();
        slot.zoneIds = state->zonesForWindow(windowId);
        p.screenId = state->screenForWindow(windowId);
        // Same recorded-desktop preference as the floating branch.
        if (const int recorded = state->desktopForWindow(windowId); recorded >= 1) {
            p.virtualDesktop = recorded;
        }
    } else {
        // Snapping has only two states — snapped (above) or floated. An unmanaged
        // window on a snap-mode screen is FLOATED (the retired `free` state). The
        // orchestrator fills freeGeometryByScreen from the live frame; a contentless
        // capture (no frame) is dropped by hasRestorableContent() so geometry-less
        // floated residue never floods the per-app FIFO.
        //
        // But a window this engine does not track AT ALL is a different case: snap
        // has NO knowledge of it — typically because a cross-engine handoffRelease
        // just handed it to autotile, leaving the record's snap slot as the FROZEN
        // per-mode memory that windowsReleased restores from on return to snapping.
        // Fabricating a floated slot here overwrote that frozen memory (a window
        // snapped in snap mode, mode-toggled through autotile, came back "floating"
        // — the phantom snap-float restore). Return nullopt instead: the capture
        // orchestrator's no-engine contract leaves the existing record intact, and
        // a genuinely untracked window's close still persists via the
        // recordFloatingClose fallback.
        if (!isWindowTracked(windowId)) {
            return std::nullopt;
        }
        slot.state = WindowPlacement::stateFloating();
        // A window present on several desktops, unsnapped on the one in view
        // (an adopted membership with no data), records as floating HERE with
        // its other desktops' zones kept: snapping's two states make unsnapped
        // and floated the same thing, and the restore decides per desktop
        // from the map. Its screen is the member-store borrow resolved above.
        p.screenId = effScreen;
    }
    p.engines.insert(engineId(), slot);
    return p;
}

bool SnapEngine::tryOverflowMove(const QString& windowId, const QString& screenId, int openDesktop, bool sticky,
                                 bool hadPriorLineage, SnapResult& directSnapOut)
{
    if (windowId.isEmpty() || screenId.isEmpty() || !m_crossSurfaceResolver || !m_layoutManager || !m_windowTracker) {
        return false;
    }

    auto* settings = snapSettings();
    if (!settings) {
        return false;
    }

    const PhosphorEngine::SnappingOverflowBehavior behavior = settings->snappingOverflowBehavior();
    PhosphorEngine::OverflowMoveMode moveMode = PhosphorEngine::OverflowMoveMode::None;
    switch (behavior) {
    case PhosphorEngine::SnappingOverflowBehavior::NextScreen:
        moveMode = PhosphorEngine::OverflowMoveMode::NextScreen;
        break;
    case PhosphorEngine::SnappingOverflowBehavior::NextDesktop:
        moveMode = PhosphorEngine::OverflowMoveMode::NextDesktop;
        break;
    case PhosphorEngine::SnappingOverflowBehavior::NextScreenThenDesktop:
        moveMode = PhosphorEngine::OverflowMoveMode::NextScreenThenDesktop;
        break;
    case PhosphorEngine::SnappingOverflowBehavior::Leave:
        return false;
    }

    const QString canonical = canonicalWindowId(windowId);
    const QString activity = currentActivity();
    const int srcDesktop = openDesktop >= 1 ? openDesktop : currentVirtualDesktopForScreen(screenId);

    // Overflow moves in Zones mode apply only when auto-assign is active on the source layout.
    PhosphorZones::Layout* srcLayout = m_layoutManager->layoutForScreen(screenId, srcDesktop, activity);
    if (!srcLayout) {
        return false;
    }
    const bool srcAutoAssign = srcLayout->autoAssign() || settings->autoAssignAllLayouts();
    if (!srcAutoAssign) {
        return false;
    }

    PhosphorEngine::OverflowQuery query;
    query.sourceScreenId = screenId;
    query.sourceDesktop = srcDesktop;
    query.sourceActivity = activity;
    query.sourceMode = PhosphorEngine::OverflowSurfaceMode::Snapping;
    query.behavior = moveMode;

    const auto deskCtx = m_windowRegistry ? m_windowRegistry->desktopContext(windowId) : std::nullopt;
    query.sticky = sticky || (deskCtx && deskCtx->sticky.value_or(false));
    query.multiDesktop = deskCtx && deskCtx->virtualDesktops.size() > 1;
    query.transient = m_windowRegistry && m_windowRegistry->isTransientOrFullscreen(windowId);
    query.fullscreen = query.transient;
    query.ruleRouted = isWindowRuleRouted(windowId, screenId);
    query.restored = hadPriorLineage;
    query.alreadyMoved = m_overflowMovedWindows.contains(canonical);

    const auto pendingCountFor = [&](const QString& candScreen, int candDesktop) -> int {
        int count = 0;
        for (const PendingOverflowMove& pending : std::as_const(m_pendingOverflowMoves)) {
            if (pending.targetScreenId == candScreen && pending.targetDesktop == candDesktop) {
                ++count;
            }
        }
        return count;
    };

    const auto modeFor = [&](const QString& candScreen, int candDesktop) -> PhosphorEngine::OverflowSurfaceMode {
        const auto m = m_contextModeResolver ? m_contextModeResolver(candScreen, candDesktop, activity)
                                             : m_layoutManager->modeForScreen(candScreen, candDesktop, activity);
        if (m == PhosphorZones::AssignmentEntry::Mode::Autotile) {
            return PhosphorEngine::OverflowSurfaceMode::Autotile;
        }
        if (m == PhosphorZones::AssignmentEntry::Mode::Scrolling) {
            return PhosphorEngine::OverflowSurfaceMode::Scrolling;
        }
        return PhosphorEngine::OverflowSurfaceMode::Snapping;
    };

    const auto hasFreeZone = [&](const QString& candScreen, int candDesktop) -> bool {
        PhosphorZones::Layout* layout = m_layoutManager->layoutForScreen(candScreen, candDesktop, activity);
        if (!layout) {
            return false;
        }
        if (!(layout->autoAssign() || settings->autoAssignAllLayouts())) {
            return false;
        }
        const SnapState* candState =
            m_states.stateForKey(PhosphorEngine::PlacementStateKey{candScreen, candDesktop, activity});
        int emptyZones = 0;
        for (const PhosphorZones::Zone* zone : layout->zones()) {
            if (!zone) {
                continue;
            }
            if (!candState || candState->windowsInZone(zone->id().toString()).isEmpty()) {
                ++emptyZones;
            }
        }
        return emptyZones > pendingCountFor(candScreen, candDesktop);
    };

    if (moveMode == PhosphorEngine::OverflowMoveMode::NextScreen
        || moveMode == PhosphorEngine::OverflowMoveMode::NextScreenThenDesktop) {
        const QStringList otherScreens =
            PhosphorEngine::wrappedScreensAfter(m_crossSurfaceResolver->orderedScreens(), screenId);
        query.screenCandidates.reserve(otherScreens.size());
        for (const QString& candScreen : otherScreens) {
            const int candDesktop = currentVirtualDesktopForScreen(candScreen);
            const auto candMode = modeFor(candScreen, candDesktop);
            const bool room =
                (candMode == PhosphorEngine::OverflowSurfaceMode::Snapping) && hasFreeZone(candScreen, candDesktop);
            query.screenCandidates.append(PhosphorEngine::OverflowCandidate{
                .screenId = candScreen,
                .desktop = candDesktop,
                .activity = activity,
                .mode = candMode,
                .hasRoom = room,
                .excluded = isOverflowTargetExcluded(windowId, candScreen, candDesktop, activity),
            });
        }
    }

    if ((moveMode == PhosphorEngine::OverflowMoveMode::NextDesktop
         || moveMode == PhosphorEngine::OverflowMoveMode::NextScreenThenDesktop)
        && !m_context.hasStickyPin(screenId)) {
        const QList<int> otherDesktops = PhosphorEngine::wrappedDesktopsAfter(
            m_crossSurfaceResolver->orderedDesktopsForScreen(screenId), srcDesktop);
        query.desktopCandidates.reserve(otherDesktops.size());
        for (int candDesktop : otherDesktops) {
            const auto candMode = modeFor(screenId, candDesktop);
            const bool room =
                (candMode == PhosphorEngine::OverflowSurfaceMode::Snapping) && hasFreeZone(screenId, candDesktop);
            query.desktopCandidates.append(PhosphorEngine::OverflowCandidate{
                .screenId = screenId,
                .desktop = candDesktop,
                .activity = activity,
                .mode = candMode,
                .hasRoom = room,
                .excluded = isOverflowTargetExcluded(windowId, screenId, candDesktop, activity),
            });
        }
    }

    const PhosphorEngine::OverflowDecision decision = PhosphorEngine::resolveOverflowTarget(query);
    if (!decision.shouldMove) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore: overflow move found no free target for" << windowId << "on" << screenId;
        return false;
    }

    if (!decision.isDesktopMove) {
        // Screen moves target a screen already in view on its current desktop:
        // resolve the destination empty zone synchronously so the compositor
        // moves and snaps the window in one atomic geometry apply (matching
        // cross-screen SnapToZone rules, with no intermediate windowToScreen
        // bounce). Still emit overflowMoveRequested so WindowTracker shows the
        // source-screen OSD.
        SnapResult destSnap = calculateSnapToEmptyZone(windowId, decision.targetScreenId, sticky);
        if (!destSnap.shouldSnap) {
            return false;
        }
        directSnapOut = destSnap;
        m_overflowMovedWindows.insert(canonical);
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "resolveWindowRestore: overflow move" << windowId << "from" << screenId << "desktop" << srcDesktop
            << "to" << decision.targetScreenId << "desktop" << decision.targetDesktop << "zone=" << destSnap.zoneId
            << "(direct screen snap)";
        Q_EMIT overflowMoveRequested(windowId, screenId, decision.targetScreenId, decision.targetDesktop, false, false);
        return true;
    }

    m_pendingOverflowMoves.insert(canonical,
                                  PendingOverflowMove{
                                      .sourceScreenId = screenId,
                                      .sourceDesktop = srcDesktop,
                                      .targetScreenId = decision.targetScreenId,
                                      .targetDesktop = decision.targetDesktop,
                                      .isDesktopMove = true,
                                  });
    m_overflowMovedWindows.insert(canonical);

    const bool followWindow = settings->snappingOverflowFollowWindow();
    qCInfo(PhosphorSnapEngine::lcSnapEngine) << "resolveWindowRestore: overflow move" << windowId << "from" << screenId
                                             << "desktop" << srcDesktop << "to" << decision.targetScreenId << "desktop"
                                             << decision.targetDesktop << "desktopMove= true follow=" << followWindow;
    Q_EMIT overflowMoveRequested(windowId, screenId, decision.targetScreenId, decision.targetDesktop, true,
                                 followWindow);
    return true;
}

void SnapEngine::cancelPendingOverflowMoveToFloat(const QString& windowId, const PendingOverflowMove& pending)
{
    if (windowId.isEmpty() || pending.sourceScreenId.isEmpty()) {
        return;
    }
    stateForWindowOnScreen(windowId, pending.sourceScreenId, pending.sourceDesktop)
        ->setFloatingOnScreen(windowId, pending.sourceScreenId, pending.sourceDesktop);
    Q_EMIT windowFloatingChanged(windowId, true, pending.sourceScreenId);
}

void SnapEngine::cancelPendingOverflowMovesForRemovedScreen(const QString& physicalScreenId)
{
    if (physicalScreenId.isEmpty() || m_pendingOverflowMoves.isEmpty()) {
        return;
    }
    QList<std::pair<QString, PendingOverflowMove>> canceled;
    for (auto it = m_pendingOverflowMoves.begin(); it != m_pendingOverflowMoves.end();) {
        if (PhosphorIdentity::VirtualScreenId::samePhysical(it.value().sourceScreenId, physicalScreenId)) {
            it = m_pendingOverflowMoves.erase(it);
        } else if (PhosphorIdentity::VirtualScreenId::samePhysical(it.value().targetScreenId, physicalScreenId)) {
            canceled.append({it.key(), it.value()});
            it = m_pendingOverflowMoves.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& [wid, pending] : std::as_const(canceled)) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "cancelPendingOverflowMovesForRemovedScreen: target screen" << pending.targetScreenId
            << "removed, floating" << wid << "on" << pending.sourceScreenId;
        cancelPendingOverflowMoveToFloat(wid, pending);
    }
}

void SnapEngine::cancelPendingOverflowMovesForDesktop(int removedDesktop)
{
    if (removedDesktop <= 0 || m_pendingOverflowMoves.isEmpty()) {
        return;
    }
    QList<std::pair<QString, PendingOverflowMove>> canceled;
    for (auto it = m_pendingOverflowMoves.begin(); it != m_pendingOverflowMoves.end();) {
        if (it.value().sourceDesktop == removedDesktop) {
            it = m_pendingOverflowMoves.erase(it);
        } else if (it.value().targetDesktop == removedDesktop) {
            canceled.append({it.key(), it.value()});
            it = m_pendingOverflowMoves.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& [wid, pending] : std::as_const(canceled)) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine)
            << "cancelPendingOverflowMovesForDesktop: target desktop" << pending.targetDesktop << "removed, floating"
            << wid << "on" << pending.sourceScreenId;
        cancelPendingOverflowMoveToFloat(wid, pending);
    }
}

void SnapEngine::remapPendingOverflowMoves(const PhosphorEngine::DesktopRemap& remap)
{
    if (m_pendingOverflowMoves.isEmpty()) {
        return;
    }
    QList<std::pair<QString, PendingOverflowMove>> canceled;
    for (auto it = m_pendingOverflowMoves.begin(); it != m_pendingOverflowMoves.end();) {
        const int mappedTarget = remap.map(it.value().targetDesktop);
        if (mappedTarget <= 0) {
            const int mappedSource = remap.map(it.value().sourceDesktop);
            it.value().sourceDesktop = mappedSource > 0 ? mappedSource : remap.successor(it.value().sourceDesktop);
            canceled.append({it.key(), it.value()});
            it = m_pendingOverflowMoves.erase(it);
        } else {
            it.value().targetDesktop = mappedTarget;
            const int mappedSource = remap.map(it.value().sourceDesktop);
            if (mappedSource > 0) {
                it.value().sourceDesktop = mappedSource;
            } else {
                const int succ = remap.successor(it.value().sourceDesktop);
                if (succ > 0) {
                    it.value().sourceDesktop = succ;
                } else {
                    it = m_pendingOverflowMoves.erase(it);
                    continue;
                }
            }
            ++it;
        }
    }
    for (const auto& [wid, pending] : std::as_const(canceled)) {
        qCInfo(PhosphorSnapEngine::lcSnapEngine) << "remapPendingOverflowMoves: target desktop" << pending.targetDesktop
                                                 << "removed, floating" << wid << "on" << pending.sourceScreenId;
        cancelPendingOverflowMoveToFloat(wid, pending);
    }
}

} // namespace PhosphorSnapEngine
