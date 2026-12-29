// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphortiles_export.h"

#include "AutotileConstants.h"

#include <QRect>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <memory_resource>
#include <span>
#include <vector>

namespace PhosphorTiles {

/**
 * @brief Generational handle referencing a node slot in a SplitTree.
 *
 * Combines a 32-bit slot index with a 32-bit generation counter. When a node is
 * freed, its slot generation increments so lookups with stale handles fail safely
 * without reading recycled or freed storage.
 */
struct PHOSPHORTILES_EXPORT SplitNodeHandle
{
    static constexpr uint32_t InvalidIndex = std::numeric_limits<uint32_t>::max();

    uint32_t index = InvalidIndex;
    uint32_t generation = 0;

    constexpr bool isValid() const noexcept
    {
        return index != InvalidIndex;
    }

    constexpr explicit operator bool() const noexcept
    {
        return isValid();
    }

    constexpr bool operator==(const SplitNodeHandle&) const noexcept = default;
};

/**
 * @brief Compatibility node view of a binary split tree node.
 *
 * Internal nodes have two children and define a split direction and ratio.
 * Leaf nodes represent individual windows and have no children.
 *
 * New code should prefer the generational handle API on @ref SplitTree, which
 * reads the contiguous Structure-of-Arrays tables directly without allocating
 * @c SplitNode objects.
 */
struct PHOSPHORTILES_EXPORT SplitNode
{
    qreal splitRatio = AutotileDefaults::DefaultSplitRatio; ///< How to divide this node's space (first child fraction)
    bool splitHorizontal = false; ///< true = top/bottom, false = left/right
    std::unique_ptr<SplitNode> first; ///< First child (left or top)
    std::unique_ptr<SplitNode> second; ///< Second child (right or bottom)
    SplitNode* parent = nullptr; ///< Non-owning back-pointer
    QString windowId; ///< Non-empty only for leaf nodes

    bool isLeaf() const
    {
        return !first && !second;
    }
};

/**
 * @brief Data-oriented binary split tree for interactive window tiling.
 *
 * SplitTree stores all nodes in contiguous Structure-of-Arrays (SoA) tables
 * indexed by generational @ref SplitNodeHandle values. Geometry evaluation,
 * edge resolution, and tree rebuilds iterate over flat arrays without
 * recursion or per-node heap allocations.
 *
 * Legacy pointer accessors (@ref root, @ref leafForWindow, @ref splitOwningEdge,
 * @ref resizeSplitNode) remain supported for backward compatibility and build
 * a cached @ref SplitNode mirror on demand only when called.
 *
 * This class is not a QObject. It is movable and non-copyable.
 *
 * @warning This class is not thread-safe. All access must be serialized by the caller.
 */
class PHOSPHORTILES_EXPORT SplitTree
{
public:
    /**
     * @brief A geometric edge of a window's rectangle.
     *
     * Used by @ref splitHandleOwningEdge and @ref splitOwningEdge to identify
     * which ancestor split owns the boundary line collinear with a leaf edge.
     */
    enum class Edge {
        Left,
        Right,
        Top,
        Bottom
    };

    /// Construct an empty tree (no root).
    SplitTree();

    /// Move constructor.
    SplitTree(SplitTree&& other) noexcept;

    /// Move assignment.
    SplitTree& operator=(SplitTree&& other) noexcept;

    ~SplitTree();

    // Non-copyable
    SplitTree(const SplitTree&) = delete;
    SplitTree& operator=(const SplitTree&) = delete;

    /// A tree with the same nodes, ratios and windows. A handle of this tree is valid in it too.
    SplitTree clone() const;

    // ═══════════════════════════════════════════════════════════════════════
    // Capacity
    // ═══════════════════════════════════════════════════════════════════════

    /**
     * @brief Pre-reserve node storage for up to @p expectedLeaves leaves.
     *
     * A binary tree with N leaves uses at most 2*N - 1 nodes. Calling this once
     * before steady-state mutations prevents container reallocations during
     * insert, remove, and rebuild cycles.
     */
    void reserveNodes(int expectedLeaves);

    // ═══════════════════════════════════════════════════════════════════════
    // Generational Handle Queries (Zero-Allocation Fast Path)
    // ═══════════════════════════════════════════════════════════════════════

    /// Return the handle of the root node, or an invalid handle if empty.
    SplitNodeHandle rootHandle() const noexcept;

    /// Return true if @p handle refers to a live node in this tree.
    bool isValidHandle(SplitNodeHandle handle) const noexcept;

    /// Return true if @p handle is live and has no children.
    bool isLeaf(SplitNodeHandle handle) const noexcept;

    /// Return the split ratio for @p handle, or DefaultSplitRatio if invalid.
    qreal splitRatio(SplitNodeHandle handle) const noexcept;

    /// Return true if @p handle is live and splits horizontally (top/bottom).
    bool splitHorizontal(SplitNodeHandle handle) const noexcept;

    /// Return the leaf window ID for @p handle, or an empty string if invalid or internal.
    QString windowId(SplitNodeHandle handle) const;

    /// Return the first child handle (left or top), or invalid if leaf or invalid.
    SplitNodeHandle firstChild(SplitNodeHandle handle) const noexcept;

    /// Return the second child handle (right or bottom), or invalid if leaf or invalid.
    SplitNodeHandle secondChild(SplitNodeHandle handle) const noexcept;

    /// Return the parent handle, or invalid if root or invalid.
    SplitNodeHandle parent(SplitNodeHandle handle) const noexcept;

    /// Find the live leaf handle for @p windowId, or invalid if absent.
    SplitNodeHandle leafHandleForWindow(const QString& windowId) const;

    /// Find the ancestor split handle collinear with @p edge of @p windowId, or invalid.
    SplitNodeHandle splitHandleOwningEdge(const QString& windowId, Edge edge) const;

    /// Set the clamped split ratio on an internal node handle. Returns true if updated.
    bool resizeSplitHandle(SplitNodeHandle handle, qreal newRatio);

    // ═══════════════════════════════════════════════════════════════════════
    // Legacy Pointer Queries (On-Demand Compatibility Bridge)
    // ═══════════════════════════════════════════════════════════════════════

    /**
     * @brief Get the root node of the tree.
     * @return Root node, or nullptr if tree is empty.
     *
     * Any structural mutation (insert, remove, or rebuild) invalidates all
     * previously returned SplitNode pointers. Direct mutation of child or
     * parent pointers on returned nodes is unsupported.
     */
    const SplitNode* root() const;
    SplitNode* root();

    /**
     * @brief Check if the tree has no nodes.
     */
    bool isEmpty() const noexcept;

    /**
     * @brief Count the number of leaf nodes (windows) in O(1).
     */
    int leafCount() const noexcept;

    /**
     * @brief Get the maximum height of the tree.
     * @return Height (0 for empty tree, 1 for single leaf).
     */
    int treeHeight() const noexcept;

    /**
     * @brief Find the leaf node for a given window ID.
     * @param windowId Window to search for.
     * @return Leaf node, or nullptr if not found.
     */
    const SplitNode* leafForWindow(const QString& windowId) const;
    SplitNode* leafForWindow(const QString& windowId);

    /**
     * @brief Get window IDs in depth-first left-to-right order.
     * @return Ordered list of window IDs from all leaf nodes.
     */
    QStringList leafOrder() const;

    /**
     * @brief Whether a split of the root leaf is top/bottom.
     *
     * Every other new split turns from its parent's direction, so this sets the
     * axis the whole tree alternates from. The owner sets it from the screen's
     * shape (TilingState::setScreenPortrait): top/bottom first on a portrait
     * screen, side by side otherwise. It only decides a new root split, so the
     * directions an existing tree already holds are kept.
     */
    bool rootSplitHorizontal() const noexcept;
    void setRootSplitHorizontal(bool horizontal) noexcept;

    // ═══════════════════════════════════════════════════════════════════════
    // Mutations
    // ═══════════════════════════════════════════════════════════════════════

    /**
     * @brief Insert a window by splitting the focused window's leaf.
     *
     * If the tree is empty, creates a root leaf. If the focused window
     * is not found, falls back to insertAtEnd.
     */
    void insertAtFocused(const QString& windowId, const QString& focusedWindowId, qreal initialRatio = 0.0);

    /**
     * @brief Insert a window by splitting the rightmost leaf.
     *
     * If the tree is empty, creates a root leaf.
     */
    void insertAtEnd(const QString& windowId, qreal initialRatio = 0.0);

    /**
     * @brief Insert a window at a given depth-first position by splitting the leaf there.
     *
     * Places the new window before the existing leaf at @p position so the tree's
     * leaf order matches the insertion index. If position < 0 or position >= leafCount,
     * falls back to insertAtEnd.
     */
    void insertAtPosition(const QString& windowId, int position, qreal initialRatio = 0.0);

    /**
     * @brief Insert a window by wrapping the subtree on the matching spine at @p targetDepth.
     *
     * When @p newFirst is true, walks up from @p position while each node is a first child
     * deeper than @p targetDepth. When @p newFirst is false, walks up from @p position - 1
     * while each node is a second child deeper than @p targetDepth. Wraps that subtree in a
     * new split with @p windowId on the requested side and keeps leaf order at @p position.
     * Alternates split axes below the new split. Falls back to insertAtEnd when out of range.
     */
    void insertAtPositionAndDepth(const QString& windowId, int position, int targetDepth, qreal initialRatio = 0.0,
                                  bool newFirst = true);

    /**
     * @brief Remove a window, collapsing its parent and promoting its sibling.
     */
    void remove(const QString& windowId);

    /**
     * @brief Swap two windows' positions in the tree.
     *
     * Only swaps the windowId strings on the leaf nodes; tree structure
     * remains unchanged.
     */
    void swap(const QString& windowId1, const QString& windowId2);

    /**
     * @brief Swap the stored window IDs on two existing leaves.
     * @return true if both leaves exist and their IDs are swapped, or false otherwise.
     */
    bool swapLeaves(const QString& a, const QString& b);

    /**
     * @brief Adjust the split ratio of a window's parent node.
     */
    void resizeSplit(const QString& windowId, qreal newRatio);

    /**
     * @brief Set the split ratio on a specific internal node.
     */
    void resizeSplitNode(SplitNode* node, qreal newRatio);

    /**
     * @brief Find the ancestor split whose division line is collinear with a
     *        given edge of a leaf window.
     */
    const SplitNode* splitOwningEdge(const QString& windowId, Edge edge) const;
    SplitNode* splitOwningEdge(const QString& windowId, Edge edge);

    // ═══════════════════════════════════════════════════════════════════════
    // Geometry
    // ═══════════════════════════════════════════════════════════════════════

    /**
     * @brief Compute zone rectangles by iteratively splitting @p area.
     * @param area Available screen area.
     * @param innerGap Gap between adjacent zones in pixels.
     * @return Vector of zone geometries in depth-first left-to-right order.
     */
    QVector<QRect> applyGeometry(const QRect& area, int innerGap) const;

    /**
     * @brief Compute zone rectangles into caller-owned @p out buffer (cleared first).
     *
     * Reuses @p out's existing capacity to avoid per-layout heap allocations.
     */
    void applyGeometryInto(const QRect& area, int innerGap, QVector<QRect>& out) const;

    /**
     * @brief Compute zone rectangles into a PMR scratch vector (cleared first).
     */
    void applyGeometryInto(const QRect& area, int innerGap, std::pmr::vector<QRect>& out) const;

    /**
     * @brief Rebuild tree from a new window order, preserving leaf-pair split ratios.
     * @return true if all windows were preserved, false if truncated to MaxRuntimeTreeDepth.
     */
    bool rebuildFromOrder(const QStringList& tiledWindows,
                          qreal defaultSplitRatio = AutotileDefaults::DefaultSplitRatio);

    /**
     * @brief Zero-copy span variant of @ref rebuildFromOrder for internal callers.
     */
    bool rebuildFromOrderSpan(std::span<const QString* const> tiledWindows,
                              qreal defaultSplitRatio = AutotileDefaults::DefaultSplitRatio);

private:
    enum class InsertReady {
        Proceed,
        Done,
        Rejected
    };

    static constexpr int MaxRuntimeTreeDepth = AutotileDefaults::MaxRuntimeTreeDepth;
    static constexpr uint8_t FlagAlive = 1U << 0;
    static constexpr uint8_t FlagHorizontal = 1U << 1;

    // ── Hot SoA node columns (contiguous, indexed by slot) ──
    std::vector<qreal> m_splitRatios;
    std::vector<int32_t> m_firstChild;
    std::vector<int32_t> m_secondChild;
    std::vector<int32_t> m_parent;
    std::vector<uint8_t> m_flags;
    std::vector<uint32_t> m_generations;
    std::vector<int32_t> m_slotToLeafIdx;
    std::vector<uint32_t> m_freeSlots;

    // ── Dense leaf hash index (cold-skipping lookup) ──
    std::vector<uint32_t> m_leafSlots;
    std::vector<size_t> m_leafHashes;

    // ── Cold node column ──
    std::vector<QString> m_windowIds;

    int32_t m_rootSlot = -1;
    bool m_rootSplitHorizontal = false;

    // ── Lazy legacy SplitNode* mirror (allocated only on pointer-API calls) ──
    mutable std::unique_ptr<SplitNode> m_legacyRoot;
    mutable std::vector<SplitNode*> m_legacyNodes;
    mutable bool m_legacyDirty = false;

    // ── Slot-map internals ──
    bool isSlotAlive(int32_t slot) const noexcept;
    bool isSlotLeaf(int32_t slot) const noexcept;
    SplitNodeHandle handleForSlot(int32_t slot) const noexcept;
    int32_t resolveHandle(SplitNodeHandle handle) const noexcept;
    void ensureSlotCapacity(size_t extraSlots, size_t extraLeaves);
    int32_t allocateSlot(const QString& windowId, size_t idHash, int32_t parentSlot, bool registerAsLeaf) noexcept;
    void freeSlot(int32_t slot) noexcept;
    void clearSlotsKeepCapacity() noexcept;

    // ── Lookup & traversal helpers (iterative, no recursion) ──
    int32_t findLeafSlot(const QString& windowId) const noexcept;
    int32_t leafSlotAtIndex(int targetIndex) const noexcept;
    int32_t rightmostLeafSlot(int32_t startSlot) const noexcept;
    int countSubtreeLeaves(int32_t startSlot) const noexcept;
    int32_t splitSlotOwningEdge(const QString& windowId, Edge edge) const noexcept;
    void splitLeafSlot(int32_t leafSlot, const QString& newId, qreal ratio, bool newFirst = false);
    void wrapNodeSlot(int32_t targetSlot, const QString& newId, qreal ratio, bool newFirst = true);

    InsertReady prepareInsert(const QString& windowId);
    void insertAtEndImpl(const QString& windowId, qreal initialRatio);

    template<typename OutVec>
    void applyGeometryImpl(const QRect& area, int innerGap, OutVec& out) const;

    // ── Legacy compatibility bridge ──
    void invalidateLegacyView() noexcept;
    void ensureLegacyView() const;
    void syncFromLegacyIfDirty() const noexcept;
    const SplitNode* resolveLegacyNode(int32_t slot) const noexcept;
};

} // namespace PhosphorTiles
