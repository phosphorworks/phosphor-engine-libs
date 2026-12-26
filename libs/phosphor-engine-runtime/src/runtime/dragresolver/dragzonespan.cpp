// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorContext/ContextResolver.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <QScopedValueRollback>
#include <QScreen>
#include <QUuid>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorEngineRuntime/Interfaces.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorScreens/Manager.h>

/**
 * @file
 * @brief The two multi-zone modifier handlers: zone span (paint a rectangle of
 * zones) and multi-zone (union two zones under the cursor).
 *
 * Split out of drag.cpp. Both run off a dragMoved tick, both resolve their
 * screen through prepareHandlerContext, and both write the same
 * m_currentMultiZoneGeometry / m_paintedZoneIds state the drop reads, so they
 * belong together and apart from the tick that dispatches them.
 */

namespace PhosphorEngineRuntime {

void DragResolver::handleZoneSpanModifier(int x, int y)
{
    QScreen* screen = nullptr;
    QString screenId;
    auto* layout = prepareHandlerContext(x, y, screen, screenId);
    if (!layout) {
        return;
    }

    // Clear stale multi-zone state from proximity mode when transitioning to paint-to-span
    if (m_isMultiZoneMode && m_paintedZoneIds.isEmpty()) {
        m_currentAdjacentZoneIds.clear();
        m_isMultiZoneMode = false;
        m_currentMultiZoneGeometry = QRect();
    }

    // Find zone at cursor position using layout's smallest-area heuristic
    // (zone geometry already recalculated to absolute coords by prepareHandlerContext)
    PhosphorZones::Zone* foundZone = layout->zoneAtPoint(QPointF(x, y));

    // Accumulate painted zones (never remove during a paint drag)
    bool paintedChanged = false;
    if (foundZone && !m_paintedZoneIds.contains(foundZone->id())) {
        m_paintedZoneIds.insert(foundZone->id());
        paintedChanged = true;
    }

    if (!paintedChanged && screenId == m_currentZoneScreenId && !m_currentAdjacentZoneIds.isEmpty()) {
        return;
    }

    // Build zone list from painted zones, then expand using same raycast algorithm as editor
    if (!m_paintedZoneIds.isEmpty()) {
        QVector<PhosphorZones::Zone*> paintedZones;
        for (auto* zone : layout->zones()) {
            if (m_paintedZoneIds.contains(zone->id())) {
                paintedZones.append(zone);
            }
        }

        if (!paintedZones.isEmpty()) {
            // Use same raycasting/intersection algorithm as detectMultiZone and editor:
            // expand to include all zones that intersect the bounding rect of painted zones
            m_zoneDetector->setLayout(layout);
            QVector<PhosphorZones::Zone*> zonesToSnap = m_zoneDetector->expandPaintedZonesToRect(paintedZones);

            if (zonesToSnap.isEmpty()) {
                return;
            }

            QRectF combinedGeom = computeCombinedZoneGeometry(zonesToSnap, screen, layout, screenId);

            // Update multi-zone state from expanded zones (what we actually snap to)
            QVector<QUuid> zoneIds;
            zoneIds.reserve(zonesToSnap.size());
            for (auto* zone : zonesToSnap) {
                zoneIds.append(zone->id());
            }

            m_currentZoneId = zonesToSnap.first()->id().toString();
            // The screen the geometry below is absolute on. This is the
            // co-key of handleMultiZoneModifier's change gate: leaving it
            // stale lets a later same-zone-id tick on another screen skip
            // the refresh and keep this screen's absolute rect.
            m_currentZoneScreenId = screenId;
            m_currentAdjacentZoneIds = zoneIds;
            m_isMultiZoneMode = (zonesToSnap.size() > 1);
            m_currentMultiZoneGeometry = GeometryUtils::snapToRect(combinedGeom);
            if (zonesToSnap.size() == 1) {
                m_currentZoneGeometry = GeometryUtils::snapToRect(combinedGeom);
            }

            // Highlight expanded zones (raycasted) so user sees what they are actually snapping to
            m_zoneDetector->highlightZones(zonesToSnap);
            m_overlayService->highlightZones(zoneIdsToStringList(zoneIds));
        }
    }
}

void DragResolver::handleMultiZoneModifier(int x, int y)
{
    QScreen* screen = nullptr;
    QString screenId;
    auto* layout = prepareHandlerContext(x, y, screen, screenId);
    if (!layout) {
        return;
    }

    m_zoneDetector->setLayout(layout);

    // Drop proxy first: a shell-registered miniature of this screen's zones
    // (registerDropProxy) stands in for the real zones while the cursor is
    // inside it. The cell under the cursor resolves to its real zone and
    // takes the single-zone arm below unchanged, so the overlay lights the
    // full-size zone and the drop commits there; inside the miniature but
    // over no cell, or over a cell whose zone the current layout does not
    // have (a stale registration), is no target. Multi-zone detection never
    // runs over the proxy: the miniature draws single cells only.
    const DropProxyRegistry::Resolution proxied = resolveDropProxyAt(screen, screenId, x, y);
    if (proxied.hit != DropProxyRegistry::Hit::Outside) {
        PhosphorZones::Zone* zone =
            proxied.hit == DropProxyRegistry::Hit::Cell ? layout->zoneById(QUuid(proxied.zoneId)) : nullptr;
        if (zone) {
            applySingleZoneTarget(zone, screen, screenId, layout);
        } else {
            clearZoneTarget();
        }
        return;
    }

    // Convert cursor position to screen-relative coordinates for detection
    QPointF cursorPos(static_cast<qreal>(x), static_cast<qreal>(y));

    // Call detectMultiZone instead of detectZone
    PhosphorZones::ZoneDetectionResult result = m_zoneDetector->detectMultiZone(cursorPos);

    if (result.isMultiZone && result.primaryZone) {
        const QUuid primaryUuid = result.primaryZone->id();
        bool unchanged = (screenId == m_currentZoneScreenId && m_isMultiZoneMode && !m_currentZoneId.isEmpty()
                          && QUuid::fromString(m_currentZoneId) == primaryUuid && !m_currentAdjacentZoneIds.isEmpty()
                          && m_currentAdjacentZoneIds.at(0) == primaryUuid);
        if (unchanged) {
            qsizetype idx = 1;
            for (PhosphorZones::Zone* zone : result.adjacentZones) {
                if (zone && zone->id() != primaryUuid) {
                    if (idx >= m_currentAdjacentZoneIds.size() || m_currentAdjacentZoneIds.at(idx) != zone->id()) {
                        unchanged = false;
                        break;
                    }
                    ++idx;
                }
            }
            if (unchanged && idx != m_currentAdjacentZoneIds.size()) {
                unchanged = false;
            }
        }

        if (!unchanged) {
            m_currentZoneId = primaryUuid.toString();
            m_currentZoneScreenId = screenId;
            m_currentAdjacentZoneIds.clear();
            m_currentAdjacentZoneIds.reserve(result.adjacentZones.size() + 1);
            m_currentAdjacentZoneIds.append(primaryUuid);

            QVector<PhosphorZones::Zone*> zonesToHighlight;
            zonesToHighlight.reserve(result.adjacentZones.size() + 1);
            zonesToHighlight.append(result.primaryZone);
            for (PhosphorZones::Zone* zone : result.adjacentZones) {
                if (zone && zone->id() != primaryUuid) {
                    m_currentAdjacentZoneIds.append(zone->id());
                }
                if (zone && zone != result.primaryZone) {
                    zonesToHighlight.append(zone);
                }
            }
            m_isMultiZoneMode = true;

            m_currentMultiZoneGeometry =
                GeometryUtils::snapToRect(computeCombinedZoneGeometry(zonesToHighlight, screen, layout, screenId));
            m_zoneDetector->highlightZones(zonesToHighlight);
            m_overlayService->highlightZones(zoneIdsToStringList(m_currentAdjacentZoneIds));
        }
    } else if (result.primaryZone) {
        // Single zone detected (fallback from multi-zone detection)
        applySingleZoneTarget(result.primaryZone, screen, screenId, layout);
    } else {
        clearZoneTarget();
    }
}

void DragResolver::applySingleZoneTarget(PhosphorZones::Zone* zone, QScreen* screen, const QString& screenId,
                                         PhosphorZones::Layout* layout)
{
    if (screenId == m_currentZoneScreenId && !m_isMultiZoneMode && !m_currentZoneId.isEmpty()
        && QUuid::fromString(m_currentZoneId) == zone->id()) {
        return;
    }
    const QString zoneId = zone->id().toString();
    m_currentZoneId = zoneId;
    m_currentZoneScreenId = screenId;
    m_currentAdjacentZoneIds.clear();
    m_isMultiZoneMode = false;
    m_zoneDetector->highlightZone(zone);
    m_overlayService->highlightZone(zoneId);

    m_currentZoneGeometry = GeometryUtils::getZoneGeometryForScreen(m_screenManager, zone, screen, screenId, layout,
                                                                    m_settings, m_layoutManager);
    m_currentMultiZoneGeometry = QRect();
}

void DragResolver::dismissZoneSelector()
{
    if (m_zoneSelectorShown) {
        m_zoneSelectorShown = false;
        m_zoneSelectorShownOn.clear();
        m_overlayService->hideZoneSelector();
        m_overlayService->clearSelectedZone();
    }
}

void DragResolver::aimAtRelease(int x, int y)
{
    if (m_snapCancelled || (x == m_lastTickCursorX && y == m_lastTickCursorY)) {
        return;
    }
    const ScreenResolution release = resolveScreenAt(QPointF(x, y));
    // On a screen that an engine runs, settleDragInsertPreviewAt() aims the preview at the release.
    if (release.screenId.isEmpty() || dragInsertEngineFor(release.screenId)) {
        return;
    }
    // The keys and buttons of the last tick decide, because they can go up just before the release.
    if (m_aimsBySpan) {
        handleZoneSpanModifier(x, y);
    } else if (m_aimsByTrigger
               || resolveDropProxyAt(release.qscreen, release.screenId, x, y).hit != DropProxyRegistry::Hit::Outside) {
        dismissZoneSelector();
        handleMultiZoneModifier(x, y);
    } else if (m_aimsAtDropProxy) {
        clearZoneTarget();
    }
}

bool DragResolver::aimAcrossScreens(const QString& windowId, int x, int y, int modifiers, int mouseButtons)
{
    using PhosphorProtocol::DragBypassReason;
    const bool isActive = windowId == m_draggedWindowId;
    const ScreenResolution release = resolveScreenAt(QPointF(x, y));
    if (release.screenId.isEmpty()
        || PhosphorScreens::ScreenIdentity::screensMatch(m_currentDragPolicy.screenId, release.screenId)) {
        return false;
    }
    const bool isToEngine = dragInsertEngineFor(release.screenId) != nullptr;
    if (isToEngine) {
        // Also a drag that waits for a trigger, because the engine can insert without one.
        if ((!isActive && windowId != m_pendingSnapDragWindowId)
            || (m_contextResolver && m_contextResolver->isDisabled(m_contextResolver->handleFor(release.screenId)))) {
            return false;
        }
    } else {
        // After Escape and the key again, a live preview keeps dragMoved() from clearing m_snapCancelled. The tick for
        // the release clears it when the key is down.
        const bool isEscaped = m_snapCancelled && !m_triggerReleasedAfterCancel;
        if (!isActive || m_currentDragPolicy.bypassReason == DragBypassReason::None || isEscaped) {
            return false;
        }
    }
    if (!m_hasReport && (isActive ? m_originalGeometry : m_pendingSnapDragGeometry).contains(x, y)) {
        // A click with the move key also starts a move. On a window that lies across two screens, it is not a drop.
        return false;
    }
    const PhosphorProtocol::DragPolicy policy = m_currentDragPolicy;
    const bool isReorder = m_dragReorderActive;
    {
        const QScopedValueRollback<bool> atRelease(m_isAtRelease, true);
        updateDragCursor(windowId, x, y, m_hasReport ? m_lastTickModifiers : modifiers,
                         m_hasReport ? m_lastTickMouseButtons : mouseButtons);
    }
    if (isToEngine) {
        const PhosphorEngine::IPlacementEngine* const preview = dragInsertPreviewEngine();
        // A tile can also come over a snapping screen. Its engine still holds it, and the compositor floats it.
        const auto holds = [&windowId](const PhosphorEngine::IPlacementEngine* engine) {
            return engine && !engine->heldScreenForWindow(windowId).isEmpty();
        };
        return policy.bypassReason == DragBypassReason::None && windowId == m_draggedWindowId
            && !holds(m_autotileEngine) && !holds(m_scrollEngine)
            && !(preview
                 && PhosphorScreens::ScreenIdentity::screensMatch(preview->dragInsertPreviewScreenId(),
                                                                  release.screenId));
    }
    if (m_currentDragPolicy.bypassReason != DragBypassReason::None || m_currentZoneId.isEmpty()) {
        // No zone, so the compositor floats the window as the policy that it knows says.
        m_currentDragPolicy = policy;
        m_dragReorderActive = isReorder;
    }
    return false;
}

bool DragResolver::isLastTickAt(const QPoint& release) const
{
    // Without a tick, the last one is from another drag, and there is nothing to aim again.
    return !m_hasDragTick || release == QPoint(m_lastTickCursorX, m_lastTickCursorY);
}

void DragResolver::aimSelectorAtRelease(const QString& screenId, const QPoint& release)
{
    if (!m_zoneSelectorShown || isLastTickAt(release)) {
        return;
    }
    if (PhosphorScreens::ScreenIdentity::screensMatch(m_zoneSelectorShownOn, screenId)) {
        // It is open there, so this moves its selection or closes it.
        checkZoneSelectorTrigger(release.x(), release.y());
    } else {
        dismissZoneSelector();
    }
}

void DragResolver::aimPreviewAtRelease(PhosphorEngine::IPlacementEngine* engine, const QString& screenId,
                                       const QPoint& release)
{
    using PhosphorScreens::ScreenIdentity::screensMatch;
    // The automatic scroll of a strip sets the target itself, and a selection in the popup goes before the pointer.
    if (!engine || isLastTickAt(release) || engine->dragAutoScrollActive()
        || !screensMatch(engine->dragInsertPreviewScreenId(), screenId)
        || (m_overlayService && m_overlayService->hasSelectedStripTarget()
            && screensMatch(m_overlayService->selectedStripTargetScreenId(), screenId))) {
        return;
    }
    if (const auto target = engine->computeDragInsertTargetAtPoint(screenId, release); target.isValid()) {
        engine->updateDragInsertPreview(target);
    }
}

void DragResolver::clearZoneTarget()
{
    // No zone under the cursor: drop the target only when there was one, so
    // an idle tick does not re-clear the overlay every frame.
    if (!m_currentZoneId.isEmpty() || m_isMultiZoneMode) {
        m_currentZoneId.clear();
        m_currentZoneScreenId.clear();
        m_currentAdjacentZoneIds.clear();
        m_isMultiZoneMode = false;
        m_currentZoneGeometry = QRect();
        m_currentMultiZoneGeometry = QRect();
        m_zoneDetector->clearHighlights();
        m_overlayService->clearHighlight();
    }
}

DropProxyRegistry::Resolution DragResolver::resolveDropProxyAt(QScreen* screen, const QString& screenId, int x,
                                                               int y) const
{
    if (m_dropProxies.count() == 0 || screenId.isEmpty()) {
        return {};
    }
    // Proxies are registered per physical output (the shell's bar lives on
    // one), in that output's logical coordinates with the origin at its
    // top-left. A virtual-screen id resolves to its
    // physical output, and the cursor is re-based onto the output's origin.
    const QString physicalId = PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId);
    QPoint origin;
    bool hasOrigin = false;
    if (m_screenManager) {
        const QRect geom = m_screenManager->screenGeometry(physicalId);
        if (geom.isValid()) {
            origin = geom.topLeft();
            hasOrigin = true;
        }
    }
    if (!hasOrigin && screen) {
        origin = screen->geometry().topLeft();
        hasOrigin = true;
    }
    if (!hasOrigin) {
        return {};
    }
    return m_dropProxies.resolve(physicalId, QPoint(x, y) - origin);
}

void DragResolver::clearDropProxyTargetCache()
{
    m_dropProxyTargetActive = false;
    m_dropProxyTargetScreenId.clear();
    m_dropProxyTargetCellId.clear();
    m_dropProxyTargetAsTab = false;
}

void DragResolver::dropProxyOwnerGone(const QString& owner)
{
    // The registry owns the screen-equivalence rule and stores the owner in
    // the same slot as the proxy, so this cannot retire a proxy that now
    // belongs to a different peer under an alternate spelling of the same
    // output.
    const QStringList dropped = m_dropProxies.unregisterProxiesOwnedBy(owner);
    for (const QString& screenId : dropped) {
        qCInfo(lcDbusWindow) << "drop proxy owner" << owner << "went away; retired the proxy on" << screenId;
        if (m_dropProxyTargetActive
            && PhosphorScreens::ScreenIdentity::belongsToPhysicalScreen(
                m_dropProxyTargetScreenId, PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId))) {
            clearDropProxyTargetCache();
            cancelDragInsertPreviewsForScreen(screenId);
        }
    }
}

DropProxyRegistration DragResolver::registerDropProxy(const QString& screenId, const QString& proxyJson,
                                                      const QString& owner)
{
    // A proxy outlives every individual drag, so it is tied to the life of the
    // peer that asked for it. A caller with no peer (the unit tests, the
    // daemon) registers unowned.
    //
    // A proxy another live peer registered is that peer's to replace: a second
    // peer could otherwise retarget every snap drop on the screen to zones of
    // its choosing. A peer that dies loses its proxies through
    // dropProxyOwnerGone, so a restarted shell registers into an empty slot.
    const QString current = m_dropProxies.ownerOf(screenId);
    if (!owner.isEmpty() && !current.isEmpty() && current != owner) {
        qCWarning(lcDbusWindow) << "registerDropProxy: refusing" << owner << "- the proxy on" << screenId
                                << "belongs to" << current;
        return DropProxyRegistration::RefusedOwner;
    }
    if (!m_dropProxies.registerProxy(screenId, proxyJson, owner)) {
        return DropProxyRegistration::Rejected;
    }
    qCDebug(lcDbusWindow) << "registerDropProxy: screen" << screenId;
    return DropProxyRegistration::Registered;
}

bool DragResolver::unregisterDropProxy(const QString& screenId, const QString& owner)
{
    // Only the peer that registered a proxy drops it: any other could
    // otherwise switch the shell's placement map off as a drop target. A
    // caller with no peer and an unowned proxy are not checked.
    const QString current = m_dropProxies.ownerOf(screenId);
    if (!owner.isEmpty() && !current.isEmpty() && current != owner) {
        qCWarning(lcDbusWindow) << "unregisterDropProxy: refusing" << owner << "- the proxy on" << screenId
                                << "belongs to" << current;
        return false;
    }
    m_dropProxies.unregisterProxy(screenId);
    if (m_dropProxyTargetActive
        && PhosphorScreens::ScreenIdentity::belongsToPhysicalScreen(
            m_dropProxyTargetScreenId, PhosphorIdentity::VirtualScreenId::extractPhysicalId(screenId))) {
        clearDropProxyTargetCache();
        cancelDragInsertPreviewsForScreen(screenId);
    }
    return true;
}

} // namespace PhosphorEngineRuntime
