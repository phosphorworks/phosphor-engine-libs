// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Auto-snap calculation methods (moved from WindowTrackingService).
// Part of SnapEngine — split into its own translation unit for SRP.

#include <PhosphorSnapEngine/SnapEngine.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorSnapEngine/ISnapSettings.h>
#include "snapenginelogging.h"
#include <QUuid>

#include <algorithm>

namespace PhosphorSnapEngine {

using PhosphorEngine::SnapResult;
using PhosphorEngine::StickyWindowHandling;

// ═══════════════════════════════════════════════════════════════════════════════
// Auto-Snap Logic
// ═══════════════════════════════════════════════════════════════════════════════

SnapResult SnapEngine::calculateSnapToPlacementRule(const QString& windowId, const QString& screenId,
                                                    bool isSticky) const
{
    // The placement resolver is the daemon's SnapToZone window-rule evaluation —
    // the engine never reads the rule store directly (LGPL boundary). It returns
    // the 1-based zone ordinals and/or zone names to snap into, or two empty
    // lists when no SnapToZone rule matched this window. Unset resolver (unit
    // tests) ⇒ no rule snapping. The resolver reads the daemon's per-window
    // evaluator cache, so resolving here ahead of the sticky and layout
    // guards below costs a cache hit.
    if (!m_placementZonesResolver) {
        return SnapResult::noSnap();
    }
    return calculateSnapToPlacementRule(windowId, screenId, isSticky, m_placementZonesResolver(windowId, screenId));
}

int SnapEngine::routedOpenDesktop(const QString& windowId, const QString& screenId) const
{
    // A resolve of its own, for applyNoMatchFloatDefault alone. The open path
    // never comes here: resolveWindowRestore resolves once and pins its float
    // terminals to that directive's desktop, because a second resolve in the
    // same pass no longer receives the open's routing verdict.
    if (!m_placementZonesResolver) {
        return 0;
    }
    return qMax(0, m_placementZonesResolver(windowId, screenId).targetDesktop);
}

SnapResult SnapEngine::calculateSnapToPlacementRule(const QString& windowId, const QString& screenId, bool isSticky,
                                                    const PlacementDirective& directive) const
{
    // NOTE: deliberately NO isWindowFloating() guard here. A SnapToZone rule is an
    // explicit "this app belongs in these zones" directive that outranks float
    // state — both on open (it overrides a remembered floated position) and on a
    // Meta+F un-float (the rule is the authoritative un-float target). The old
    // per-layout app-rule path skipped floating windows; the rule-driven path
    // intentionally does not.

    // Check sticky window handling
    if (auto* s = snapSettings(); isSticky && s) {
        auto handling = s->snappingStickyWindowHandling();
        if (handling == PhosphorEngine::StickyWindowHandling::IgnoreAll) {
            return SnapResult::noSnap();
        }
    }

    if (!m_layoutManager) {
        return SnapResult::noSnap();
    }

    if (directive.zoneOrdinals.isEmpty() && directive.zoneNames.isEmpty()) {
        return SnapResult::noSnap();
    }
    const QList<int>& ordinals = directive.zoneOrdinals;
    const QStringList& names = directive.zoneNames;

    // A RouteToScreen action pins the placement to a specific monitor: resolve the
    // zones on THAT screen and move the window there (the apply path honors
    // result.screenId — commitSnap, the disabled-context gate, and the returned
    // geometry all key off it, so cross-screen migration reuses the same machinery
    // a cross-screen snapped-record restore uses). Empty target ⇒ the window's
    // opening screen, the historical behavior (a ScreenId match leaf only SCOPES
    // such a rule; RouteToScreen is what ROUTES it).
    const QString placementScreen = directive.targetScreenId.isEmpty() ? screenId : directive.targetScreenId;

    // A RouteToDesktop action snaps the window into its zone on the DESTINATION
    // desktop's layout, not the one it momentarily opened on: resolve the layout and
    // gate the mode in that desktop's context, and stamp the result so the commit
    // records the assignment there too. 0 ⇒ no desktop routing ⇒ the placement
    // screen's current desktop (the historical behavior).
    const int placementDesktop =
        directive.targetDesktop >= 1 ? directive.targetDesktop : currentVirtualDesktopForScreen(placementScreen);

    // The placement only applies when the (screen, desktop) target is in snapping
    // mode. An autotile- or scrolling-mode target is owned by that engine, and a
    // disabled / unresolvable target has no layout — decline so the window falls
    // through to the normal restore chain rather than being stranded.
    //
    // Validated for EVERY target, routed or not. The gate used to fire only when
    // the target differed from the opening (screen, desktop), on the assumption
    // that an unrouted target is the opening screen and the caller already
    // checked it. That assumption breaks on the cross-screen-restore bypass in
    // resolveWindowRestore: it deliberately runs the rest of the open path on a
    // TILED opening screen, so an unrouted SnapToZone rule reached this function
    // with a tiled target, snapped the window into a zone there, and overwrote
    // the owning engine's slot through the store's mutual-exclusivity invariant.
    // (m_layoutManager is non-null here — the early guard above already returned.)
    if (m_layoutManager->modeForScreen(placementScreen, placementDesktop, currentActivity())
        != PhosphorZones::AssignmentEntry::Mode::Snapping) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine)
            << "calculateSnapToPlacementRule: route target" << placementScreen << "desktop" << placementDesktop
            << "is not in snapping mode — declining snap route for" << windowId;
        return SnapResult::noSnap();
    }

    // Ordinals and names are layout-agnostic: resolve them against the layout
    // active on the placement (screen, desktop). For a desktop route that is the
    // DESTINATION desktop's layout; otherwise it is the screen's current-desktop
    // layout. The lookup uses the SAME (screen, desktop, activity) triple the
    // mode gate above just checked, so the two cannot disagree on which desktop
    // "current" means (the engine's and the registry's desktop resolvers are
    // wired to one authority in the daemon but not in every host).
    PhosphorZones::Layout* layout =
        m_layoutManager->layoutForScreen(placementScreen, placementDesktop, currentActivity());
    if (!layout) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine)
            << "calculateSnapToPlacementRule: no layout for screen" << placementScreen << "desktop" << placementDesktop;
        return SnapResult::noSnap();
    }

    // Resolve each ordinal and each name to its zone id (a target the active
    // layout lacks is skipped — a span rule is layout-agnostic and may reference
    // a zone count, or a zone name, this layout does not have). Ordinals and
    // names union; a zone reached both ways is added once.
    QStringList zoneIds;
    const auto addZone = [&zoneIds](const PhosphorZones::Zone* zone) {
        const QString id = zone->id().toString();
        if (!zoneIds.contains(id)) {
            zoneIds.append(id);
        }
    };
    for (const int ordinal : ordinals) {
        PhosphorZones::Zone* zone = layout->zoneByNumber(ordinal);
        if (!zone) {
            qCDebug(PhosphorSnapEngine::lcSnapEngine)
                << "calculateSnapToPlacementRule: zone ordinal" << ordinal << "absent in layout" << layout->name();
            continue;
        }
        addZone(zone);
    }
    for (const QString& name : names) {
        PhosphorZones::Zone* zone = layout->zoneByName(name);
        if (!zone) {
            qCDebug(PhosphorSnapEngine::lcSnapEngine)
                << "calculateSnapToPlacementRule: zone named" << name << "absent in layout" << layout->name();
            continue;
        }
        addZone(zone);
    }
    if (zoneIds.isEmpty()) {
        return SnapResult::noSnap();
    }

    // Union via resolveZoneGeometry so the span uses the SAME QRectF-union-then-
    // align rounding the float-back poison guard uses (WTA::captureWindowPlacement
    // → resolveZoneGeometry). A per-QRect union here would diverge by a pixel at
    // fractional scaling, so a window floated off the span without moving would
    // leak the snap rect into its float-back geometry.
    const QRect unionGeo = m_windowTracker->resolveZoneGeometry(zoneIds, placementScreen);
    if (!unionGeo.isValid()) {
        return SnapResult::noSnap();
    }

    qCInfo(PhosphorSnapEngine::lcSnapEngine)
        << "calculateSnapToPlacementRule: snapping" << windowId << "to zones" << ordinals << "names" << names
        << "on screen" << placementScreen << (placementScreen != screenId ? "(routed)" : "(opening screen)");

    SnapResult result;
    result.shouldSnap = true;
    result.geometry = unionGeo;
    result.zoneId = zoneIds.first();
    result.zoneIds = zoneIds;
    result.screenId = placementScreen;
    result.virtualDesktop = directive.targetDesktop; // 0 ⇒ commit on the current desktop
    return result;
}

SnapResult SnapEngine::calculateSnapToLastZone(const QString& windowId, const QString& windowScreenId,
                                               bool isSticky) const
{
    // Check if feature is enabled
    auto* s = snapSettings();
    if (!s || !s->moveNewWindowsToLastZone()) {
        return SnapResult::noSnap();
    }

    // A window floating in SNAPPING mode is not auto-snapped; it stays where
    // it is. Read from this engine's own store, not the mode-routed resolver:
    // snapadaptor calls this directly over D-Bus with no mode gate, so the
    // routed read would let a tiling engine's float bit decide a snap.
    if (isFloating(windowId)) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine) << "snapToLastZone:" << windowId << "was floating, skipping";
        return SnapResult::noSnap();
    }

    // Check sticky window handling
    if (isSticky) {
        auto handling = s->snappingStickyWindowHandling();
        if (handling == PhosphorEngine::StickyWindowHandling::IgnoreAll
            || handling == PhosphorEngine::StickyWindowHandling::RestoreOnly) {
            return SnapResult::noSnap();
        }
    }

    // Need a last used zone. Resolve the last-used from the store that owns the
    // OPENING screen's context (per-key), falling back to the global holder's
    // representative for the restored-from-disk case. The per-key tier is scoped to
    // windowScreenId, so monitor A's LIVE last-used is never read for a window
    // opening on monitor B. The global fallback is neutral because the disk restore
    // lands an EMPTY lastUsedScreenId on m_globals: effectiveScreenId below then
    // resolves empty and zoneGeometry() returns invalid → noSnap. (If a future path
    // ever wrote a non-empty FOREIGN lastUsedScreenId onto the global holder, this
    // would need an explicit screensMatch(windowScreenId, effectiveScreenId) guard.)
    const SnapState* lastUsedState = lastUsedStateForScreen(windowScreenId);
    const QString lastUsedZoneId = lastUsedState->lastUsedZoneId();
    if (lastUsedZoneId.isEmpty()) {
        return SnapResult::noSnap();
    }

    // Check if window class was ever user-snapped (a per-app preference kept global)
    QString windowClass = m_windowTracker->currentAppIdFor(windowId);
    if (!m_globals->userSnappedClasses().contains(windowClass)) {
        return SnapResult::noSnap();
    }

    // Validate virtual screen still exists — configuration may have changed since last snap.
    // Fall back to physical screen ID if the virtual screen was removed.
    const QString lastUsedScreenId = lastUsedState->lastUsedScreenId();
    QString effectiveScreenId = m_windowTracker->resolveEffectiveScreenId(lastUsedScreenId);

    // Check virtual desktop match (unless sticky or desktop 0 = all)
    const int lastUsedDesktop = lastUsedState->lastUsedDesktop();
    if (!isSticky && m_virtualDesktopManager && lastUsedDesktop > 0) {
        int currentDesktop = currentVirtualDesktopForScreen(windowScreenId);
        if (currentDesktop != lastUsedDesktop) {
            return SnapResult::noSnap();
        }
    }

    // Calculate geometry
    QRect geo = m_windowTracker->zoneGeometry(lastUsedZoneId, effectiveScreenId);
    if (!geo.isValid()) {
        return SnapResult::noSnap();
    }
    // Only a zone the layout this screen runs now holds: zoneGeometry resolves
    // an id from any registered layout, so a last-used zone left over from a
    // layout the screen switched away from still has a rect (F983). The unfloat
    // fallback's last-used tier has the same guard.
    if (!PhosphorZones::LayoutUtils::contextLayoutHoldsZones(m_layoutManager, effectiveScreenId,
                                                             currentVirtualDesktopForScreen(effectiveScreenId),
                                                             currentActivity(), {lastUsedZoneId})) {
        return SnapResult::noSnap();
    }

    SnapResult result;
    result.shouldSnap = true;
    result.geometry = geo;
    result.zoneId = lastUsedZoneId;
    result.zoneIds = QStringList{lastUsedZoneId};
    result.screenId = effectiveScreenId;
    return result;
}

bool SnapEngine::fillsFreeZones(const PhosphorZones::Layout* layout, bool isSticky) const
{
    const auto* const settings = snapSettings();
    if (isSticky && settings) {
        // It is an automatic snap, and not a restore.
        const StickyWindowHandling handling = settings->snappingStickyWindowHandling();
        if (handling == StickyWindowHandling::IgnoreAll || handling == StickyWindowHandling::RestoreOnly) {
            return false;
        }
    }
    // The setting for all layouts (#370) counts also for a layout that has its own option off.
    return layout && (layout->autoAssign() || (settings && settings->autoAssignAllLayouts()));
}

QString SnapEngine::firstFreeZone(PhosphorZones::Layout* layout, const QString& screenId, int desktop,
                                  const QSet<QUuid>& reserved) const
{
    const QString first = m_windowTracker->findEmptyZoneInLayout(layout, screenId, desktop);
    if (first.isEmpty() || !reserved.contains(QUuid::fromString(first))) {
        return first;
    }
    const QSet<QUuid> occupied = m_windowTracker->buildOccupiedZoneSet(screenId, desktop);
    QVector<PhosphorZones::Zone*> zones = layout->zones();
    PhosphorZones::LayoutUtils::sortZonesByNumber(zones);
    const auto free = std::ranges::find_if(zones, [&](const PhosphorZones::Zone* zone) {
        return !occupied.contains(zone->id()) && !reserved.contains(zone->id());
    });
    return free == zones.end() ? QString() : (*free)->id().toString();
}

QSet<QUuid> SnapEngine::zonesOfOtherRecords(const QString& windowId, const PhosphorEngine::PlacementStateKey& context,
                                            bool keepsZonesForLost) const
{
    using PhosphorEngine::WindowPlacement;
    QSet<QUuid> zones;
    QList<QStringList> ofOldLayout;
    const PhosphorZones::Layout* const layout = m_layoutManager
        ? m_layoutManager->layoutForScreen(context.screenId, context.desktop, context.activity)
        : nullptr;
    if (!layout) {
        return zones;
    }
    const auto& store = m_windowTracker->placementStore();
    const QHash<QString, int> positions =
        PhosphorZones::LayoutUtils::buildGlobalZonePositionMap(m_layoutManager->layouts());
    for (const WindowPlacement& record : store.records()) {
        if (record.screenId != context.screenId || !store.isLiveInstance(record.windowId)
            || PhosphorIdentity::WindowId::sameWindowInstance(record.windowId, windowId)) {
            continue;
        }
        const PhosphorEngine::EngineSlot slot = record.slotFor(WindowPlacement::snapEngineId());
        QStringList held = slot.zonesIn({context.desktop, context.activity});
        const bool tellsOfDesktop = record.virtualDesktop == 0 || record.virtualDesktop == context.desktop;
        if (slot.placeByContext.isEmpty() && slot.zonesByDesktop.isEmpty() && tellsOfDesktop
            && slot.state == WindowPlacement::stateSnapped()) {
            held = slot.zoneIds;
        }
        if (held.isEmpty()) {
            continue;
        }
        if (!PhosphorZones::LayoutUtils::layoutHoldsZones(layout, held)) {
            ofOldLayout.append(held);
            continue;
        }
        for (const QString& zone : PhosphorZones::LayoutUtils::sameNumberedZones(held, layout, positions)) {
            zones.insert(QUuid::fromString(zone));
        }
    }
    int withoutOwn = 0;
    for (const QStringList& held : std::as_const(ofOldLayout)) {
        const qsizetype before = zones.size();
        // The window goes to the zone with the same number when the layout changed.
        for (const QString& zone : PhosphorZones::LayoutUtils::sameNumberedZones(held, layout, positions)) {
            zones.insert(QUuid::fromString(zone));
        }
        withoutOwn += keepsZonesForLost && zones.size() == before ? 1 : 0;
    }
    // The last free zones wait for these windows.
    QVector<PhosphorZones::Zone*> all = layout->zones();
    PhosphorZones::LayoutUtils::sortZonesByNumber(all);
    for (auto it = all.crbegin(); it != all.crend() && withoutOwn > 0; ++it) {
        if (!zones.contains((*it)->id())) {
            zones.insert((*it)->id());
            --withoutOwn;
        }
    }
    return zones;
}

std::optional<SnapResult> SnapEngine::calculateSnapForNewcomer(const QString& windowId,
                                                               const PhosphorEngine::PlacementStateKey& context,
                                                               const QSet<QUuid>& taken, bool keepsZonesForLost) const
{
    if (!isEnabled() || !m_layoutManager || !m_windowTracker) {
        return std::nullopt;
    }
    const auto& [screenId, desktop, activity] = context;
    PhosphorZones::Layout* const layout = m_layoutManager->layoutForScreen(screenId, desktop, activity);
    const bool isSticky = m_windowTracker->isWindowSticky(windowId);
    if (!fillsFreeZones(layout, isSticky)
        || (m_shouldRestorePredicate && !m_shouldRestorePredicate(screenId, desktop, activity))
        || isWindowExcludedAt(windowId, screenId, desktop)) {
        return std::nullopt;
    }
    if (m_placementZonesResolver) {
        PlacementDirective directive = m_placementZonesResolver(windowId, screenId);
        if (directive.targetDesktop < 1) {
            directive.targetDesktop = desktop;
        }
        const SnapResult ruled = calculateSnapToPlacementRule(windowId, screenId, isSticky, directive);
        if (ruled.shouldSnap) {
            // A rule for another place does not move a window that is open.
            return ruled.screenId == screenId && ruled.virtualDesktop == desktop ? std::optional(ruled) : std::nullopt;
        }
    }
    if (m_floatPredicate && m_floatPredicate(windowId, screenId)) {
        return SnapResult::noSnap();
    }
    const QString zone =
        firstFreeZone(layout, screenId, desktop, zonesOfOtherRecords(windowId, context, keepsZonesForLost) + taken);
    const QRect geometry = zone.isEmpty() ? QRect() : m_windowTracker->zoneGeometry(zone, screenId);
    if (geometry.isValid()) {
        return SnapResult{true, geometry, zone, {zone}, screenId};
    }
    if (desktop != currentVirtualDesktopForScreen(screenId)) {
        return SnapResult::noSnap();
    }
    const SnapResult last = calculateSnapToLastZone(windowId, screenId, isSticky);
    return last.shouldSnap && last.screenId == screenId ? last : SnapResult::noSnap();
}

SnapResult SnapEngine::calculateSnapToEmptyZone(const QString& windowId, const QString& windowScreenId, bool isSticky,
                                                const QSet<QUuid>& reserved) const
{
    // Do NOT skip floating windows here: this is called when the user explicitly dropped
    // a window on a monitor (dragStopped, no zone snap). If that monitor has auto-assign,
    // filling the first empty zone is intended. Floating list is for restore/last-zone
    // auto-snap; we clear floating state when we assign in snapToEmptyZone.

    // Check the effective auto-assign gate. Autotile screens are filtered out
    // upstream (lifecycle.cpp short-circuits before reaching here), so by the
    // time we evaluate this gate we're always operating on a manual layout.
    PhosphorZones::Layout* layout = m_layoutManager->resolveLayoutForScreen(windowScreenId);
    if (!layout) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine) << "snapToEmptyZone: no layout for screen" << windowScreenId;
        return SnapResult::noSnap();
    }
    if (!fillsFreeZones(layout, isSticky)) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine)
            << "snapToEmptyZone:" << m_windowTracker->currentAppIdFor(windowId) << "gets no automatic zone of layout"
            << layout->name() << (layout->autoAssign() ? "autoAssign=true" : "autoAssign=false")
            << "sticky=" << isSticky;
        return SnapResult::noSnap();
    }

    // Reuse firstFreeZone() with already-resolved layout to avoid double resolution.
    // Filter occupancy by the current virtual desktop so windows parked on other desktops
    // don't prevent auto-snap placement on the current desktop.
    const int desktopFilter = currentVirtualDesktopForScreen(windowScreenId);
    QString emptyZoneId = firstFreeZone(layout, windowScreenId, desktopFilter, reserved);
    if (emptyZoneId.isEmpty()) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine) << "snapToEmptyZone: no empty zone on" << windowScreenId;
        return SnapResult::noSnap();
    }

    QRect geo = m_windowTracker->zoneGeometry(emptyZoneId, windowScreenId);
    if (!geo.isValid()) {
        qCDebug(PhosphorSnapEngine::lcSnapEngine) << "snapToEmptyZone: invalid geometry for zone" << emptyZoneId;
        return SnapResult::noSnap();
    }

    return {true, geo, emptyZoneId, {emptyZoneId}, windowScreenId};
}

} // namespace PhosphorSnapEngine
