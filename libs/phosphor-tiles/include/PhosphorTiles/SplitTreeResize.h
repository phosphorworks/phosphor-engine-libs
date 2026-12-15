// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphortiles_export.h"

#include "AutotileConstants.h"
#include "SplitTree.h"

#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>
#include <memory_resource>
#include <optional>

namespace PhosphorTiles {

/// Contiguous, pointer-free representation of one node in a SplitTree.
/// Stored in pre-order inside FlatSplitTree::nodes so resize queries run over
/// a flat array without touching or mutating the live tree.
struct PHOSPHORTILES_EXPORT FlatSplitNode
{
    qreal splitRatio = AutotileDefaults::DefaultSplitRatio;
    int32_t firstChild = -1;
    int32_t secondChild = -1;
    int32_t parent = -1;
    int32_t leafIndex = -1;
    bool splitHorizontal = false;

    bool isLeaf() const noexcept
    {
        return firstChild < 0 && secondChild < 0;
    }
};

/// Temporary or committed ratio override for one internal node in a FlatSplitTree.
struct PHOSPHORTILES_EXPORT SplitRatioOverride
{
    int32_t nodeIndex = -1;
    qreal ratio = AutotileDefaults::DefaultSplitRatio;
};

/// Flat, immutable-during-drag snapshot of a SplitTree.
/// Built once at beginInteractiveResize() so per-frame updateInteractiveResize()
/// calls perform pure array math with zero tree mutations and zero pointer chasing.
struct PHOSPHORTILES_EXPORT FlatSplitTree
{
    QVector<FlatSplitNode> nodes;
    QStringList leafWindowIds;

    bool isEmpty() const noexcept
    {
        return nodes.isEmpty();
    }

    int leafCount() const noexcept
    {
        return static_cast<int>(leafWindowIds.size());
    }

    /// Flatten @p tree in deterministic pre-order.
    static FlatSplitTree fromTree(const SplitTree& tree);

    /// Index into @c nodes for @p windowId's leaf, or -1 if absent.
    int32_t leafNodeForWindow(const QString& windowId) const;

    /// Index into @c nodes for the ancestor split collinear with @p edge of
    /// @p windowId, or -1 if the edge lies on the screen boundary.
    int32_t splitOwningEdge(const QString& windowId, SplitTree::Edge edge) const;

    /// Union of @p leafZones for all leaves under @p nodeIndex.
    QRect subtreeBoundingRect(int32_t nodeIndex, const QVector<QRect>& leafZones) const;

    /// Snapshot every internal node's current split ratio for cancel/restore.
    QVector<SplitRatioOverride> snapshotRatios() const;
};

/// Pure edge-to-ratio math: given a split's rendered bounding box, inner gap,
/// which edge moved, and its new pixel position, return the clamped ratio in
/// [MinSplitRatio, MaxSplitRatio], or nullopt when the split has no content room.
PHOSPHORTILES_EXPORT std::optional<qreal> computeSplitRatioForEdgePosition(const QRect& splitRect, int innerGap,
                                                                           SplitTree::Edge edge, int newEdgePos);

/// Aggregate minimum (width, height) required by the subtree rooted at @p nodeIndex
/// given per-leaf minimum sizes (indexed by @c FlatSplitNode::leafIndex).
PHOSPHORTILES_EXPORT QSize subtreeMinSize(const FlatSplitTree& tree, int32_t nodeIndex, int innerGap,
                                          const QVector<QSize>& leafMinSizes);

/// Clamp @p desiredRatio for internal node @p nodeIndex inside @p splitRect to
/// both [MinSplitRatio, MaxSplitRatio] and the aggregate minimum sizes of both
/// child subtrees so neither side shrinks below its declared minimum size.
PHOSPHORTILES_EXPORT qreal clampSplitRatioToMinSizes(const FlatSplitTree& tree, int32_t nodeIndex,
                                                     const QRect& splitRect, int innerGap, qreal desiredRatio,
                                                     const QVector<QSize>& leafMinSizes);

/// Pure geometry evaluation of @p tree in @p area with @p innerGap and optional
/// temporary @p overrides. Matches SplitTree::applyGeometry() bit-for-bit when
/// @p overrides is empty and never mutates @p tree.
PHOSPHORTILES_EXPORT QVector<QRect> applyFlatGeometry(const FlatSplitTree& tree, const QRect& area, int innerGap,
                                                      const QVector<SplitRatioOverride>& overrides = {});

/// Zero-allocation overload writing evaluated zone rects into caller-owned @p out (cleared first).
PHOSPHORTILES_EXPORT void applyFlatGeometryInto(const FlatSplitTree& tree, const QRect& area, int innerGap,
                                                QVector<QRect>& out, const QVector<SplitRatioOverride>& overrides = {});

/// Zero-allocation PMR overload writing evaluated zone rects into @p out (cleared first).
PHOSPHORTILES_EXPORT void applyFlatGeometryInto(const FlatSplitTree& tree, const QRect& area, int innerGap,
                                                std::pmr::vector<QRect>& out,
                                                const QVector<SplitRatioOverride>& overrides = {});

/// Write pre-order @p overrides onto the live @p tree (clamped to
/// [MinSplitRatio, MaxSplitRatio]). Returns true if at least one internal node
/// was updated.
PHOSPHORTILES_EXPORT bool applyFlatRatiosToTree(SplitTree& tree, const QVector<SplitRatioOverride>& overrides);

} // namespace PhosphorTiles
