// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Own header
#include <PhosphorTileEngine/AutotileEngine.h>

// Project headers
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ITileAlgorithmRegistry.h>
#include <PhosphorGeometry/GeometryUtils.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/NavigationController.h>
#include <PhosphorTileEngine/PerScreenConfigResolver.h>
#include <PhosphorTiles/AlgorithmPreviewParams.h>
#include <PhosphorTiles/TilingAlgorithm.h>
// DwindleMemoryAlgorithm.h no longer needed — prepareTilingState() is virtual on PhosphorTiles::TilingAlgorithm
#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/SplitTreeResize.h>
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include "tileenginelogging.h"
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/VirtualScreen.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include "engine_internal.h"
#include "interactive_resize_p.h"

// Qt and std
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QScopeGuard>
#include <QScreen>
#include <QTimer>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>

namespace PhosphorTileEngine {

namespace {
// Union the rendered zones of every leaf under @p node into @p bbox. Leaves are
// matched to zones by looking their window id up in @p tiled (parallel to
// @p zones), so this makes no assumption about leaf/zone ordering. Depth-guarded
// like the rest of the SplitTree recursion.
void unionSubtreeZones(const PhosphorTiles::SplitNode* node, const QStringList& tiled, const QVector<QRect>& zones,
                       QRect& bbox, int depth = 0)
{
    if (!node || depth > PhosphorTiles::AutotileDefaults::MaxRuntimeTreeDepth) {
        return;
    }
    if (node->isLeaf()) {
        const int idx = tiled.indexOf(node->windowId);
        if (idx >= 0 && idx < zones.size()) {
            bbox = bbox.united(zones[idx]);
        }
        return;
    }
    unionSubtreeZones(node->first.get(), tiled, zones, bbox, depth + 1);
    unionSubtreeZones(node->second.get(), tiled, zones, bbox, depth + 1);
}

// The rendered extent of a split = bounding box of its subtree's zones. Read
// from the currently rendered zones (not recomputed from the tree) so the
// interactive-resize edge→ratio math stays in the same coordinate space as the
// compositor-reported window frame.
QRect subtreeBoundingRect(const PhosphorTiles::SplitNode* split, const QStringList& tiled, const QVector<QRect>& zones)
{
    QRect bbox;
    unionSubtreeZones(split, tiled, zones, bbox);
    return bbox;
}
} // namespace

void AutotileEngine::onWindowResized(const QString& rawWindowId, const QRect& oldFrame, const QRect& newFrame,
                                     const QString& screenId)
{
    if (rawWindowId.isEmpty() || !oldFrame.isValid() || !newFrame.isValid()) {
        return;
    }

    // Resolve to the canonical instance id that keys m_states, the
    // TilingState, and the SplitTree. The daemon calls this public boundary with
    // the raw id (like every other IPlacementEngine override here); without this
    // a window whose app class was renamed mid-session would pass the adaptor's
    // canonicalizing screenForTrackedWindow guard but then miss every lookup
    // below and silently drop the reflow. Lookup-only (no canonical-key mutation)
    // since a resize is not a window-registration point.
    const QString windowId = canonicalizeForLookup(rawWindowId);

    // The daemon resolved screenId from the same window→state map, so treat it as
    // authoritative. Resolve the owning state with a pure lookup: stateForWindow
    // never creates state, whereas tilingStateForScreen would insert an empty
    // TilingState for a known-but-stateless screen that then just fails the guards
    // below. stateForWindow returns the state stored for the window's
    // TilingStateKey; the ownerScreen != resolvedScreen check below then enforces
    // that the state's screen agrees with the daemon-supplied one.
    const QString resolvedScreen = screenId;
    if (resolvedScreen.isEmpty() || !isAutotileScreen(resolvedScreen)) {
        return;
    }
    QString ownerScreen;
    PhosphorTiles::TilingState* state = stateForWindow(windowId, &ownerScreen);
    if (!state || ownerScreen != resolvedScreen) {
        return;
    }

    // Floating windows are not part of the tiling — they never reflow neighbors.
    if (state->isFloating(windowId)) {
        return;
    }

    PhosphorTiles::TilingAlgorithm* algo = effectiveAlgorithm(resolvedScreen);
    if (!algo) {
        return;
    }

    // Need at least two tiled windows for a neighbor to absorb the resize. The
    // exception is an algorithm that owns the single-window layout and records
    // the resize itself through the hook (e.g. a centered layout remembering a
    // per-monitor width): it has no neighbor to reflow but still wants the
    // event. The exception excludes memory/tree algorithms: their reflow is
    // Tier A below, which bails for a lone window (leafCount < 2), so admitting
    // one here would swallow the resize before the hook (Tier B) could run.
    if (state->tiledWindowCount() < 2
        && !(state->tiledWindowCount() == 1 && algo->supportsSingleWindow() && algo->supportsResizeHook()
             && !algo->supportsMemory())) {
        return;
    }

    // Cross-output guard: if the resize carried the window's center off its
    // screen, this is a monitor handoff — let windowScreenChanged own the
    // reassignment rather than reflowing a layout the window is leaving. Use the
    // full screen rect, not the strut-inset work area, so a window whose center
    // legitimately lands under a panel is not misread as having left the screen.
    // ScreenManager::screenGeometry() resolves both physical and virtual
    // (region-bounded) IDs to their full rect; the engine's available-geometry
    // helper is only a last resort when the manager has no tracked rect for the id.
    QRect screen;
    if (m_screenManager) {
        screen = m_screenManager->screenGeometry(resolvedScreen);
    }
    if (!screen.isValid()) {
        screen = screenGeometry(resolvedScreen);
    }
    if (screen.isValid() && !screen.contains(newFrame.center())) {
        return;
    }

    // Tier A — tree/memory algorithms reflow gap-free by adjusting the split
    // ratio of the ancestor split that owns each moved edge. These keep the
    // adjustment in the SplitTree, not state.splitRatio, so they are
    // intentionally outside the m_userTunedSplitRatio mechanism — no
    // noteSplitRatioUserTuned here.
    if (algo->supportsMemory()) {
        if (applyTreeResizeReflow(state, windowId, oldFrame, newFrame, resolvedScreen)) {
            retileAfterOperation(resolvedScreen, true);
        }
        return;
    }

    // Tier B — a non-tree algorithm that opts into the resize hook records the
    // adjustment (typically into TilingState::scriptState) before we retile; the
    // follow-up retile then lays the windows out honoring it. Algorithms without
    // the hook have no reflow model and leave the user's manual geometry as-is.
    if (algo->supportsResizeHook()) {
        const int threshold = PhosphorTiles::AutotileDefaults::ResizeEdgeMoveThresholdPx;
        const bool leftMoved = std::abs(newFrame.x() - oldFrame.x()) > threshold;
        const bool rightMoved =
            std::abs((newFrame.x() + newFrame.width()) - (oldFrame.x() + oldFrame.width())) > threshold;
        const bool topMoved = std::abs(newFrame.y() - oldFrame.y()) > threshold;
        const bool bottomMoved =
            std::abs((newFrame.y() + newFrame.height()) - (oldFrame.y() + oldFrame.height())) > threshold;
        PhosphorTiles::ResizeEvent ev;
        ev.index = state->tiledWindows().indexOf(windowId);
        // Defensive backstop: the window cleared the floating and tracked guards
        // above, so under both current overflow modes it is present in
        // tiledWindows() (Float floats over-cap windows — they return at the
        // floating guard — and Unlimited has no cap), meaning indexOf normally
        // succeeds. Guard the result anyway so a future overflow mode that keeps
        // a non-floating window out of the tiled list can never hand a -1 index
        // to the script hook.
        if (ev.index < 0) {
            return;
        }
        ev.oldRect = oldFrame;
        ev.newRect = newFrame;
        // Report at most one edge per axis. When both edges of an axis moved
        // together that axis translated (a move, not a resize), so neither edge
        // is reported — mirroring applyTreeResizeReflow and the per-axis
        // mutual-exclusion the ResizeEvent contract guarantees to scripts.
        ev.left = leftMoved && !rightMoved;
        ev.right = rightMoved && !leftMoved;
        ev.top = topMoved && !bottomMoved;
        ev.bottom = bottomMoved && !topMoved;
        if (ev.left || ev.right || ev.top || ev.bottom) {
            // The hook may apply a new split ratio to the state (ratio-based
            // algorithms reflow this way). If it did, mark the state user-tuned so
            // the change stays local to this screen+desktop+activity and survives a
            // settings refresh — exactly like an interactive master-ratio keystroke.
            const qreal ratioBefore = state->splitRatio();
            algo->onWindowResized(state, ev);
            if (!qFuzzyCompare(1.0 + state->splitRatio(), 1.0 + ratioBefore)) {
                noteSplitRatioUserTuned(resolvedScreen);
            }
            retileAfterOperation(resolvedScreen, true);
        }
    }
}

bool AutotileEngine::applyTreeResizeReflow(PhosphorTiles::TilingState* state, const QString& windowId,
                                           const QRect& oldFrame, const QRect& newFrame, const QString& screenId)
{
    using Edge = PhosphorTiles::SplitTree::Edge;

    PhosphorTiles::SplitTree* tree = state->splitTree();
    if (!tree || tree->leafCount() < 2 || !tree->leafForWindow(windowId)) {
        return false;
    }

    const QStringList tiled = state->tiledWindows();
    const QVector<QRect> zones = state->calculatedZones();
    // The reflow reads split extents from the rendered zones, so they must be in
    // lockstep with the tiled-window list. The divergence is usually transient:
    // while a capped layout (recalculateLayout sizes calculatedZones to
    // min(tiledCount, maxWindows, MaxZones)) is being applied, applyTiling has
    // not yet floated the over-cap windows out of tiledWindows(), so the lists
    // briefly differ in length. Float mode reconverges once applyTiling floats
    // the over-cap windows. Unlimited mode still caps zones at MaxZones (the
    // recalculateLayout clamp), so with >MaxZones tiled windows the divergence
    // recurs on every retile until applyTiling floats the excess. Bail rather
    // than read a stale/short vector — resizing during the divergence is a
    // no-op, which is fine.
    if (zones.isEmpty() || zones.size() != tiled.size()) {
        return false;
    }

    const int innerGap = effectiveInnerGap(screenId);
    const int threshold = PhosphorTiles::AutotileDefaults::ResizeEdgeMoveThresholdPx;

    // Identify which edge(s) moved. A resize moves at most one edge per axis; a
    // corner moves one on each axis. If both edges of an axis shifted together
    // that axis describes a translation (move), not a resize — skip it.
    struct EdgeMove
    {
        Edge edge;
        int newPos;
    };
    QVarLengthArray<EdgeMove, 2> moves;
    const int oldL = oldFrame.x();
    const int newL = newFrame.x();
    const int oldR = oldFrame.x() + oldFrame.width();
    const int newR = newFrame.x() + newFrame.width();
    const int oldT = oldFrame.y();
    const int newT = newFrame.y();
    const int oldB = oldFrame.y() + oldFrame.height();
    const int newB = newFrame.y() + newFrame.height();
    const bool leftMoved = std::abs(newL - oldL) > threshold;
    const bool rightMoved = std::abs(newR - oldR) > threshold;
    const bool topMoved = std::abs(newT - oldT) > threshold;
    const bool bottomMoved = std::abs(newB - oldB) > threshold;
    if (leftMoved != rightMoved) {
        moves.push_back(rightMoved ? EdgeMove{Edge::Right, newR} : EdgeMove{Edge::Left, newL});
    }
    if (topMoved != bottomMoved) {
        moves.push_back(bottomMoved ? EdgeMove{Edge::Bottom, newB} : EdgeMove{Edge::Top, newT});
    }
    if (moves.isEmpty()) {
        return false;
    }

    for (const EdgeMove& move : moves) {
        PhosphorTiles::SplitNode* split = tree->splitOwningEdge(windowId, move.edge);
        if (!split) {
            continue; // edge coincides with a screen boundary — nothing to resize
        }

        const QRect splitRect = subtreeBoundingRect(split, tiled, zones);
        if (!splitRect.isValid()) {
            continue;
        }

        const std::optional<qreal> ratio =
            PhosphorTiles::computeSplitRatioForEdgePosition(splitRect, innerGap, move.edge, move.newPos);
        if (!ratio.has_value()) {
            continue;
        }

        tree->resizeSplitNode(split, *ratio); // clamps to [MinSplitRatio, MaxSplitRatio]
    }

    // At least one edge moved past the threshold (moves is non-empty, checked
    // above), so the compositor has already committed an out-of-tile geometry
    // for the dragged window. Always retile to re-snap it onto its zone — even
    // when no split ratio actually changed because the edge was a screen
    // boundary or was already pinned at Min/MaxSplitRatio. Without this the
    // window would be stranded at its dragged size until the next incidental
    // retile.
    return true;
}

namespace {

int edgePositionOfRect(const QRect& rect, PhosphorTiles::SplitTree::Edge edge)
{
    using Edge = PhosphorTiles::SplitTree::Edge;
    switch (edge) {
    case Edge::Left:
        return rect.x();
    case Edge::Right:
        return rect.x() + rect.width();
    case Edge::Top:
        return rect.y();
    case Edge::Bottom:
        return rect.y() + rect.height();
    }
    return rect.x();
}

QRect applyDeltaToEdges(const QRect& initial, PhosphorEngine::ResizeEdges edges, const QPoint& totalDelta,
                        const QSize& minSize, const QRect& bounds)
{
    int l = initial.x();
    int r = initial.x() + initial.width();
    int t = initial.y();
    int b = initial.y() + initial.height();

    const bool left = edges.testFlag(PhosphorEngine::ResizeEdge::Left);
    const bool right = edges.testFlag(PhosphorEngine::ResizeEdge::Right);
    const bool top = edges.testFlag(PhosphorEngine::ResizeEdge::Top);
    const bool bottom = edges.testFlag(PhosphorEngine::ResizeEdge::Bottom);

    const int minW = std::max(1, minSize.width());
    const int minH = std::max(1, minSize.height());

    if (left != right) {
        if (left) {
            const int maxL = std::max(bounds.x(), r - minW);
            l = std::clamp(l + totalDelta.x(), bounds.x(), maxL);
        } else {
            const int maxR = bounds.x() + bounds.width();
            const int minR = std::min(maxR, l + minW);
            r = std::clamp(r + totalDelta.x(), minR, maxR);
        }
    }
    if (top != bottom) {
        if (top) {
            const int maxT = std::max(bounds.y(), b - minH);
            t = std::clamp(t + totalDelta.y(), bounds.y(), maxT);
        } else {
            const int maxB = bounds.y() + bounds.height();
            const int minB = std::min(maxB, t + minH);
            b = std::clamp(b + totalDelta.y(), minB, maxB);
        }
    }
    return QRect(l, t, std::max(1, r - l), std::max(1, b - t));
}

} // namespace

std::optional<PhosphorEngine::ResizeSessionHandle>
AutotileEngine::beginInteractiveResize(const QString& rawWindowId, PhosphorEngine::ResizeEdges edges,
                                       const QString& screenId)
{
    using ResizeEdge = PhosphorEngine::ResizeEdge;
    using TreeEdge = PhosphorTiles::SplitTree::Edge;

    if (rawWindowId.isEmpty() || edges == ResizeEdge::None) {
        return std::nullopt;
    }

    const bool wantLeft = edges.testFlag(ResizeEdge::Left);
    const bool wantRight = edges.testFlag(ResizeEdge::Right);
    const bool wantTop = edges.testFlag(ResizeEdge::Top);
    const bool wantBottom = edges.testFlag(ResizeEdge::Bottom);
    const bool hasHoriz = (wantLeft != wantRight);
    const bool hasVert = (wantTop != wantBottom);
    if (!hasHoriz && !hasVert) {
        return std::nullopt;
    }

    const QString windowId = canonicalizeForLookup(rawWindowId);
    QString ownerScreen;
    PhosphorTiles::TilingState* state = stateForWindow(windowId, &ownerScreen);
    if (!state || ownerScreen.isEmpty()) {
        return std::nullopt;
    }
    if (!screenId.isEmpty() && ownerScreen != screenId) {
        return std::nullopt;
    }
    const QString resolvedScreen = ownerScreen;
    if (!isAutotileScreen(resolvedScreen) || state->isFloating(windowId)) {
        return std::nullopt;
    }

    PhosphorTiles::TilingAlgorithm* algo = effectiveAlgorithm(resolvedScreen);
    if (!algo) {
        return std::nullopt;
    }

    const int tiledCount = state->tiledWindowCount();
    const bool singleWindowHook =
        (tiledCount == 1 && algo->supportsSingleWindow() && algo->supportsResizeHook() && !algo->supportsMemory());
    if (tiledCount < 2 && !singleWindowHook) {
        return std::nullopt;
    }

    const QRect screen = screenGeometry(resolvedScreen);
    if (!screen.isValid()) {
        return std::nullopt;
    }

    const bool skipGaps = effectiveSmartGaps(resolvedScreen) && tiledCount == 1;
    const auto gaps = skipGaps ? PerScreenConfigResolver::EffectiveGaps{0, ::PhosphorLayout::EdgeGaps::uniform(0)}
                               : m_configResolver->effectiveGaps(resolvedScreen);
    const int innerGap = gaps.inner;
    const ::PhosphorLayout::EdgeGaps outerGaps = gaps.outer;
    QRect contentArea(screen.x() + outerGaps.left, screen.y() + outerGaps.top,
                      screen.width() - outerGaps.left - outerGaps.right,
                      screen.height() - outerGaps.top - outerGaps.bottom);
    if (!contentArea.isValid()) {
        contentArea = screen;
    }

    const QStringList tiled = state->tiledWindows();
    const QVector<QRect> zones = state->calculatedZones();
    const int winIdx = tiled.indexOf(windowId);
    if (winIdx < 0) {
        return std::nullopt;
    }

    TileInteractiveResizeTable::Slot slot;
    slot.windowId = windowId;
    slot.screenId = resolvedScreen;
    slot.stateKey = m_states.keyForWindow(windowId);
    slot.edges = edges;
    slot.screenRect = screen;
    slot.contentArea = contentArea;
    slot.innerGap = innerGap;
    slot.respectMinSizes = effectiveRespectMinimumSize(resolvedScreen);
    slot.supportsMinSizes = algo->supportsMinSizes();
    slot.producesOverlappingZones = algo->producesOverlappingZones();
    slot.supportsResizeHook = algo->supportsResizeHook();
    slot.tiledWindows = tiled;
    slot.initialZones = zones;
    slot.windowIndex = winIdx;

    if (algo->supportsMemory()) {
        PhosphorTiles::SplitTree* tree = state->splitTree();
        if (!tree || tree->leafCount() < 2 || !tree->leafForWindow(windowId)) {
            return std::nullopt;
        }
        slot.isTreeMode = true;
        slot.flatTree = PhosphorTiles::FlatSplitTree::fromTree(*tree);
        slot.savedRatios = slot.flatTree.snapshotRatios();

        // Build per-leaf zones and min sizes in flatTree.leafWindowIds order.
        QVector<QRect> leafZones;
        leafZones.reserve(slot.flatTree.leafCount());
        const bool zonesAligned = (!zones.isEmpty() && zones.size() == tiled.size());
        if (zonesAligned) {
            bool allFound = true;
            for (const QString& wid : std::as_const(slot.flatTree.leafWindowIds)) {
                const int idx = tiled.indexOf(wid);
                if (idx < 0 || idx >= zones.size()) {
                    allFound = false;
                    break;
                }
                leafZones.append(zones[idx]);
            }
            if (!allFound) {
                leafZones = PhosphorTiles::applyFlatGeometry(slot.flatTree, contentArea, innerGap);
            }
        } else {
            leafZones = PhosphorTiles::applyFlatGeometry(slot.flatTree, contentArea, innerGap);
        }

        const int leafIdx = slot.flatTree.leafWindowIds.indexOf(windowId);
        if (leafIdx < 0 || leafIdx >= leafZones.size() || !leafZones[leafIdx].isValid()) {
            return std::nullopt;
        }
        slot.initialWindowRect = leafZones[leafIdx];

        slot.leafMinSizes.reserve(slot.flatTree.leafCount());
        for (const QString& wid : std::as_const(slot.flatTree.leafWindowIds)) {
            slot.leafMinSizes.append(m_windowMinSizes.value(wid, QSize(0, 0)));
        }

        auto tryBindEdge = [&](TreeEdge edge) {
            const int32_t splitIdx = slot.flatTree.splitOwningEdge(windowId, edge);
            if (splitIdx < 0) {
                return; // edge lies on screen boundary
            }
            const QRect splitRect = slot.flatTree.subtreeBoundingRect(splitIdx, leafZones);
            if (!splitRect.isValid()) {
                return;
            }
            TileInteractiveResizeTable::EdgeBinding binding;
            binding.edge = edge;
            binding.splitNodeIndex = splitIdx;
            binding.splitRect = splitRect;
            binding.initialEdgePos = edgePositionOfRect(slot.initialWindowRect, edge);
            slot.edgeBindings.push_back(binding);
        };

        if (hasHoriz) {
            tryBindEdge(wantRight ? TreeEdge::Right : TreeEdge::Left);
        }
        if (hasVert) {
            tryBindEdge(wantBottom ? TreeEdge::Bottom : TreeEdge::Top);
        }
        if (slot.edgeBindings.isEmpty()) {
            return std::nullopt;
        }
    } else if (algo->supportsResizeHook()) {
        if (zones.isEmpty() || zones.size() > tiled.size() || winIdx >= zones.size() || !zones[winIdx].isValid()) {
            return std::nullopt;
        }
        const int activeCount = static_cast<int>(zones.size());
        slot.isTreeMode = false;
        slot.initialWindowRect = zones[winIdx];
        slot.algorithmId = effectiveAlgorithmId(resolvedScreen);
        slot.outerGaps = outerGaps;
        slot.savedSplitRatio = state->splitRatio();
        slot.savedMasterCount = state->masterCount();
        slot.screenPortrait = state->screenPortrait();
        slot.focusedWindow = state->focusedWindow();
        slot.savedScriptState = state->scriptState();
        slot.windowInfos = PhosphorTiles::buildWindowInfos(
            state, activeCount,
            [this](const QString& wid) {
                return currentAppIdFor(wid);
            },
            slot.focusedIndex);
        slot.screenInfo = buildTilingScreenInfo(resolvedScreen, m_screenManager);
        slot.customParams = resolveAlgorithmCustomParams(resolvedScreen, slot.algorithmId, algo, m_config.get(),
                                                         m_configResolver.get());

        // Check that at least one dragged edge is not pinned to the screen boundary
        // (unless this is a single-window layout that handles its own resize).
        if (!singleWindowHook) {
            constexpr int kBoundaryTolerancePx = 2;
            bool hasInteriorEdge = false;
            if (hasHoriz) {
                if (wantLeft && (slot.initialWindowRect.x() - contentArea.x()) > kBoundaryTolerancePx) {
                    hasInteriorEdge = true;
                }
                if (wantRight
                    && ((contentArea.x() + contentArea.width())
                        - (slot.initialWindowRect.x() + slot.initialWindowRect.width()))
                        > kBoundaryTolerancePx) {
                    hasInteriorEdge = true;
                }
            }
            if (hasVert) {
                if (wantTop && (slot.initialWindowRect.y() - contentArea.y()) > kBoundaryTolerancePx) {
                    hasInteriorEdge = true;
                }
                if (wantBottom
                    && ((contentArea.y() + contentArea.height())
                        - (slot.initialWindowRect.y() + slot.initialWindowRect.height()))
                        > kBoundaryTolerancePx) {
                    hasInteriorEdge = true;
                }
            }
            if (!hasInteriorEdge) {
                return std::nullopt;
            }
        }

        slot.leafMinSizes.reserve(activeCount);
        for (int i = 0; i < activeCount && i < tiled.size(); ++i) {
            slot.leafMinSizes.append(m_windowMinSizes.value(tiled[i], QSize(0, 0)));
        }
    } else {
        return std::nullopt;
    }

    if (!m_interactiveResizeSessions) {
        m_interactiveResizeSessions = std::make_unique<TileInteractiveResizeTable>();
    }
    return m_interactiveResizeSessions->allocate(std::move(slot));
}

PhosphorEngine::LayoutProposal AutotileEngine::updateInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                                                       const QPoint& totalDelta)
{
    if (!m_interactiveResizeSessions) {
        return {};
    }
    TileInteractiveResizeTable::Slot* slot = m_interactiveResizeSessions->resolve(handle);
    if (!slot) {
        return {};
    }

    PhosphorEngine::LayoutProposal proposal;

    if (slot->isTreeMode) {
        QVector<PhosphorTiles::SplitRatioOverride> overrides;
        overrides.reserve(slot->edgeBindings.size());
        const QVector<QSize> minSizesForClamp = slot->respectMinSizes ? slot->leafMinSizes : QVector<QSize>{};

        for (const TileInteractiveResizeTable::EdgeBinding& binding : slot->edgeBindings) {
            const bool alongY = (binding.edge == PhosphorTiles::SplitTree::Edge::Top
                                 || binding.edge == PhosphorTiles::SplitTree::Edge::Bottom);
            const int newPos = binding.initialEdgePos + (alongY ? totalDelta.y() : totalDelta.x());
            const std::optional<qreal> rawRatio = PhosphorTiles::computeSplitRatioForEdgePosition(
                binding.splitRect, slot->innerGap, binding.edge, newPos);
            if (!rawRatio.has_value()) {
                continue;
            }
            const qreal clampedRatio = PhosphorTiles::clampSplitRatioToMinSizes(
                slot->flatTree, binding.splitNodeIndex, binding.splitRect, slot->innerGap, *rawRatio, minSizesForClamp);
            overrides.append(PhosphorTiles::SplitRatioOverride{binding.splitNodeIndex, clampedRatio});
        }

        QVector<QRect> zones =
            PhosphorTiles::applyFlatGeometry(slot->flatTree, slot->contentArea, slot->innerGap, overrides);
        if (zones.size() != slot->flatTree.leafCount()) {
            return {};
        }

        if (slot->respectMinSizes && slot->supportsMinSizes && !slot->producesOverlappingZones
            && slot->leafMinSizes.size() == zones.size()) {
            const int threshold = slot->innerGap + PhosphorTiles::AutotileDefaults::GapEdgeThresholdPx;
            PhosphorGeometry::enforceMinSizes(zones, slot->leafMinSizes, threshold, slot->innerGap);
        }

        proposal.frames.reserve(zones.size());
        for (int i = 0; i < zones.size(); ++i) {
            proposal.frames.append(PhosphorEngine::WindowFrameProposal{slot->flatTree.leafWindowIds[i], zones[i]});
        }
        proposal.valid = true;

        slot->hasUpdate = true;
        slot->lastDelta = totalDelta;
        slot->lastOverrides = std::move(overrides);
        return proposal;
    }

    // Tier B (non-tree algorithms with resize hook): evaluate onWindowResized and
    // calculateZones against a stack-local scratch TilingState so every neighbor
    // window reflows live in the same frame with zero mutation of live state.
    if (effectiveAlgorithmId(slot->screenId) != slot->algorithmId) {
        return {};
    }
    PhosphorTiles::TilingAlgorithm* algo = effectiveAlgorithm(slot->screenId);
    if (!algo || !algo->supportsResizeHook()) {
        return {};
    }

    const QSize minSize =
        (slot->respectMinSizes && slot->windowIndex >= 0 && slot->windowIndex < slot->leafMinSizes.size())
        ? slot->leafMinSizes[slot->windowIndex]
        : QSize(1, 1);
    const QRect proposedRect =
        applyDeltaToEdges(slot->initialWindowRect, slot->edges, totalDelta, minSize, slot->contentArea);

    const int activeCount = static_cast<int>(std::min(slot->initialZones.size(), slot->tiledWindows.size()));
    PhosphorTiles::TilingState previewState(slot->screenId);
    previewState.setMasterCount(slot->savedMasterCount);
    previewState.setSplitRatio(slot->savedSplitRatio);
    previewState.setScreenPortrait(slot->screenPortrait);
    previewState.setScriptState(slot->savedScriptState);
    for (int i = 0; i < activeCount; ++i) {
        previewState.addWindow(slot->tiledWindows[i]);
    }
    previewState.clearSplitTree();
    if (!slot->focusedWindow.isEmpty()) {
        previewState.setFocusedWindow(slot->focusedWindow);
    }
    previewState.setCalculatedZones(slot->initialZones);

    PhosphorTiles::ResizeEvent ev;
    ev.index = slot->windowIndex;
    ev.oldRect = slot->initialWindowRect;
    ev.newRect = proposedRect;
    const bool wantLeft = slot->edges.testFlag(PhosphorEngine::ResizeEdge::Left);
    const bool wantRight = slot->edges.testFlag(PhosphorEngine::ResizeEdge::Right);
    const bool wantTop = slot->edges.testFlag(PhosphorEngine::ResizeEdge::Top);
    const bool wantBottom = slot->edges.testFlag(PhosphorEngine::ResizeEdge::Bottom);
    ev.left = wantLeft && !wantRight;
    ev.right = wantRight && !wantLeft;
    ev.top = wantTop && !wantBottom;
    ev.bottom = wantBottom && !wantTop;

    if (ev.left || ev.right || ev.top || ev.bottom) {
        algo->onWindowResized(&previewState, ev);
    }

    PhosphorTiles::TilingParams tilingParams;
    tilingParams.windowCount = activeCount;
    tilingParams.screenGeometry = slot->screenRect;
    tilingParams.state = &previewState;
    tilingParams.innerGap = slot->innerGap;
    tilingParams.outerGaps = slot->outerGaps;
    tilingParams.minSizes = slot->respectMinSizes ? slot->leafMinSizes : QVector<QSize>{};
    tilingParams.windowInfos = slot->windowInfos;
    tilingParams.focusedIndex = slot->focusedIndex;
    tilingParams.screenInfo = slot->screenInfo;
    tilingParams.customParams = slot->customParams;
    tilingParams.currentGeometries = slot->initialZones;

    QVector<QRect> zones = algo->calculateZones(tilingParams);
    if (zones.size() != activeCount) {
        return {};
    }

    if (slot->respectMinSizes && slot->supportsMinSizes && slot->leafMinSizes.size() == zones.size()) {
        if (!slot->producesOverlappingZones) {
            const int threshold = slot->innerGap + PhosphorTiles::AutotileDefaults::GapEdgeThresholdPx;
            PhosphorGeometry::enforceMinSizes(zones, slot->leafMinSizes, threshold, slot->innerGap);
        } else {
            for (int i = 0; i < zones.size(); ++i) {
                if (slot->leafMinSizes[i].width() > zones[i].width()) {
                    zones[i].setWidth(slot->leafMinSizes[i].width());
                }
                if (slot->leafMinSizes[i].height() > zones[i].height()) {
                    zones[i].setHeight(slot->leafMinSizes[i].height());
                }
            }
        }
    }

    if (slot->leafMinSizes.size() == zones.size()) {
        PhosphorGeometry::clampZonesToScreen(zones, slot->leafMinSizes, slot->screenRect);
    }
    for (QRect& zone : zones) {
        if (zone.width() < 1) {
            zone.setWidth(1);
        }
        if (zone.height() < 1) {
            zone.setHeight(1);
        }
    }

    proposal.frames.reserve(zones.size());
    for (int i = 0; i < zones.size() && i < slot->tiledWindows.size(); ++i) {
        proposal.frames.append(PhosphorEngine::WindowFrameProposal{slot->tiledWindows[i], zones[i]});
    }
    proposal.valid = !proposal.frames.isEmpty();
    slot->hasUpdate = true;
    slot->lastDelta = totalDelta;
    slot->lastProposedRect = proposedRect;
    slot->lastProposedFrame =
        (slot->windowIndex >= 0 && slot->windowIndex < zones.size()) ? zones[slot->windowIndex] : QRect{};
    return proposal;
}

bool AutotileEngine::commitInteractiveResize(PhosphorEngine::ResizeSessionHandle handle,
                                             const QHash<QString, QRect>& finalFrames)
{
    if (!m_interactiveResizeSessions) {
        return false;
    }
    TileInteractiveResizeTable::Slot* slotPtr = m_interactiveResizeSessions->resolve(handle);
    if (!slotPtr) {
        return false;
    }

    // Move slot data out and release the handle immediately so stale handles
    // cannot be reused even if retile re-enters.
    const TileInteractiveResizeTable::Slot slot = std::move(*slotPtr);
    m_interactiveResizeSessions->release(handle);

    QString ownerScreen;
    PhosphorTiles::TilingState* state = stateForWindow(slot.windowId, &ownerScreen);
    if (!state || ownerScreen != slot.screenId || state->isFloating(slot.windowId)) {
        return false;
    }

    if (slot.isTreeMode) {
        PhosphorTiles::SplitTree* tree = state->splitTree();
        if (!tree || tree->leafCount() < 2) {
            return false;
        }

        QVector<PhosphorTiles::SplitRatioOverride> overrides;
        const auto finalIt = finalFrames.constFind(slot.windowId);
        if (finalIt != finalFrames.constEnd() && finalIt->isValid()) {
            const QVector<QSize> minSizesForClamp = slot.respectMinSizes ? slot.leafMinSizes : QVector<QSize>{};
            overrides.reserve(slot.edgeBindings.size());
            for (const TileInteractiveResizeTable::EdgeBinding& binding : slot.edgeBindings) {
                const int newPos = edgePositionOfRect(*finalIt, binding.edge);
                const std::optional<qreal> rawRatio = PhosphorTiles::computeSplitRatioForEdgePosition(
                    binding.splitRect, slot.innerGap, binding.edge, newPos);
                if (!rawRatio.has_value()) {
                    continue;
                }
                const qreal clampedRatio =
                    PhosphorTiles::clampSplitRatioToMinSizes(slot.flatTree, binding.splitNodeIndex, binding.splitRect,
                                                             slot.innerGap, *rawRatio, minSizesForClamp);
                overrides.append(PhosphorTiles::SplitRatioOverride{binding.splitNodeIndex, clampedRatio});
            }
        } else if (slot.hasUpdate) {
            overrides = slot.lastOverrides;
        } else {
            return true;
        }

        if (!overrides.isEmpty() && PhosphorTiles::applyFlatRatiosToTree(*tree, overrides)) {
            retileAfterOperation(slot.screenId, true);
        }
        return true;
    }

    // Tier B: run the algorithm's resize hook once at commit.
    if (effectiveAlgorithmId(slot.screenId) != slot.algorithmId) {
        return false;
    }
    PhosphorTiles::TilingAlgorithm* algo = effectiveAlgorithm(slot.screenId);
    if (!algo || !algo->supportsResizeHook()) {
        return false;
    }

    QRect finalRect;
    const auto finalIt = finalFrames.constFind(slot.windowId);
    if (finalIt != finalFrames.constEnd() && finalIt->isValid()) {
        if (slot.hasUpdate && *finalIt == slot.lastProposedFrame && slot.lastProposedRect.isValid()) {
            // Live preview already ran onWindowResized on lastProposedRect and
            // returned lastProposedFrame. Re-feed lastProposedRect so symmetric
            // algorithms (three-column, centered-master, zen) do not double-apply.
            finalRect = slot.lastProposedRect;
        } else {
            finalRect = *finalIt;
        }
    } else if (slot.hasUpdate) {
        if (slot.lastProposedRect.isValid()) {
            finalRect = slot.lastProposedRect;
        } else {
            const QSize minSize =
                (slot.respectMinSizes && slot.windowIndex >= 0 && slot.windowIndex < slot.leafMinSizes.size())
                ? slot.leafMinSizes[slot.windowIndex]
                : QSize(1, 1);
            finalRect =
                applyDeltaToEdges(slot.initialWindowRect, slot.edges, slot.lastDelta, minSize, slot.contentArea);
        }
    } else {
        return true;
    }

    PhosphorTiles::ResizeEvent ev;
    ev.index = state->tiledWindows().indexOf(slot.windowId);
    if (ev.index < 0) {
        return false;
    }
    ev.oldRect = slot.initialWindowRect;
    ev.newRect = finalRect;
    const bool wantLeft = slot.edges.testFlag(PhosphorEngine::ResizeEdge::Left);
    const bool wantRight = slot.edges.testFlag(PhosphorEngine::ResizeEdge::Right);
    const bool wantTop = slot.edges.testFlag(PhosphorEngine::ResizeEdge::Top);
    const bool wantBottom = slot.edges.testFlag(PhosphorEngine::ResizeEdge::Bottom);
    ev.left = wantLeft && !wantRight;
    ev.right = wantRight && !wantLeft;
    ev.top = wantTop && !wantBottom;
    ev.bottom = wantBottom && !wantTop;

    if (ev.left || ev.right || ev.top || ev.bottom) {
        const qreal ratioBefore = state->splitRatio();
        algo->onWindowResized(state, ev);
        if (!qFuzzyCompare(1.0 + state->splitRatio(), 1.0 + ratioBefore)) {
            noteSplitRatioUserTuned(slot.screenId);
        }
        retileAfterOperation(slot.screenId, true);
    }
    return true;
}

void AutotileEngine::cancelInteractiveResize(PhosphorEngine::ResizeSessionHandle handle)
{
    if (!m_interactiveResizeSessions) {
        return;
    }
    TileInteractiveResizeTable::Slot* slotPtr = m_interactiveResizeSessions->resolve(handle);
    if (!slotPtr) {
        return;
    }

    const TileInteractiveResizeTable::Slot slot = std::move(*slotPtr);
    m_interactiveResizeSessions->release(handle);

    QString ownerScreen;
    PhosphorTiles::TilingState* state = stateForWindow(slot.windowId, &ownerScreen);
    if (!state || ownerScreen != slot.screenId) {
        return;
    }

    if (slot.isTreeMode) {
        if (PhosphorTiles::SplitTree* tree = state->splitTree()) {
            PhosphorTiles::applyFlatRatiosToTree(*tree, slot.savedRatios);
        }
    } else if (effectiveAlgorithmId(slot.screenId) == slot.algorithmId) {
        state->setSplitRatio(slot.savedSplitRatio);
        state->setScriptState(slot.savedScriptState);
    }
}

void AutotileEngine::onScreenGeometryChanged(const QString& screenId)
{
    if (!isAutotileScreen(screenId) || !m_states.containsKey(currentKeyForScreen(screenId))) {
        return;
    }

    qCInfo(PhosphorTileEngine::lcTileEngine)
        << "onScreenGeometryChanged:" << screenId << "geometry=" << screenGeometry(screenId);

    // Min-sizes are NOT cleared here. Stored min-sizes represent the window's
    // actual compositor-declared minimum (from windowOpened or the effect's
    // reportMinSizeIfChanged), not stale zone widths. Clearing them
    // forces a retile with zero constraints, which produces zones that oversized
    // windows can't fill — the centering code then pushes them off-screen.
    // The old feedback loop (zone width → stored min → expanded zone) was
    // eliminated by removing the targetZone.width() fallback from the
    // centering pass's report (commit c1d0ea16). Without that feedback loop,
    // indiscriminate clearing does more harm than good.

    retileAfterOperation(screenId, true);
}

void AutotileEngine::onLayoutChanged(PhosphorZones::Layout* layout)
{
    Q_UNUSED(layout)
    // Autotile screens are managed by per-screen assignments, not the global
    // active layout. Retile is triggered by setAutotileScreens() and
    // onScreenGeometryChanged() instead.
}

// ═══════════════════════════════════════════════════════════════════════════════
// Internal implementation
// ═══════════════════════════════════════════════════════════════════════════════

} // namespace PhosphorTileEngine
