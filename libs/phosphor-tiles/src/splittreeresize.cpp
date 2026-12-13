// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/SplitTreeResize.h>

#include <algorithm>
#include <cmath>

namespace PhosphorTiles {

namespace {

constexpr int kMaxDepth = AutotileDefaults::MaxRuntimeTreeDepth;
constexpr qreal kMinRatio = AutotileDefaults::MinSplitRatio;
constexpr qreal kMaxRatio = AutotileDefaults::MaxSplitRatio;

int32_t flattenRecursive(const SplitNode* node, int32_t parentIdx, FlatSplitTree& out, int depth)
{
    if (!node || depth > kMaxDepth) {
        return -1;
    }

    const int32_t myIdx = static_cast<int32_t>(out.nodes.size());
    FlatSplitNode flat;
    flat.splitRatio = node->splitRatio;
    flat.parent = parentIdx;
    flat.splitHorizontal = node->splitHorizontal;

    if (node->isLeaf()) {
        flat.leafIndex = static_cast<int32_t>(out.leafWindowIds.size());
        out.leafWindowIds.append(node->windowId);
        out.nodes.append(flat);
        return myIdx;
    }

    out.nodes.append(flat);
    const int32_t firstIdx = flattenRecursive(node->first.get(), myIdx, out, depth + 1);
    const int32_t secondIdx = flattenRecursive(node->second.get(), myIdx, out, depth + 1);
    out.nodes[myIdx].firstChild = firstIdx;
    out.nodes[myIdx].secondChild = secondIdx;
    return myIdx;
}

int countFlatLeaves(const FlatSplitTree& tree, int32_t nodeIdx, int depth)
{
    if (nodeIdx < 0 || nodeIdx >= tree.nodes.size() || depth > kMaxDepth) {
        return 0;
    }
    const FlatSplitNode& node = tree.nodes[nodeIdx];
    if (node.isLeaf()) {
        return 1;
    }
    return countFlatLeaves(tree, node.firstChild, depth + 1) + countFlatLeaves(tree, node.secondChild, depth + 1);
}

void unionFlatSubtree(const FlatSplitTree& tree, int32_t nodeIdx, const QVector<QRect>& leafZones, QRect& bbox,
                      int depth)
{
    if (nodeIdx < 0 || nodeIdx >= tree.nodes.size() || depth > kMaxDepth) {
        return;
    }
    const FlatSplitNode& node = tree.nodes[nodeIdx];
    if (node.isLeaf()) {
        if (node.leafIndex >= 0 && node.leafIndex < leafZones.size()) {
            bbox = bbox.united(leafZones[node.leafIndex]);
        }
        return;
    }
    unionFlatSubtree(tree, node.firstChild, leafZones, bbox, depth + 1);
    unionFlatSubtree(tree, node.secondChild, leafZones, bbox, depth + 1);
}

QSize subtreeMinSizeRecursive(const FlatSplitTree& tree, int32_t nodeIdx, int innerGap,
                              const QVector<QSize>& leafMinSizes, int depth)
{
    if (nodeIdx < 0 || nodeIdx >= tree.nodes.size() || depth > kMaxDepth) {
        return {1, 1};
    }
    const FlatSplitNode& node = tree.nodes[nodeIdx];
    if (node.isLeaf()) {
        if (node.leafIndex >= 0 && node.leafIndex < leafMinSizes.size()) {
            const QSize ms = leafMinSizes[node.leafIndex];
            return {std::max(1, ms.width()), std::max(1, ms.height())};
        }
        return {1, 1};
    }
    const QSize firstMin = subtreeMinSizeRecursive(tree, node.firstChild, innerGap, leafMinSizes, depth + 1);
    const QSize secondMin = subtreeMinSizeRecursive(tree, node.secondChild, innerGap, leafMinSizes, depth + 1);
    if (node.splitHorizontal) {
        return {std::max(firstMin.width(), secondMin.width()), firstMin.height() + innerGap + secondMin.height()};
    }
    return {firstMin.width() + innerGap + secondMin.width(), std::max(firstMin.height(), secondMin.height())};
}

qreal effectiveRatioForNode(const FlatSplitTree& tree, int32_t nodeIdx, const QVector<SplitRatioOverride>& overrides)
{
    for (const SplitRatioOverride& ov : overrides) {
        if (ov.nodeIndex == nodeIdx) {
            return std::clamp(ov.ratio, kMinRatio, kMaxRatio);
        }
    }
    return std::clamp(tree.nodes[nodeIdx].splitRatio, kMinRatio, kMaxRatio);
}

void applyFlatGeometryRecursive(const FlatSplitTree& tree, int32_t nodeIdx, const QRect& rect, int innerGap,
                                const QVector<SplitRatioOverride>& overrides, QVector<QRect>& zones, int depth)
{
    if (nodeIdx < 0 || nodeIdx >= tree.nodes.size() || depth > kMaxDepth) {
        return;
    }

    const FlatSplitNode& node = tree.nodes[nodeIdx];
    if (node.isLeaf()) {
        zones.append(rect);
        return;
    }

    if (node.firstChild < 0 || node.secondChild < 0) {
        return;
    }

    const qreal ratio = effectiveRatioForNode(tree, nodeIdx, overrides);

    auto splitDimension = [&](int totalSize, auto makeFirstRect, auto makeSecondRect) {
        const int contentSize = totalSize - innerGap;
        if (contentSize <= 0) {
            applyFlatGeometryRecursive(tree, node.firstChild, rect, 0, overrides, zones, depth + 1);
            const QRect originRect(rect.x(), rect.y(), 1, 1);
            const int secondLeaves = countFlatLeaves(tree, node.secondChild, depth + 1);
            for (int i = 0; i < secondLeaves; ++i) {
                zones.append(originRect);
            }
            return;
        }

        const int firstSize = std::max(1, static_cast<int>(contentSize * ratio));
        const int secondSize = std::max(1, contentSize - firstSize);
        const QRect firstRect = makeFirstRect(firstSize);
        const QRect secondRect = makeSecondRect(firstSize, secondSize);

        if (!firstRect.isValid() || !secondRect.isValid()) {
            applyFlatGeometryRecursive(tree, node.firstChild, rect, 0, overrides, zones, depth + 1);
            applyFlatGeometryRecursive(tree, node.secondChild, rect, 0, overrides, zones, depth + 1);
            return;
        }

        applyFlatGeometryRecursive(tree, node.firstChild, firstRect, innerGap, overrides, zones, depth + 1);
        applyFlatGeometryRecursive(tree, node.secondChild, secondRect, innerGap, overrides, zones, depth + 1);
    };

    if (node.splitHorizontal) {
        splitDimension(
            rect.height(),
            [&](int firstH) {
                return QRect(rect.x(), rect.y(), rect.width(), firstH);
            },
            [&](int firstH, int secondH) {
                const int secondY = std::min(rect.y() + firstH + innerGap, rect.y() + rect.height() - 1);
                const int clampedH = std::max(1, std::min(secondH, rect.y() + rect.height() - secondY));
                return QRect(rect.x(), secondY, rect.width(), clampedH);
            });
    } else {
        splitDimension(
            rect.width(),
            [&](int firstW) {
                return QRect(rect.x(), rect.y(), firstW, rect.height());
            },
            [&](int firstW, int secondW) {
                const int secondX = std::min(rect.x() + firstW + innerGap, rect.x() + rect.width() - 1);
                const int clampedW = std::max(1, std::min(secondW, rect.x() + rect.width() - secondX));
                return QRect(secondX, rect.y(), clampedW, rect.height());
            });
    }
}

void applyRatiosPreOrder(SplitTree& tree, SplitNode* node, int32_t& cursor,
                         const QVector<SplitRatioOverride>& overrides, bool& anyApplied, int depth)
{
    if (!node || depth > kMaxDepth) {
        return;
    }

    const int32_t myIdx = cursor++;
    if (node->isLeaf()) {
        return;
    }

    for (const SplitRatioOverride& ov : overrides) {
        if (ov.nodeIndex == myIdx) {
            tree.resizeSplitNode(node, ov.ratio);
            anyApplied = true;
            break;
        }
    }

    applyRatiosPreOrder(tree, node->first.get(), cursor, overrides, anyApplied, depth + 1);
    applyRatiosPreOrder(tree, node->second.get(), cursor, overrides, anyApplied, depth + 1);
}

} // namespace

FlatSplitTree FlatSplitTree::fromTree(const SplitTree& tree)
{
    FlatSplitTree out;
    if (const SplitNode* root = tree.root()) {
        flattenRecursive(root, -1, out, 0);
    }
    return out;
}

int32_t FlatSplitTree::leafNodeForWindow(const QString& windowId) const
{
    const int leafIdx = leafWindowIds.indexOf(windowId);
    if (leafIdx < 0) {
        return -1;
    }
    for (int32_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i].leafIndex == leafIdx) {
            return i;
        }
    }
    return -1;
}

int32_t FlatSplitTree::splitOwningEdge(const QString& windowId, SplitTree::Edge edge) const
{
    int32_t child = leafNodeForWindow(windowId);
    if (child < 0) {
        return -1;
    }

    const bool wantHorizontal = (edge == SplitTree::Edge::Top || edge == SplitTree::Edge::Bottom);
    const bool wantFirst = (edge == SplitTree::Edge::Right || edge == SplitTree::Edge::Bottom);

    int32_t parent = nodes[child].parent;
    int depth = 0;
    while (parent >= 0 && parent < nodes.size() && depth <= kMaxDepth) {
        const FlatSplitNode& p = nodes[parent];
        if (p.splitHorizontal == wantHorizontal) {
            const bool childIsFirst = (p.firstChild == child);
            if (childIsFirst == wantFirst) {
                return parent;
            }
        }
        child = parent;
        parent = p.parent;
        ++depth;
    }
    return -1;
}

QRect FlatSplitTree::subtreeBoundingRect(int32_t nodeIndex, const QVector<QRect>& leafZones) const
{
    QRect bbox;
    unionFlatSubtree(*this, nodeIndex, leafZones, bbox, 0);
    return bbox;
}

QVector<SplitRatioOverride> FlatSplitTree::snapshotRatios() const
{
    QVector<SplitRatioOverride> ratios;
    ratios.reserve(nodes.size());
    for (int32_t i = 0; i < nodes.size(); ++i) {
        if (!nodes[i].isLeaf()) {
            ratios.append(SplitRatioOverride{i, nodes[i].splitRatio});
        }
    }
    return ratios;
}

std::optional<qreal> computeSplitRatioForEdgePosition(const QRect& splitRect, int innerGap, SplitTree::Edge edge,
                                                      int newEdgePos)
{
    if (!splitRect.isValid()) {
        return std::nullopt;
    }
    const int gap = std::max(0, innerGap);
    const bool alongY = (edge == SplitTree::Edge::Top || edge == SplitTree::Edge::Bottom);
    const int axisStart = alongY ? splitRect.y() : splitRect.x();
    const int content = (alongY ? splitRect.height() : splitRect.width()) - gap;
    if (content <= 0) {
        return std::nullopt;
    }

    const bool secondSide = (edge == SplitTree::Edge::Left || edge == SplitTree::Edge::Top);
    const int firstSize = secondSide ? (newEdgePos - axisStart - gap) : (newEdgePos - axisStart);
    const qreal ratio = static_cast<qreal>(firstSize) / static_cast<qreal>(content);
    return std::clamp(ratio, kMinRatio, kMaxRatio);
}

QSize subtreeMinSize(const FlatSplitTree& tree, int32_t nodeIndex, int innerGap, const QVector<QSize>& leafMinSizes)
{
    return subtreeMinSizeRecursive(tree, nodeIndex, std::max(0, innerGap), leafMinSizes, 0);
}

qreal clampSplitRatioToMinSizes(const FlatSplitTree& tree, int32_t nodeIndex, const QRect& splitRect, int innerGap,
                                qreal desiredRatio, const QVector<QSize>& leafMinSizes)
{
    const qreal clampedBase = std::clamp(desiredRatio, kMinRatio, kMaxRatio);
    if (nodeIndex < 0 || nodeIndex >= tree.nodes.size() || !splitRect.isValid()) {
        return clampedBase;
    }

    const FlatSplitNode& node = tree.nodes[nodeIndex];
    if (node.isLeaf() || leafMinSizes.isEmpty()) {
        return clampedBase;
    }

    const int gap = std::max(0, innerGap);
    const int content = (node.splitHorizontal ? splitRect.height() : splitRect.width()) - gap;
    if (content <= 0) {
        return clampedBase;
    }

    const QSize firstMin = subtreeMinSize(tree, node.firstChild, gap, leafMinSizes);
    const QSize secondMin = subtreeMinSize(tree, node.secondChild, gap, leafMinSizes);
    const int minFirst = node.splitHorizontal ? firstMin.height() : firstMin.width();
    const int minSecond = node.splitHorizontal ? secondMin.height() : secondMin.width();

    const int ratioMinPx = std::max(1, static_cast<int>(std::ceil(content * kMinRatio)));
    const int ratioMaxPx = std::min(content - 1, static_cast<int>(std::floor(content * kMaxRatio)));
    const int loPx = std::max(ratioMinPx, minFirst);
    const int hiPx = std::min(ratioMaxPx, content - minSecond);

    if (loPx > hiPx) {
        // Constraints exceed available content: keep baseline ratio rather than
        // allowing a drag to push an already-constrained subtree even smaller.
        return std::clamp(node.splitRatio, kMinRatio, kMaxRatio);
    }

    const int desiredPx = static_cast<int>(std::lround(content * clampedBase));
    const int clampedPx = std::clamp(desiredPx, loPx, hiPx);

    // Choose a ratio whose truncation static_cast<int>(content * ratio) equals
    // clampedPx so applyFlatGeometry() never undershoots minFirst or minSecond.
    qreal ratio = std::clamp((static_cast<qreal>(clampedPx) + 0.5) / static_cast<qreal>(content), kMinRatio, kMaxRatio);
    if (static_cast<int>(content * ratio) < loPx) {
        ratio = std::clamp(static_cast<qreal>(loPx) / static_cast<qreal>(content), kMinRatio, kMaxRatio);
        if (static_cast<int>(content * ratio) < loPx) {
            ratio = std::min(kMaxRatio, std::nextafter(ratio, kMaxRatio));
        }
    }
    if (content - static_cast<int>(content * ratio) < minSecond) {
        ratio = std::clamp(static_cast<qreal>(hiPx) / static_cast<qreal>(content), kMinRatio, kMaxRatio);
    }
    return ratio;
}

QVector<QRect> applyFlatGeometry(const FlatSplitTree& tree, const QRect& area, int innerGap,
                                 const QVector<SplitRatioOverride>& overrides)
{
    QVector<QRect> zones;
    if (area.width() <= 0 || area.height() <= 0 || tree.isEmpty()) {
        return zones;
    }
    zones.reserve(tree.leafCount());
    applyFlatGeometryRecursive(tree, 0, area, std::max(0, innerGap), overrides, zones, 0);
    return zones;
}

bool applyFlatRatiosToTree(SplitTree& tree, const QVector<SplitRatioOverride>& overrides)
{
    if (!tree.root() || overrides.isEmpty()) {
        return false;
    }
    int32_t cursor = 0;
    bool anyApplied = false;
    applyRatiosPreOrder(tree, tree.root(), cursor, overrides, anyApplied, 0);
    return anyApplied;
}

} // namespace PhosphorTiles
