// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/SplitTreeResize.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace PhosphorTiles {

namespace {

constexpr int kMaxDepth = AutotileDefaults::MaxRuntimeTreeDepth;
constexpr int kMaxDfsStack = kMaxDepth + 4;
constexpr int kMaxPostOrderStack = 2 * kMaxDepth + 4;
constexpr qreal kMinRatio = AutotileDefaults::MinSplitRatio;
constexpr qreal kMaxRatio = AutotileDefaults::MaxSplitRatio;

int countFlatLeavesIterative(const FlatSplitTree& tree, int32_t startIdx, int startDepth) noexcept
{
    const auto nodeCount = static_cast<int32_t>(tree.nodes.size());
    if (startIdx < 0 || startIdx >= nodeCount || startDepth > kMaxDepth) {
        return 0;
    }

    struct Frame
    {
        int32_t idx;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    int leaves = 0;
    stack[top++] = Frame{startIdx, startDepth};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (cur.idx < 0 || cur.idx >= nodeCount || cur.depth > kMaxDepth) {
            continue;
        }
        const FlatSplitNode& node = tree.nodes[cur.idx];
        if (node.isLeaf()) {
            ++leaves;
            continue;
        }
        if (top + 2 <= kMaxDfsStack) {
            stack[top++] = Frame{node.secondChild, cur.depth + 1};
            stack[top++] = Frame{node.firstChild, cur.depth + 1};
        }
    }
    return leaves;
}

qreal effectiveRatioForNode(const FlatSplitTree& tree, int32_t nodeIdx,
                            const QVector<SplitRatioOverride>& overrides) noexcept
{
    if (!overrides.isEmpty()) {
        for (const SplitRatioOverride& ov : overrides) {
            if (ov.nodeIndex == nodeIdx) {
                return std::clamp(ov.ratio, kMinRatio, kMaxRatio);
            }
        }
    }
    return std::clamp(tree.nodes[nodeIdx].splitRatio, kMinRatio, kMaxRatio);
}

template<typename OutVec>
void applyFlatGeometryImpl(const FlatSplitTree& tree, const QRect& area, int innerGap,
                           const QVector<SplitRatioOverride>& overrides, OutVec& out)
{
    out.clear();
    if (area.width() <= 0 || area.height() <= 0 || tree.isEmpty()) {
        return;
    }

    const int gap = std::max(0, innerGap);
    if constexpr (std::is_same_v<OutVec, QVector<QRect>>) {
        out.reserve(tree.leafCount());
    } else {
        out.reserve(static_cast<size_t>(tree.leafCount()));
    }

    const auto nodeCount = static_cast<int32_t>(tree.nodes.size());
    const FlatSplitNode* nodes = tree.nodes.constData();
    const qsizetype ovCount = overrides.size();
    const int32_t singleOvIdx = (ovCount == 1) ? overrides[0].nodeIndex : -1;
    const qreal singleOvRatio = (ovCount == 1) ? std::clamp(overrides[0].ratio, kMinRatio, kMaxRatio) : 0.0;

    struct WorkItem
    {
        int32_t nodeIdx;
        int x;
        int y;
        int w;
        int h;
        int gap;
        int depth;
    };

    std::array<WorkItem, kMaxDfsStack> stack;
    int top = 0;

    int32_t curIdx = 0;
    int curX = area.x();
    int curY = area.y();
    int curW = area.width();
    int curH = area.height();
    int curGap = gap;
    int curDepth = 0;

    for (;;) {
        if (curIdx < 0) {
            const QRect originRect(curX, curY, 1, 1);
            for (int i = 0; i < curGap; ++i) {
                out.push_back(originRect);
            }
        } else if (curIdx < nodeCount && curDepth <= kMaxDepth) {
            const FlatSplitNode& node = nodes[curIdx];
            if (node.isLeaf()) {
                out.push_back(QRect(curX, curY, curW, curH));
            } else if (node.firstChild >= 0 && node.secondChild >= 0) {
                qreal ratio = 0.0;
                if (ovCount == 0) {
                    ratio = std::clamp(node.splitRatio, kMinRatio, kMaxRatio);
                } else if (ovCount == 1) {
                    ratio = (curIdx == singleOvIdx) ? singleOvRatio : std::clamp(node.splitRatio, kMinRatio, kMaxRatio);
                } else {
                    ratio = effectiveRatioForNode(tree, curIdx, overrides);
                }

                const int totalSize = node.splitHorizontal ? curH : curW;
                const int contentSize = totalSize - curGap;

                if (contentSize <= 0) {
                    const int secondLeaves = countFlatLeavesIterative(tree, node.secondChild, curDepth + 1);
                    if (secondLeaves > 0 && top < kMaxDfsStack) {
                        stack[top++] = WorkItem{-1, curX, curY, 1, 1, secondLeaves, curDepth + 1};
                    }
                    curIdx = node.firstChild;
                    curGap = 0;
                    ++curDepth;
                    continue;
                }

                const int firstSize = std::max(1, static_cast<int>(contentSize * ratio));
                const int secondSize = std::max(1, contentSize - firstSize);

                if (node.splitHorizontal) {
                    const int secondY = std::min(curY + firstSize + curGap, curY + curH - 1);
                    const int clampedH = std::max(1, std::min(secondSize, curY + curH - secondY));
                    if (top < kMaxDfsStack) {
                        stack[top++] = WorkItem{node.secondChild, curX, secondY, curW, clampedH, curGap, curDepth + 1};
                    }
                    curIdx = node.firstChild;
                    curH = firstSize;
                    ++curDepth;
                    continue;
                }
                const int secondX = std::min(curX + firstSize + curGap, curX + curW - 1);
                const int clampedW = std::max(1, std::min(secondSize, curX + curW - secondX));
                if (top < kMaxDfsStack) {
                    stack[top++] = WorkItem{node.secondChild, secondX, curY, clampedW, curH, curGap, curDepth + 1};
                }
                curIdx = node.firstChild;
                curW = firstSize;
                ++curDepth;
                continue;
            }
        }

        if (top == 0) {
            break;
        }
        const WorkItem& next = stack[--top];
        curIdx = next.nodeIdx;
        curX = next.x;
        curY = next.y;
        curW = next.w;
        curH = next.h;
        curGap = next.gap;
        curDepth = next.depth;
    }
}

} // namespace

FlatSplitTree FlatSplitTree::fromTree(const SplitTree& tree)
{
    FlatSplitTree out;
    const SplitNodeHandle root = tree.rootHandle();
    if (!root) {
        return out;
    }

    const int expectedLeaves = tree.leafCount();
    if (expectedLeaves > 0) {
        out.leafWindowIds.reserve(expectedLeaves);
        out.nodes.reserve(2 * expectedLeaves - 1);
    }

    struct Frame
    {
        SplitNodeHandle handle;
        int32_t parentFlatIdx;
        bool isFirstChild;
        int depth;
    };

    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    stack[top++] = Frame{root, -1, false, 0};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (!cur.handle || cur.depth > kMaxDepth) {
            continue;
        }

        const auto myIdx = static_cast<int32_t>(out.nodes.size());
        if (cur.parentFlatIdx >= 0) {
            if (cur.isFirstChild) {
                out.nodes[cur.parentFlatIdx].firstChild = myIdx;
            } else {
                out.nodes[cur.parentFlatIdx].secondChild = myIdx;
            }
        }

        FlatSplitNode flat;
        flat.splitRatio = tree.splitRatio(cur.handle);
        flat.parent = cur.parentFlatIdx;
        flat.splitHorizontal = tree.splitHorizontal(cur.handle);

        if (tree.isLeaf(cur.handle)) {
            flat.leafIndex = static_cast<int32_t>(out.leafWindowIds.size());
            out.leafWindowIds.append(tree.windowId(cur.handle));
            out.nodes.append(flat);
            continue;
        }

        out.nodes.append(flat);
        const SplitNodeHandle first = tree.firstChild(cur.handle);
        const SplitNodeHandle second = tree.secondChild(cur.handle);
        if (top + 2 <= kMaxDfsStack) {
            if (second) {
                stack[top++] = Frame{second, myIdx, false, cur.depth + 1};
            }
            if (first) {
                stack[top++] = Frame{first, myIdx, true, cur.depth + 1};
            }
        }
    }

    return out;
}

int32_t FlatSplitTree::leafNodeForWindow(const QString& windowId) const
{
    const int leafIdx = leafWindowIds.indexOf(windowId);
    if (leafIdx < 0) {
        return -1;
    }
    const auto nodeCount = static_cast<int32_t>(nodes.size());
    for (int32_t i = 0; i < nodeCount; ++i) {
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
    const auto nodeCount = static_cast<int32_t>(nodes.size());
    while (parent >= 0 && parent < nodeCount && depth <= kMaxDepth) {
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
    const auto nodeCount = static_cast<int32_t>(nodes.size());
    if (nodeIndex < 0 || nodeIndex >= nodeCount) {
        return {};
    }

    const FlatSplitNode* nodeData = nodes.constData();
    const QRect* zoneData = leafZones.constData();
    const auto zoneCount = static_cast<int32_t>(leafZones.size());

    struct Frame
    {
        int32_t idx;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;

    int minX = 0;
    int minY = 0;
    int maxX = -1;
    int maxY = -1;
    bool hasRect = false;

    int32_t curIdx = nodeIndex;
    int curDepth = 0;
    for (;;) {
        if (curIdx >= 0 && curIdx < nodeCount && curDepth <= kMaxDepth) {
            const FlatSplitNode& node = nodeData[curIdx];
            if (node.isLeaf()) {
                if (node.leafIndex >= 0 && node.leafIndex < zoneCount) {
                    const QRect& r = zoneData[node.leafIndex];
                    if (r.isValid()) {
                        if (!hasRect) {
                            minX = r.left();
                            minY = r.top();
                            maxX = r.right();
                            maxY = r.bottom();
                            hasRect = true;
                        } else {
                            minX = std::min(minX, r.left());
                            minY = std::min(minY, r.top());
                            maxX = std::max(maxX, r.right());
                            maxY = std::max(maxY, r.bottom());
                        }
                    }
                }
            } else {
                if (top < kMaxDfsStack) {
                    stack[top++] = Frame{node.secondChild, curDepth + 1};
                }
                curIdx = node.firstChild;
                ++curDepth;
                continue;
            }
        }
        if (top == 0) {
            break;
        }
        const Frame& next = stack[--top];
        curIdx = next.idx;
        curDepth = next.depth;
    }
    return hasRect ? QRect(QPoint(minX, minY), QPoint(maxX, maxY)) : QRect{};
}

QVector<SplitRatioOverride> FlatSplitTree::snapshotRatios() const
{
    QVector<SplitRatioOverride> ratios;
    ratios.reserve(nodes.size());
    const auto nodeCount = static_cast<int32_t>(nodes.size());
    for (int32_t i = 0; i < nodeCount; ++i) {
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
    const int gap = std::max(0, innerGap);
    const auto nodeCount = static_cast<int32_t>(tree.nodes.size());
    if (nodeIndex < 0 || nodeIndex >= nodeCount) {
        return {1, 1};
    }

    struct Frame
    {
        int32_t idx;
        int depth;
        bool expanded;
    };
    struct SizePair
    {
        int w;
        int h;
    };
    const FlatSplitNode* nodeData = tree.nodes.constData();
    const QSize* minData = leafMinSizes.constData();
    const auto minCount = static_cast<int32_t>(leafMinSizes.size());

    std::array<Frame, kMaxPostOrderStack> stack;
    std::array<SizePair, kMaxDfsStack> values;
    int top = 0;
    int valTop = 0;
    stack[top++] = Frame{nodeIndex, 0, false};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (cur.idx < 0 || cur.idx >= nodeCount || cur.depth > kMaxDepth) {
            if (valTop < kMaxDfsStack) {
                values[valTop++] = SizePair{1, 1};
            }
            continue;
        }
        const FlatSplitNode& node = nodeData[cur.idx];
        if (node.isLeaf()) {
            SizePair leafMin{1, 1};
            if (node.leafIndex >= 0 && node.leafIndex < minCount) {
                const QSize& ms = minData[node.leafIndex];
                leafMin = SizePair{std::max(1, ms.width()), std::max(1, ms.height())};
            }
            if (valTop < kMaxDfsStack) {
                values[valTop++] = leafMin;
            }
            continue;
        }
        if (!cur.expanded) {
            if (top + 3 <= kMaxPostOrderStack) {
                stack[top++] = Frame{cur.idx, cur.depth, true};
                stack[top++] = Frame{node.secondChild, cur.depth + 1, false};
                stack[top++] = Frame{node.firstChild, cur.depth + 1, false};
            } else if (valTop < kMaxDfsStack) {
                values[valTop++] = SizePair{1, 1};
            }
            continue;
        }
        if (valTop >= 2) {
            const SizePair secondMin = values[--valTop];
            const SizePair firstMin = values[--valTop];
            if (node.splitHorizontal) {
                values[valTop++] = SizePair{std::max(firstMin.w, secondMin.w), firstMin.h + gap + secondMin.h};
            } else {
                values[valTop++] = SizePair{firstMin.w + gap + secondMin.w, std::max(firstMin.h, secondMin.h)};
            }
        }
    }

    return (valTop > 0) ? QSize{values[valTop - 1].w, values[valTop - 1].h} : QSize{1, 1};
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
        return std::clamp(node.splitRatio, kMinRatio, kMaxRatio);
    }

    const int desiredPx = static_cast<int>(std::lround(content * clampedBase));
    const int clampedPx = std::clamp(desiredPx, loPx, hiPx);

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
    applyFlatGeometryImpl(tree, area, innerGap, overrides, zones);
    return zones;
}

void applyFlatGeometryInto(const FlatSplitTree& tree, const QRect& area, int innerGap, QVector<QRect>& out,
                           const QVector<SplitRatioOverride>& overrides)
{
    applyFlatGeometryImpl(tree, area, innerGap, overrides, out);
}

void applyFlatGeometryInto(const FlatSplitTree& tree, const QRect& area, int innerGap, std::pmr::vector<QRect>& out,
                           const QVector<SplitRatioOverride>& overrides)
{
    applyFlatGeometryImpl(tree, area, innerGap, overrides, out);
}

bool applyFlatRatiosToTree(SplitTree& tree, const QVector<SplitRatioOverride>& overrides)
{
    const SplitNodeHandle root = tree.rootHandle();
    if (!root || overrides.isEmpty()) {
        return false;
    }

    struct Frame
    {
        SplitNodeHandle handle;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    stack[top++] = Frame{root, 0};

    int32_t cursor = 0;
    bool anyApplied = false;

    while (top > 0) {
        const Frame cur = stack[--top];
        if (!cur.handle || cur.depth > kMaxDepth) {
            continue;
        }

        const int32_t myIdx = cursor++;
        if (tree.isLeaf(cur.handle)) {
            continue;
        }

        for (const SplitRatioOverride& ov : overrides) {
            if (ov.nodeIndex == myIdx) {
                if (tree.resizeSplitHandle(cur.handle, ov.ratio)) {
                    anyApplied = true;
                }
                break;
            }
        }

        const SplitNodeHandle first = tree.firstChild(cur.handle);
        const SplitNodeHandle second = tree.secondChild(cur.handle);
        if (top + 2 <= kMaxDfsStack) {
            if (second) {
                stack[top++] = Frame{second, cur.depth + 1};
            }
            if (first) {
                stack[top++] = Frame{first, cur.depth + 1};
            }
        }
    }

    return anyApplied;
}

} // namespace PhosphorTiles
