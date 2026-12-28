// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/TilingService.h>

#include <PhosphorEngineRuntime/WindowContextEdge.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>

#include <PhosphorEngineRuntime/Logging.h>

#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/PhysicalScreen.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <algorithm>
#include <ranges>
#include <utility>

namespace PhosphorEngineRuntime {

namespace {
// The window's desktop set as the engines key their states: x11 numbering,
// exactly what the effect stamps into the registry from
// VirtualDesktop::x11DesktopNumber. A multi-desktop span carries the full
// list in virtualDesktops with virtualDesktop equal to its first entry, so
// the list is preferred when present. Empty for a sticky window or one whose
// desktop is unknown; DesktopSpan tells those two apart.
QSet<int> desktopSetOf(const PhosphorEngine::WindowMetadata& meta)
{
    QSet<int> desktops;
    for (const int desktop : meta.virtualDesktops) {
        if (desktop > 0) {
            desktops.insert(desktop);
        }
    }
    // Falls through when the span list is absent OR filtered away to nothing,
    // rather than returning an empty set from inside the span branch. The
    // registry only ever stores positive entries, so the second case is
    // unreachable today, but reading a list of junk as "sticky" would be the
    // wrong answer if that ever changed.
    if (desktops.isEmpty() && meta.virtualDesktop > 0) {
        desktops.insert(meta.virtualDesktop);
    }
    return desktops;
}

// Whether two metadata records describe the same context membership. The
// registry re-emits for every metadata edit, title ticks included, and the
// overwhelming majority of those leave the context fields untouched, so the
// cheap field compare comes first and only a difference pays for the sets.
// The desktops are compared as the set the span is built from (desktopSetOf):
// the same span listed in another order, or led by another of its desktops
// (#1147), is not a move, and reconciling it would only churn the engines.
// The activities stay field-compared: the span carries the lead activity
// itself, as a carry's destination.
bool sameContextFields(const PhosphorEngine::WindowMetadata& a, const PhosphorEngine::WindowMetadata& b)
{
    if (a.activity != b.activity || a.activities != b.activities || a.isSticky != b.isSticky) {
        return false;
    }
    if (a.virtualDesktop == b.virtualDesktop && a.virtualDesktops == b.virtualDesktops) {
        return true;
    }
    return desktopSetOf(a) == desktopSetOf(b);
}
} // namespace

PhosphorEngine::DesktopSpan TilingService::spanFor(const PhosphorEngine::WindowMetadata& meta,
                                                   const QString& canonicalWindowId) const
{
    PhosphorEngine::DesktopSpan span;
    span.activity = meta.activity;
    span.activities = meta.activities;
    // The effect stamps the on-all-desktops bit into the same metadata push
    // that carries the desktop set, so the two are one snapshot. The
    // service's own sticky report (setWindowSticky) is the fallback for a
    // push that never carried the field, and it arrives BEFORE the metadata
    // push for the same transition, so it is never behind it.
    if (meta.isSticky.has_value()) {
        span.sticky = *meta.isSticky;
    } else if (m_windowTracker && m_windowTracker->service()) {
        span.sticky = m_windowTracker->service()->isWindowSticky(canonicalWindowId);
    }
    span.desktops = span.sticky ? QSet<int>{} : desktopSetOf(meta);
    // A window with no desktop stamped is UNKNOWN, not sticky: reading the
    // empty set as "every desktop" adopted such a window into every desktop
    // the user visited.
    span.known = span.sticky || !span.desktops.isEmpty();
    return span;
}

PhosphorEngine::DesktopSpanQuery TilingService::desktopSpanQuery() const
{
    return [this](const QString& windowId) -> PhosphorEngine::DesktopSpan {
        if (!m_windowRegistry) {
            return {};
        }
        const auto meta = m_windowRegistry->metadata(PhosphorIdentity::WindowId::extractInstanceId(windowId));
        if (!meta) {
            return {};
        }
        return spanFor(*meta, m_windowRegistry->canonicalizeForLookup(windowId));
    };
}

void TilingService::setWindowRegistry(PhosphorEngine::WindowRegistry* registry)
{
    QObject::disconnect(m_registryDesktopConnection);
    m_registryDesktopConnection = {};
    m_windowRegistry = registry;
    m_heldMembershipChanges.clear();
    m_holdsMembershipChanges = false;
    if (!registry) {
        return;
    }
    m_registryDesktopConnection = QObject::connect(
        registry, &PhosphorEngine::WindowRegistry::metadataChanged, this,
        [this](const QString& instanceId, const PhosphorEngine::WindowMetadata& oldMeta,
               const PhosphorEngine::WindowMetadata& newMeta) {
            // Both passes leave out a minimized window, and the compositor
            // announces no window that it announced before.
            const bool showsAgain = oldMeta.isMinimized.value_or(false) && !newMeta.isMinimized.value_or(false);
            // Only a change to the CONTEXT a window belongs to is a
            // move. The registry re-emits for every metadata edit,
            // title ticks included, and those must not cost an engine
            // walk each.
            if (!showsAgain && sameContextFields(oldMeta, newMeta)) {
                return;
            }
            if (m_holdsMembershipChanges) {
                const auto held =
                    std::ranges::find(m_heldMembershipChanges, instanceId, &HeldMembershipChange::instanceId);
                if (held == m_heldMembershipChanges.end()) {
                    m_heldMembershipChanges.append({instanceId, showsAgain});
                } else {
                    held->showsAgain |= showsAgain;
                }
                return;
            }
            takeMembershipChange(instanceId, showsAgain);
        });
}

void TilingService::takeMembershipChange(const QString& instanceId, bool showsAgain)
{
    const auto metadata = m_windowRegistry ? m_windowRegistry->metadata(instanceId) : std::nullopt;
    if (!metadata) {
        return;
    }
    // The engines key by the canonical composite id; the registry
    // signals with the bare instance id.
    const QString windowId = m_windowRegistry->canonicalizeForLookup(instanceId);
    reconcileWindowMembership(windowId, spanFor(*metadata, windowId));
    if (!showsAgain) {
        return;
    }
    for (const PhosphorEngine::IPlacementEngine* engine : std::as_const(m_lifecycleEngines)) {
        if (const auto key = engine->heldKeyForWindow(windowId)) {
            adoptFromOtherEngines(key->screenId, {instanceId});
            break;
        }
    }
}

void TilingService::holdMembershipChanges()
{
    m_holdsMembershipChanges = true;
}

void TilingService::takeHeldZonesAlong(const PhosphorEngine::DesktopRemap& remap)
{
    const PhosphorEngine::DesktopSpanQuery spanOf = desktopSpanQuery();
    const QList<HeldMembershipChange> held = m_heldMembershipChanges;
    if (!held.isEmpty() && m_windowTracker) {
        m_windowTracker->dropPlacesOfRemovedActivities();
    }
    for (const HeldMembershipChange& change : held) {
        const PhosphorEngine::DesktopSpan span = spanOf(change.instanceId);
        const bool keepsNumbers = std::ranges::all_of(span.desktops, [&remap](int desktop) {
            return desktop <= remap.oldCount() && remap.map(desktop) == desktop;
        });
        if (span.desktops.isEmpty() || !keepsNumbers) {
            continue;
        }
        const QString windowId = m_windowRegistry->canonicalizeForLookup(change.instanceId);
        for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_membershipEngines)) {
            engine->takeRecordedPlaces(windowId, span);
            applyMembershipResult(engine, /*lifecycleEngine=*/false,
                                  engine->reconcileWindowMemberships(windowId, spanOf));
        }
    }
}

void TilingService::takeHeldMembershipChanges()
{
    m_holdsMembershipChanges = false;
    const QList<HeldMembershipChange> held = std::exchange(m_heldMembershipChanges, {});
    for (const HeldMembershipChange& change : held) {
        takeMembershipChange(change.instanceId, change.showsAgain);
    }
}

void TilingService::applyMembershipResult(PhosphorEngine::IPlacementEngine* engine, bool lifecycleEngine,
                                          const PhosphorEngine::MembershipReconcileResult& result,
                                          const QSet<QString>& preTiledWindows)
{
    if (result.isEmpty()) {
        return;
    }
    // Windows that lost EVERY context in this engine. For a lifecycle engine
    // that is a full release and carries the pipeline bookkeeping the engine
    // cannot do itself: the replay cache, the float-relay dedup and the
    // parked opens. The engine's own windowClosed is a no-op by then, so the
    // bookkeeping is the whole point.
    if (lifecycleEngine && m_windowTracker) {
        // An engine can take the float of a minimized window along to the desktop that comes into view.
        for (const auto& [windowId, key] : result.adopted) {
            m_windowTracker->noteCopiedSuspension(windowId, engine, key,
                                                  result.suspended.contains(std::pair(windowId, key)));
        }
    }
    QSet<QString> fullyReleased;
    QHash<QString, QString> releasedLifecycleScreens;
    for (const auto& [windowId, key] : result.released) {
        if (lifecycleEngine) {
            const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(windowId) : windowId;
            if (preTiledWindows.contains(canonical) || preTiledWindows.contains(windowId)) {
                releasedLifecycleScreens.insert(canonical, key.screenId);
            }
            if (!engine->heldKeyForWindow(windowId)) {
                fullyReleased.insert(windowId);
            }
        }
        if (!lifecycleEngine && m_windowTracker) {
            // Keep the persisted placement record honest. The release changed
            // the window's snap state, and the engine signal that normally
            // reports such a change also clears the tiling engines' float
            // markers, which would be wrong for a window legitimately floating
            // on the desktop it moved TO — so the record is refreshed directly
            // instead. fromStateChange because an engine state change is
            // authoritative even for a minimized window.
            m_windowTracker->captureWindowPlacement(windowId, QString(), /*fromStateChange=*/true);
            // The effect keeps its own per-window zone cache, fed by
            // windowStateChanged, and the IsSnapped / Zone rule-match fields
            // read it. Left unsaid it keeps naming the zone this window has
            // just been released from, so rules scoped to that zone go on
            // matching a window that is no longer in it. This is the second
            // of the two consumers a context release must drive by hand; see
            // relayWindowReleasedFromContext for why the engine signal that
            // would drive all of them at once is wrong here.
            m_windowTracker->relayWindowReleasedFromContext(windowId, key.screenId);
        }
    }
    if (lifecycleEngine) {
        for (const QString& windowId : std::as_const(fullyReleased)) {
            qCInfo(lcDbusTiling) << "reconcileWindowMembership: window" << windowId
                                 << "holds no context in its engine any more — releasing it from the pipeline";
            // Released through the engine that ANSWERED, not by re-resolving
            // the id: enginesTrackingWindow decides on isWindowTracked, which
            // is not the same predicate across engines, and the other engine
            // may legitimately still hold the window on another desktop.
            releaseWindowTrackingVia(windowId, engine);
        }
        for (auto it = releasedLifecycleScreens.cbegin(); it != releasedLifecycleScreens.cend(); ++it) {
            if (!isHeldInViewByOtherEngine(it.key(), engine)) {
                m_owedFreePlacementFromTiling.insert(it.key(), it.value());
            }
        }
    }
}

void TilingService::reconcileWindowMembership(const QString& windowId, const PhosphorEngine::DesktopSpan& span)
{
    if (windowId.isEmpty() || !span.known) {
        // A window whose desktop is not known yet has nothing to check; the
        // log line is the only way to tell a deliberate no-op from a missed
        // reconcile in a journal.
        qCDebug(lcDbusTiling) << "reconcileWindowMembership:" << windowId
                              << "has no known desktop yet — nothing to check";
        return;
    }
    const PhosphorEngine::DesktopSpanQuery spanOf = [&span](const QString&) {
        return span;
    };
    const QString canonical = m_windowTracker ? m_windowTracker->shadowWindowId(windowId) : windowId;
    // Each engine adopts the window into the context its screen is showing
    // when the span covers it, and releases the contexts the span no longer
    // covers — desktop AND activity, the two axes of the key a window moves
    // along. The screen is the third component and deliberately not part of
    // it: an output move is released elsewhere, by the effect's relay for an
    // in-view hold and by IPlacementEngine::releaseWindowOffScreen (the snap
    // commit, a free window's screen change, the drop) for a background one.
    // Memberships under a screen's sticky pin are left to the engine's unpin
    // migration.
    if (m_windowTracker) {
        m_windowTracker->dropPlacesOfRemovedActivities();
    }
    for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_membershipEngines)) {
        engine->takeRecordedPlaces(windowId, span);
    }
    for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_lifecycleEngines)) {
        QSet<QString> preTiled;
        if (engine->isWindowTiled(windowId) || (canonical != windowId && engine->isWindowTiled(canonical))) {
            preTiled.insert(windowId);
            preTiled.insert(canonical);
        }
        applyMembershipResult(engine, /*lifecycleEngine=*/true, engine->reconcileWindowMemberships(windowId, spanOf),
                              preTiled);
    }
    // Snapping, which keeps per-context stores like the tiling engines but is
    // not in their pipeline. A window that left a desktop must stop being an
    // occupant of the zone it was snapped into there: zone occupancy is
    // resolved across EVERY store rather than the one in view, so a stale entry
    // remains a live navigation target and activating it drags the user back to
    // the desktop the window is really on.
    // New desktops are no new place, so they end no place that waits for a monitor.
    for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_membershipEngines)) {
        const auto reconcile = [&] {
            applyMembershipResult(engine, /*lifecycleEngine=*/false,
                                  engine->reconcileWindowMemberships(windowId, spanOf));
        };
        if (m_windowTracker) {
            m_windowTracker->placeWithoutUser(reconcile);
        } else {
            reconcile();
        }
    }
    // A window parked for an output that went away keeps no context on a
    // desktop or activity it left while away: the compositor still returns it,
    // and the re-seat must not put it back where it no longer is.
    if (m_windowTracker) {
        m_windowTracker->dropParkedOutsideSpan(windowId, span);
    }
    flushOffContextOpensForWindow(windowId);
}

void TilingService::reconcileDesktopMemberships(const QString& screenId)
{
    if (screenId.isEmpty()) {
        return;
    }
    const PhosphorEngine::DesktopSpanQuery spanOf = desktopSpanQuery();
    const QStringList instances = m_windowRegistry ? m_windowRegistry->instanceIds() : QStringList{};
    for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_lifecycleEngines)) {
        QSet<QString> preTiled;
        if (m_windowRegistry) {
            for (const QString& instanceId : instances) {
                const QString canonical = m_windowRegistry->canonicalizeForLookup(instanceId);
                if (engine->isWindowTiled(canonical)) {
                    preTiled.insert(canonical);
                }
            }
        }
        applyMembershipResult(engine, /*lifecycleEngine=*/true, engine->reconcileDesktopMemberships(screenId, spanOf),
                              preTiled);
    }
    adoptFromOtherEngines(screenId, instances);
    for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_membershipEngines)) {
        // Snapping tells here again how the windows on the desktop are. The user did not touch them.
        const auto reconcile = [&] {
            applyMembershipResult(engine, /*lifecycleEngine=*/false,
                                  engine->reconcileDesktopMemberships(screenId, spanOf));
        };
        if (m_windowTracker) {
            m_windowTracker->placeWithoutUser(reconcile);
        } else {
            reconcile();
        }
    }
    flushOffContextOpensForScreen(screenId);
}

bool TilingService::isHeldInViewByOtherEngine(const QString& windowId,
                                              const PhosphorEngine::IPlacementEngine* engine) const
{
    const auto hasInView = [&windowId](const PhosphorEngine::IPlacementEngine* candidate) {
        const QString screenId = candidate ? candidate->heldScreenForWindow(windowId) : QString();
        return !screenId.isEmpty() && candidate->isActiveOnScreen(screenId);
    };
    // Both can have it in view for a moment, on two screens. The window is then on its way to @p engine.
    return !hasInView(engine) && std::ranges::any_of(m_lifecycleEngines, hasInView);
}

void TilingService::adoptFromOtherEngines(const QString& screenId, const QStringList& windowIds)
{
    const auto running =
        std::find_if(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&screenId](const auto* engine) {
            return engine->isActiveOnScreen(screenId);
        });
    if (running == m_lifecycleEngines.cend() || !m_windowRegistry || !m_windowTracker) {
        return;
    }
    PhosphorEngine::IPlacementEngine* const engine = *running;
    for (const QString& instanceId : windowIds) {
        const QString windowId = m_windowRegistry->canonicalizeForLookup(instanceId);
        const auto holder =
            std::find_if(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](const auto* other) {
                const auto key = other == engine ? std::nullopt : other->heldKeyForWindow(windowId);
                return key && PhosphorScreens::ScreenIdentity::screensMatch(key->screenId, screenId);
            });
        // Also not for a window that is minimized or on another desktop.
        if (holder == m_lifecycleEngines.cend()
            || m_windowTracker->tilingEligibilityForOpen(windowId, screenId)
                != WindowTracker::TilingEligibilityVerdict::Eligible) {
            continue;
        }
        if (!engine->isWindowTracked(windowId)) {
            // Straight to the engine that runs the screen, not through the open
            // path: the window did not open, so no rule routes it.
            const QSize minSize = (*holder)->windowMinimumSize(windowId);
            PhosphorProtocol::WindowOpenedEntry entry{windowId, screenId, qMax(0, minSize.width()),
                                                      qMax(0, minSize.height())};
            entry.focusEligible = false;
            qCInfo(lcDbusTiling) << "adoptFromOtherEngines:" << windowId << "gets a place in" << engine->engineId()
                                 << "on" << screenId;
            dispatchOpenToClaimingEngine(entry, /*allowPark=*/false, /*allowCrossScreenClaim=*/false);
        }
        const PhosphorEngine::IPlacementState* const state = engine->stateForScreen(screenId);
        if (state && state->containsWindow(windowId)) {
            m_windowTracker->syncWindowFloating(windowId, state->isFloating(windowId));
        }
    }
}

void TilingService::noteRenumberEvictees(const QStringList& candidates, const QSet<int>& removedDesktops)
{
    m_renumberEvictees.clear();
    if (removedDesktops.isEmpty()) {
        return;
    }
    for (const QString& windowId : candidates) {
        for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_lifecycleEngines)) {
            const std::optional<PhosphorEngine::PlacementStateKey> key = engine->heldKeyForWindow(windowId);
            if (key && removedDesktops.contains(key->desktop)) {
                // Read now: the prune drops the engine's minimum size with the window.
                m_renumberEvictees.append({windowId, key->screenId, engine->windowMinimumSize(windowId)});
                break;
            }
        }
    }
}

void TilingService::readoptRenumberEvictees(const InViewTest& inView)
{
    const QList<RenumberEvictee> evictees = std::exchange(m_renumberEvictees, {});
    if (!inView || !m_windowRegistry) {
        return;
    }
    QSet<QString> screensToReconcile;
    for (const RenumberEvictee& evictee : evictees) {
        const bool held = std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](auto* engine) {
            return engine->isWindowTracked(evictee.windowId);
        });
        const bool managed = std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](auto* engine) {
            return engine->isActiveOnScreen(evictee.screenId);
        });
        if (!managed) {
            continue;
        }
        if (held) {
            // Held on another desktop, maybe by the other engine. The desktop in view can still owe it a place.
            screensToReconcile.insert(evictee.screenId);
            continue;
        }
        const auto meta = m_windowRegistry->metadata(PhosphorIdentity::WindowId::extractInstanceId(evictee.windowId));
        if (!meta || meta->isMinimized.value_or(false) || !inView(evictee.screenId, spanFor(*meta, evictee.windowId))) {
            continue;
        }
        qCInfo(lcDbusTiling) << "readoptRenumberEvictees:" << evictee.windowId
                             << "left a removed desktop for the one in view on" << evictee.screenId;
        // Straight to the engine running the screen, not through the open
        // path: KWin moved the window, it did not open, so no open claim and
        // no rule routing (F1050, l24_rule_on_leave).
        PhosphorProtocol::WindowOpenedEntry entry{evictee.windowId, evictee.screenId, qMax(0, evictee.minSize.width()),
                                                  qMax(0, evictee.minSize.height())};
        entry.focusEligible = false;
        dispatchOpenToClaimingEngine(entry, /*allowPark=*/true, /*allowCrossScreenClaim=*/false);
    }
    for (const QString& screenId : std::as_const(screensToReconcile)) {
        reconcileDesktopMemberships(screenId);
    }
}

namespace {

QSet<int> parseDesktopSet(const QVariantList& values)
{
    QSet<int> out;
    for (const QVariant& value : values) {
        if (value.typeId() == QMetaType::Bool) {
            continue;
        }
        bool ok = false;
        const int desktop = value.toInt(&ok);
        if (ok && desktop > 0) {
            out.insert(desktop);
        }
    }
    return out;
}

QSet<QString> parseActivitySet(const QStringList& values)
{
    QSet<QString> out;
    for (const QString& value : values) {
        if (!value.isEmpty()) {
            out.insert(value);
        }
    }
    return out;
}

QSet<QString> activitySetOf(const PhosphorEngine::WindowMetadata& meta)
{
    QSet<QString> out;
    for (const QString& act : meta.activities) {
        if (!act.isEmpty()) {
            out.insert(act);
        }
    }
    if (out.isEmpty() && !meta.activity.isEmpty()) {
        out.insert(meta.activity);
    }
    return out;
}

QString kindName(WindowContextEdge::Kind kind)
{
    switch (kind) {
    case WindowContextEdge::Kind::Unclassifiable:
        return QStringLiteral("unclassifiable");
    case WindowContextEdge::Kind::StayedHidden:
        return QStringLiteral("stayed_hidden");
    case WindowContextEdge::Kind::Departed:
        return QStringLiteral("departed");
    case WindowContextEdge::Kind::Arrived:
        return QStringLiteral("arrived");
    case WindowContextEdge::Kind::StayedInView:
        return QStringLiteral("stayed_in_view");
    }
    return QStringLiteral("unclassifiable");
}

QString normalizeContextScreen(PhosphorScreens::ScreenManager* screenManager, const QString& screenId)
{
    if (screenId.isEmpty() || !screenManager) {
        return screenId;
    }
    if (PhosphorIdentity::VirtualScreenId::isVirtual(screenId)) {
        const QString physPart = PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId);
        const int vsIndex = PhosphorIdentity::VirtualScreenId::extractIndex(screenId);
        const auto phys = screenManager->physicalScreenFor(physPart);
        if (phys.isValid() && !phys.identifier.isEmpty() && vsIndex >= 0) {
            return PhosphorIdentity::VirtualScreenId::make(phys.identifier, vsIndex);
        }
        return screenId;
    }
    const auto phys = screenManager->physicalScreenFor(screenId);
    if (phys.isValid() && !phys.identifier.isEmpty()) {
        return phys.identifier;
    }
    return screenId;
}

/// Resolve a parked off-context open's live effective screen. Prefers live
/// window geometry (frameGeometry, then registry metadata position+size) via
/// containment without primary-screen fallback so a screen move or a virtual-
/// screen split/unsplit while parked lands on the window's actual effective
/// screen. Falls back to @p rawScreenId normalized, collapsing a dead virtual-
/// screen id whose physical output no longer has subdivisions.
QString resolveLiveEffectiveScreen(PhosphorScreens::ScreenManager* screenManager, const WindowTracker* windowTracker,
                                   const PhosphorEngine::WindowRegistry* windowRegistry, const QString& rawScreenId,
                                   const QString& windowId)
{
    if (screenManager && windowTracker) {
        const QRect frame = windowTracker->frameGeometry(windowId);
        if (frame.isValid() && !frame.isEmpty()) {
            const QString byFrame = WindowTrackingInternal::screenContaining(screenManager, frame.center());
            if (!byFrame.isEmpty()) {
                return byFrame;
            }
        }
    }
    if (screenManager && windowRegistry) {
        const QString instanceId = PhosphorIdentity::WindowId::extractInstanceId(windowId);
        if (const auto meta = windowRegistry->metadata(instanceId); meta && meta->positionX && meta->positionY
            && meta->width && meta->height && *meta->width > 0 && *meta->height > 0) {
            const QRect metaFrame(*meta->positionX, *meta->positionY, *meta->width, *meta->height);
            const QString byMeta = WindowTrackingInternal::screenContaining(screenManager, metaFrame.center());
            if (!byMeta.isEmpty()) {
                return byMeta;
            }
        }
    }
    QString effective = rawScreenId;
    if (screenManager && PhosphorIdentity::VirtualScreenId::isVirtual(effective)) {
        const QString physId = PhosphorIdentity::VirtualScreenId::extractPhysicalId(effective);
        const QString normPhys = normalizeContextScreen(screenManager, physId);
        if (!screenManager->hasVirtualScreens(normPhys)) {
            effective = normPhys;
        }
    }
    if (windowTracker && !effective.isEmpty()) {
        const QString resolved = windowTracker->resolveScreenIdForContext(effective, windowId);
        if (!resolved.isEmpty() && resolved != effective) {
            effective = resolved;
        } else {
            effective = normalizeContextScreen(screenManager, effective);
        }
    } else if (!effective.isEmpty()) {
        effective = normalizeContextScreen(screenManager, effective);
    }
    return effective;
}

} // namespace

void TilingService::flushOffContextOpensForScreen(const QString& screenId)
{
    if (m_offContextFlushSuppressDepth > 0 || m_offContextOpens.isEmpty() || screenId.isEmpty() || !m_windowTracker
        || m_lifecycleEngines.isEmpty()) {
        return;
    }
    QString targetScreen = m_windowTracker->resolveScreenIdForContext(screenId);
    if (targetScreen.isEmpty() || targetScreen == screenId) {
        targetScreen = normalizeContextScreen(m_screenManager, screenId);
    }

    PhosphorProtocol::WindowOpenedList ready;
    for (int i = 0; i < m_offContextOpens.size();) {
        const PhosphorProtocol::WindowOpenedEntry& entry = m_offContextOpens.at(i);
        const QString effectiveScreen = resolveLiveEffectiveScreen(m_screenManager, m_windowTracker, m_windowRegistry,
                                                                   entry.screenId, entry.windowId);
        if (PhosphorScreens::ScreenIdentity::screensMatch(effectiveScreen, targetScreen)
            && m_windowTracker->tilingEligibilityForOpen(entry.windowId, effectiveScreen)
                != WindowTracker::TilingEligibilityVerdict::OffContext) {
            PhosphorProtocol::WindowOpenedEntry dispatched = entry;
            if (!effectiveScreen.isEmpty()) {
                dispatched.screenId = effectiveScreen;
            }
            ready.append(std::move(dispatched));
            m_offContextOpens.removeAt(i);
        } else {
            ++i;
        }
    }
    if (ready.isEmpty()) {
        return;
    }
    const bool useBurst = ready.size() > 1;
    if (useBurst) {
        for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_lifecycleEngines)) {
            engine->beginArrivalBurst();
        }
    }
    for (const PhosphorProtocol::WindowOpenedEntry& entry : std::as_const(ready)) {
        dispatchWindowOpened(entry);
    }
    if (useBurst) {
        for (PhosphorEngine::IPlacementEngine* engine : std::as_const(m_lifecycleEngines)) {
            engine->endArrivalBurst();
        }
    }
}

void TilingService::flushOffContextOpensForWindow(const QString& windowId)
{
    if (m_offContextFlushSuppressDepth > 0 || m_offContextOpens.isEmpty() || windowId.isEmpty() || !m_windowTracker
        || m_lifecycleEngines.isEmpty()) {
        return;
    }
    PhosphorProtocol::WindowOpenedList ready;
    for (int i = 0; i < m_offContextOpens.size();) {
        const PhosphorProtocol::WindowOpenedEntry& entry = m_offContextOpens.at(i);
        if (matchesDeferredWindow(entry.windowId, windowId)) {
            const QString effectiveScreen = resolveLiveEffectiveScreen(
                m_screenManager, m_windowTracker, m_windowRegistry, entry.screenId, entry.windowId);
            if (m_windowTracker->tilingEligibilityForOpen(entry.windowId, effectiveScreen)
                != WindowTracker::TilingEligibilityVerdict::OffContext) {
                PhosphorProtocol::WindowOpenedEntry dispatched = entry;
                if (!effectiveScreen.isEmpty()) {
                    dispatched.screenId = effectiveScreen;
                }
                ready.append(std::move(dispatched));
                m_offContextOpens.removeAt(i);
                continue;
            }
        }
        ++i;
    }
    for (const PhosphorProtocol::WindowOpenedEntry& entry : std::as_const(ready)) {
        dispatchWindowOpened(entry);
    }
}

QVariantMap TilingService::applyWindowContextEdit(const QString& windowId, const QString& screenId,
                                                  const QVariantList& previousDesktops,
                                                  const QVariantList& currentDesktops,
                                                  const QStringList& previousActivities,
                                                  const QStringList& currentActivities, bool isActivityAxis)
{
    QVariantMap verdict;
    verdict.insert(QStringLiteral("kind"), QStringLiteral("unclassifiable"));
    verdict.insert(QStringLiteral("action"), QStringLiteral("none"));
    verdict.insert(QStringLiteral("genuineMove"), false);
    verdict.insert(QStringLiteral("becameEverywhere"), false);
    verdict.insert(QStringLiteral("leftEverywhere"), false);
    verdict.insert(QStringLiteral("releaseLocalClaims"), false);
    verdict.insert(QStringLiteral("restoredFreeGeometry"), false);
    verdict.insert(QStringLiteral("focusArrival"), false);

    if (windowId.isEmpty()) {
        return verdict;
    }

    const QString canonicalId = m_windowTracker ? m_windowTracker->shadowWindowId(windowId) : windowId;

    QString effectiveScreen;
    if (!screenId.isEmpty()) {
        if (m_windowTracker) {
            effectiveScreen = m_windowTracker->resolveScreenIdForContext(screenId, canonicalId);
        }
        if (effectiveScreen.isEmpty() || effectiveScreen == screenId) {
            effectiveScreen = normalizeContextScreen(m_screenManager, screenId);
        }
    }
    if (effectiveScreen.isEmpty() && m_windowTracker) {
        effectiveScreen = m_windowTracker->resolveScreenForWindow(canonicalId);
        if (effectiveScreen.isEmpty() && m_screenManager) {
            const QRect frame = m_windowTracker->frameGeometry(canonicalId);
            if (frame.isValid()) {
                effectiveScreen = WindowTrackingInternal::screenContaining(m_screenManager, frame.center());
            }
        }
    }
    if (effectiveScreen.isEmpty()) {
        effectiveScreen = trackedScreenForWindow(canonicalId);
    }

    const QSet<int> prevDesktopSet = parseDesktopSet(previousDesktops);
    const QSet<int> currDesktopSet = parseDesktopSet(currentDesktops);
    const QSet<QString> prevActivitySet = parseActivitySet(previousActivities);
    const QSet<QString> currActivitySet = parseActivitySet(currentActivities);

    const int shownDesktop = (m_windowTracker && !effectiveScreen.isEmpty())
        ? WindowTrackingInternal::shownDesktop(*m_windowTracker, effectiveScreen)
        : 0;
    const QString currentActivity = (m_windowTracker && m_windowTracker->layoutRegistry())
        ? m_windowTracker->layoutRegistry()->currentActivity()
        : QString();

    const bool desktopInView = shownDesktop >= 1 && WindowContextEdge::covers(currDesktopSet, shownDesktop);
    const bool activityInView =
        currentActivity.isEmpty() || WindowContextEdge::covers(currActivitySet, currentActivity);

    const WindowContextEdge::Edge edge = isActivityAxis
        ? WindowContextEdge::classifyActivities(prevActivitySet, true, currActivitySet, currentActivity, desktopInView)
        : WindowContextEdge::classifyDesktops(prevDesktopSet, true, currDesktopSet, shownDesktop, activityInView);

    verdict.insert(QStringLiteral("kind"), kindName(edge.kind));
    verdict.insert(QStringLiteral("genuineMove"), edge.genuineMove);
    verdict.insert(QStringLiteral("becameEverywhere"), edge.becameEverywhere);
    verdict.insert(QStringLiteral("leftEverywhere"), edge.leftEverywhere);

    if (edge.kind == WindowContextEdge::Kind::Unclassifiable) {
        return verdict;
    }

    const bool floatingInLifecycle =
        std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](const auto* engine) {
            return engine->isWindowTracked(canonicalId) && !engine->isWindowTiled(canonicalId);
        });
    const bool wasFloating = (m_windowTracker && m_windowTracker->isWindowFloating(canonicalId)) || floatingInLifecycle;
    const bool tiledInLifecycleBefore =
        std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](const auto* engine) {
            return engine->isWindowTiled(canonicalId);
        });
    const bool wasTrackedBefore = !enginesTrackingWindow(canonicalId).isEmpty()
        || m_owedFreePlacementFromTiling.contains(canonicalId)
        || (!effectiveScreen.isEmpty() && m_lastTiledWindowsPerScreen.value(effectiveScreen).contains(canonicalId));
    const bool wasTiledBefore = tiledInLifecycleBefore || m_owedFreePlacementFromTiling.contains(canonicalId)
        || (!effectiveScreen.isEmpty()
            && (m_lastTiledWindowsPerScreen.value(effectiveScreen).contains(canonicalId)
                || m_knownTiledWindowsPerScreen.value(effectiveScreen).contains(canonicalId)));

    PhosphorEngine::DesktopSpan currentSpan;
    currentSpan.sticky = currDesktopSet.isEmpty();
    currentSpan.desktops = currDesktopSet;
    currentSpan.known = true;
    QStringList sortedActivities = currActivitySet.values();
    sortedActivities.sort();
    if (!sortedActivities.isEmpty()) {
        currentSpan.activity = sortedActivities.first();
        if (sortedActivities.size() > 1) {
            currentSpan.activities = sortedActivities;
        }
    }

    // Reconcile membership across lifecycle and snap engines so this operation works
    // whether or not setWindowMetadata already triggered reconciliation.
    reconcileWindowMembership(canonicalId, currentSpan);

    const bool managed = !effectiveScreen.isEmpty()
        && std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](const auto* engine) {
               return engine->isActiveOnScreen(effectiveScreen);
           });
    const bool trackedAfter = !enginesTrackingWindow(canonicalId).isEmpty();

    const auto windowIsMinimizedOrFullscreen = [this, &canonicalId]() -> bool {
        if (!m_windowRegistry) {
            return false;
        }
        const auto meta = m_windowRegistry->metadata(PhosphorIdentity::WindowId::extractInstanceId(canonicalId));
        return meta && (meta->isMinimized.value_or(false) || meta->isFullscreen.value_or(false));
    };

    const auto dispatchArrival = [this, &canonicalId, &effectiveScreen](bool focusEligible) -> bool {
        if (m_windowRegistry && m_windowRegistry->minimizedState(canonicalId).value_or(false)) {
            return false;
        }
        if (m_windowTracker
            && !m_windowTracker->isWindowEligibleForTilingIgnoringContext(canonicalId, effectiveScreen)) {
            return false;
        }
        QSize minSize;
        for (const PhosphorEngine::IPlacementEngine* engine : std::as_const(m_lifecycleEngines)) {
            if (engine->isWindowTracked(canonicalId)) {
                minSize = engine->windowMinimumSize(canonicalId);
                break;
            }
        }
        PhosphorProtocol::WindowOpenedEntry entry{canonicalId, effectiveScreen, qMax(0, minSize.width()),
                                                  qMax(0, minSize.height())};
        entry.focusEligible = focusEligible;
        dispatchOpenToClaimingEngine(entry, /*allowPark=*/true, /*allowCrossScreenClaim=*/false);
        return true;
    };

    // The window changes no screen here, so no float after it continues the one of the engine.
    const auto releaseHere = [this, &canonicalId] {
        releaseWindowTracking(canonicalId);
        if (m_windowTracker) {
            m_windowTracker->forgetReleasedEngineFloat(canonicalId);
        }
    };

    switch (edge.kind) {
    case WindowContextEdge::Kind::Unclassifiable:
        return verdict;
    case WindowContextEdge::Kind::StayedHidden:
        if (edge.leftAnId) {
            verdict.insert(QStringLiteral("releaseLocalClaims"), true);
            verdict.insert(QStringLiteral("action"), QStringLiteral("stayed_hidden_released"));
        }
        return verdict;
    case WindowContextEdge::Kind::Departed:
        if (edge.genuineMove && trackedAfter) {
            releaseHere();
        }
        if (wasTrackedBefore || managed) {
            verdict.insert(QStringLiteral("releaseLocalClaims"), true);
            verdict.insert(QStringLiteral("action"), QStringLiteral("departed"));
        }
        return verdict;
    case WindowContextEdge::Kind::Arrived:
        if (!managed) {
            if (!edge.becameEverywhere && (edge.genuineMove || edge.onlyInView)) {
                if (trackedAfter) {
                    releaseHere();
                }
                const bool owedFree =
                    edge.genuineMove && (wasTiledBefore || m_owedFreePlacementFromTiling.contains(canonicalId));
                forgetTiledWindow(canonicalId);
                m_owedFreePlacementFromTiling.remove(canonicalId);
                verdict.insert(QStringLiteral("releaseLocalClaims"), true);
                verdict.insert(QStringLiteral("action"), QStringLiteral("arrived_unmanaged"));
                if (owedFree && !wasFloating && !windowIsMinimizedOrFullscreen() && m_windowTracker) {
                    const bool restored =
                        m_windowTracker->restoreValidatedPreTileGeometry(canonicalId, effectiveScreen);
                    verdict.insert(QStringLiteral("restoredFreeGeometry"), restored);
                }
            }
            return verdict;
        }
        m_owedFreePlacementFromTiling.remove(canonicalId);
        if (m_windowTracker && m_windowTracker->isWindowExcluded(canonicalId, effectiveScreen)) {
            if (trackedAfter) {
                releaseHere();
            }
            verdict.insert(QStringLiteral("releaseLocalClaims"), true);
            verdict.insert(QStringLiteral("action"), QStringLiteral("arrived_excluded"));
            return verdict;
        }
        {
            const bool focusArrival = edge.genuineMove || edge.becameEverywhere;
            verdict.insert(QStringLiteral("focusArrival"), focusArrival);
            const bool heldOnScreenInView =
                std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](const auto* engine) {
                    const QString held = engine->heldScreenForWindow(canonicalId);
                    return !held.isEmpty() && PhosphorScreens::ScreenIdentity::screensMatch(held, effectiveScreen);
                });
            if (heldOnScreenInView && !focusArrival) {
                verdict.insert(QStringLiteral("action"), QStringLiteral("arrived_tiled"));
                return verdict;
            }
            if (dispatchArrival(focusArrival)) {
                verdict.insert(QStringLiteral("action"), QStringLiteral("arrived_tiled"));
            }
        }
        return verdict;
    case WindowContextEdge::Kind::StayedInView:
        if (edge.becameEverywhere) {
            return verdict;
        }
        if (edge.leftEverywhere && managed) {
            if (!trackedAfter && dispatchArrival(/*focusEligible=*/false)) {
                verdict.insert(QStringLiteral("action"), QStringLiteral("arrived_tiled"));
            }
            return verdict;
        }
        if (!managed && (wasTrackedBefore || trackedAfter) && edge.onlyInView) {
            if (trackedAfter) {
                releaseHere();
            }
            forgetTiledWindow(canonicalId);
            m_owedFreePlacementFromTiling.remove(canonicalId);
            verdict.insert(QStringLiteral("releaseLocalClaims"), true);
            verdict.insert(QStringLiteral("action"), QStringLiteral("stayed_unmanaged"));
        }
        return verdict;
    }
    return verdict;
}

QVariantMap TilingService::applyDesktopSwitch(const QStringList& removedScreens)
{
    QStringList demotedWindowIds;
    QStringList restoredWindowIds;
    QStringList fullscreenDemotedWindowIds;
    QStringList geometryRestoredWindowIds;

    QSet<QString> removedSet;
    for (const QString& screen : removedScreens) {
        if (screen.isEmpty()) {
            continue;
        }
        removedSet.insert(screen);
        const QString normalized = normalizeContextScreen(m_screenManager, screen);
        if (!normalized.isEmpty()) {
            removedSet.insert(normalized);
        }
        if (m_windowTracker) {
            const QString resolved = m_windowTracker->resolveScreenIdForContext(screen);
            if (!resolved.isEmpty()) {
                removedSet.insert(resolved);
            }
        }
    }

    auto screenIsRemoved = [&removedSet](const QString& screenId) {
        if (removedSet.contains(screenId)) {
            return true;
        }
        for (const QString& removed : std::as_const(removedSet)) {
            if (PhosphorScreens::ScreenIdentity::screensMatch(screenId, removed)) {
                return true;
            }
        }
        return false;
    };

    if (!removedSet.isEmpty() && m_windowRegistry && m_windowTracker) {
        const QString currentActivity =
            m_windowTracker->layoutRegistry() ? m_windowTracker->layoutRegistry()->currentActivity() : QString();

        const QStringList instances = m_windowRegistry->instanceIds();
        for (const QString& instanceId : instances) {
            const auto meta = m_windowRegistry->metadata(instanceId);
            if (!meta) {
                continue;
            }
            const QString windowId = m_windowRegistry->canonicalizeForLookup(instanceId);
            const QRect frame = m_windowTracker->frameGeometry(windowId);
            QString screenId = m_windowTracker->screenOfStripPlace(windowId);
            // The strip is gone when its own output stopped to scroll. The window still stands at its last tile.
            if (screenId.isEmpty() && m_windowTracker->isSettledManagedFrame(windowId, frame)) {
                screenId = lastTiledScreen(windowId);
            }
            if (screenId.isEmpty() && m_screenManager) {
                if (frame.isValid()) {
                    screenId = WindowTrackingInternal::screenContaining(m_screenManager, frame.center());
                }
            }
            if (screenId.isEmpty()) {
                screenId = m_windowTracker->resolveScreenForWindow(windowId);
            }
            if (screenId.isEmpty()) {
                screenId = trackedScreenForWindow(windowId);
            }
            if (screenId.isEmpty() || !screenIsRemoved(screenId)) {
                continue;
            }

            const PhosphorEngine::DesktopSpan span = spanFor(*meta, windowId);
            const int shownDesktop = WindowTrackingInternal::shownDesktop(*m_windowTracker, screenId);
            const QSet<QString> activities = activitySetOf(*meta);
            const bool desktopInView = span.sticky || (shownDesktop >= 1 && span.desktops.contains(shownDesktop));
            const bool activityInView =
                currentActivity.isEmpty() || WindowContextEdge::covers(activities, currentActivity);

            const bool trackedByEngine = !enginesTrackingWindow(windowId).isEmpty();
            const bool tiledInEngine =
                std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](const auto* engine) {
                    return engine->isWindowTiled(windowId);
                });
            const bool floatingInLifecycle =
                std::any_of(m_lifecycleEngines.cbegin(), m_lifecycleEngines.cend(), [&](const auto* engine) {
                    return engine->isWindowTracked(windowId) && !engine->isWindowTiled(windowId);
                });
            const bool inCurrentTiled = m_lastTiledWindowsPerScreen.value(screenId).contains(windowId);
            const bool inKnownTiled = m_knownTiledWindowsPerScreen.value(screenId).contains(windowId);
            const bool owedFree = m_owedFreePlacementFromTiling.contains(windowId);

            // Pass 1: windows on the departed desktop or activity are demoted without restoring geometry.
            if (!desktopInView || !activityInView) {
                if (trackedByEngine || inCurrentTiled || inKnownTiled) {
                    demotedWindowIds.append(windowId);
                }
                continue;
            }

            // Pass 2: windows on the arrived non-tiling desktop restore pre-tile geometry when eligible.
            const bool spansDesktops = span.sticky || span.desktops.size() > 1;
            const bool spansActivities = !currentActivity.isEmpty() && (activities.isEmpty() || activities.size() > 1);
            if (spansDesktops || spansActivities) {
                continue;
            }
            if (m_windowTracker->isWindowFloating(windowId) || floatingInLifecycle) {
                continue;
            }

            const bool wasTiled = inCurrentTiled || inKnownTiled || owedFree || tiledInEngine;
            if (!wasTiled) {
                continue;
            }

            auto dropTiledTracking = [&]() {
                if (auto it = m_lastTiledWindowsPerScreen.find(screenId); it != m_lastTiledWindowsPerScreen.end()) {
                    it.value().remove(windowId);
                    if (it.value().isEmpty()) {
                        m_lastTiledWindowsPerScreen.erase(it);
                    }
                }
                if (auto it = m_knownTiledWindowsPerScreen.find(screenId); it != m_knownTiledWindowsPerScreen.end()) {
                    it.value().remove(windowId);
                    if (it.value().isEmpty()) {
                        m_knownTiledWindowsPerScreen.erase(it);
                    }
                }
                m_owedFreePlacementFromTiling.remove(windowId);
            };

            if (meta->isFullscreen.value_or(false)) {
                dropTiledTracking();
                fullscreenDemotedWindowIds.append(windowId);
                continue;
            }

            dropTiledTracking();
            restoredWindowIds.append(windowId);
            if (!meta->isMinimized.value_or(false)
                && m_windowTracker->restoreValidatedPreTileGeometry(windowId, screenId)) {
                geometryRestoredWindowIds.append(windowId);
            }
        }
    }

    demotedWindowIds.sort();
    restoredWindowIds.sort();
    fullscreenDemotedWindowIds.sort();
    geometryRestoredWindowIds.sort();

    QVariantMap result;
    result.insert(QStringLiteral("demotedWindowIds"), demotedWindowIds);
    result.insert(QStringLiteral("restoredWindowIds"), restoredWindowIds);
    result.insert(QStringLiteral("fullscreenDemotedWindowIds"), fullscreenDemotedWindowIds);
    result.insert(QStringLiteral("geometryRestoredWindowIds"), geometryRestoredWindowIds);
    return result;
}

} // namespace PhosphorEngineRuntime
