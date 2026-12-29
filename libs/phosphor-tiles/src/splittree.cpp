// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/AutotileConstants.h>
#include "tileslogging.h"

#include <QHashFunctions>

#include <algorithm>
#include <array>
#include <type_traits>
#include <utility>

namespace PhosphorTiles {

using namespace AutotileDefaults;

namespace {

// Maximum stack frames needed for iterative DFS on a binary tree bounded by
// MaxRuntimeTreeDepth: root plus at most one sibling pushed at each level.
constexpr int kMaxDfsStack = MaxRuntimeTreeDepth + 4;

qreal normalizeInitialRatio(qreal ratio) noexcept
{
    return (ratio > 0.0) ? std::clamp(ratio, MinSplitRatio, MaxSplitRatio) : DefaultSplitRatio;
}

} // anonymous namespace

// =============================================================================
// Construction / Move
// =============================================================================

SplitTree::SplitTree() = default;

SplitTree::SplitTree(SplitTree&& other) noexcept
    : m_splitRatios(std::move(other.m_splitRatios))
    , m_firstChild(std::move(other.m_firstChild))
    , m_secondChild(std::move(other.m_secondChild))
    , m_parent(std::move(other.m_parent))
    , m_flags(std::move(other.m_flags))
    , m_generations(std::move(other.m_generations))
    , m_slotToLeafIdx(std::move(other.m_slotToLeafIdx))
    , m_freeSlots(std::move(other.m_freeSlots))
    , m_leafSlots(std::move(other.m_leafSlots))
    , m_leafHashes(std::move(other.m_leafHashes))
    , m_windowIds(std::move(other.m_windowIds))
    , m_rootSlot(std::exchange(other.m_rootSlot, -1))
    , m_rootSplitHorizontal(other.m_rootSplitHorizontal)
    , m_legacyRoot(std::move(other.m_legacyRoot))
    , m_legacyNodes(std::move(other.m_legacyNodes))
    , m_legacyDirty(std::exchange(other.m_legacyDirty, false))
{
}

SplitTree SplitTree::clone() const
{
    syncFromLegacyIfDirty();
    SplitTree copy;
    copy.m_splitRatios = m_splitRatios;
    copy.m_firstChild = m_firstChild;
    copy.m_secondChild = m_secondChild;
    copy.m_parent = m_parent;
    copy.m_flags = m_flags;
    copy.m_generations = m_generations;
    copy.m_slotToLeafIdx = m_slotToLeafIdx;
    copy.m_freeSlots = m_freeSlots;
    copy.m_leafSlots = m_leafSlots;
    copy.m_leafHashes = m_leafHashes;
    copy.m_windowIds = m_windowIds;
    copy.m_rootSlot = m_rootSlot;
    copy.m_rootSplitHorizontal = m_rootSplitHorizontal;
    // The pointer mirror is built when a caller asks for it.
    return copy;
}

SplitTree& SplitTree::operator=(SplitTree&& other) noexcept
{
    if (this != &other) {
        m_splitRatios = std::move(other.m_splitRatios);
        m_firstChild = std::move(other.m_firstChild);
        m_secondChild = std::move(other.m_secondChild);
        m_parent = std::move(other.m_parent);
        m_flags = std::move(other.m_flags);
        m_generations = std::move(other.m_generations);
        m_slotToLeafIdx = std::move(other.m_slotToLeafIdx);
        m_freeSlots = std::move(other.m_freeSlots);
        m_leafSlots = std::move(other.m_leafSlots);
        m_leafHashes = std::move(other.m_leafHashes);
        m_windowIds = std::move(other.m_windowIds);
        m_rootSlot = std::exchange(other.m_rootSlot, -1);
        m_rootSplitHorizontal = other.m_rootSplitHorizontal;
        m_legacyRoot = std::move(other.m_legacyRoot);
        m_legacyNodes = std::move(other.m_legacyNodes);
        m_legacyDirty = std::exchange(other.m_legacyDirty, false);
    }
    return *this;
}

SplitTree::~SplitTree() = default;

void SplitTree::reserveNodes(int expectedLeaves)
{
    if (expectedLeaves <= 0) {
        return;
    }
    const size_t leaves = static_cast<size_t>(expectedLeaves);
    const size_t nodes = 2 * leaves - 1;
    if (m_splitRatios.capacity() < nodes) {
        m_splitRatios.reserve(nodes);
    }
    if (m_firstChild.capacity() < nodes) {
        m_firstChild.reserve(nodes);
    }
    if (m_secondChild.capacity() < nodes) {
        m_secondChild.reserve(nodes);
    }
    if (m_parent.capacity() < nodes) {
        m_parent.reserve(nodes);
    }
    if (m_generations.capacity() < nodes) {
        m_generations.reserve(nodes);
    }
    if (m_slotToLeafIdx.capacity() < nodes) {
        m_slotToLeafIdx.reserve(nodes);
    }
    if (m_windowIds.capacity() < nodes) {
        m_windowIds.reserve(nodes);
    }
    if (m_freeSlots.capacity() < nodes) {
        m_freeSlots.reserve(nodes);
    }
    if (m_flags.capacity() < nodes) {
        m_flags.reserve(nodes);
    }
    if (m_leafSlots.capacity() < leaves) {
        m_leafSlots.reserve(leaves);
    }
    if (m_leafHashes.capacity() < leaves) {
        m_leafHashes.reserve(leaves);
    }
}

// =============================================================================
// Slot-map internals
// =============================================================================

bool SplitTree::isSlotAlive(int32_t slot) const noexcept
{
    if (slot < 0) {
        return false;
    }
    const auto idx = static_cast<size_t>(slot);
    return idx < m_flags.size() && ((m_flags[idx] & FlagAlive) != 0);
}

bool SplitTree::isSlotLeaf(int32_t slot) const noexcept
{
    if (!isSlotAlive(slot)) {
        return false;
    }
    const auto idx = static_cast<size_t>(slot);
    return m_firstChild[idx] < 0 && m_secondChild[idx] < 0;
}

SplitNodeHandle SplitTree::handleForSlot(int32_t slot) const noexcept
{
    if (!isSlotAlive(slot)) {
        return {};
    }
    const auto idx = static_cast<size_t>(slot);
    return SplitNodeHandle{static_cast<uint32_t>(slot), m_generations[idx]};
}

int32_t SplitTree::resolveHandle(SplitNodeHandle handle) const noexcept
{
    if (!handle.isValid()) {
        return -1;
    }
    const size_t idx = handle.index;
    if (idx >= m_flags.size()) {
        return -1;
    }
    if ((m_flags[idx] & FlagAlive) == 0 || m_generations[idx] != handle.generation) {
        return -1;
    }
    return static_cast<int32_t>(idx);
}

void SplitTree::ensureSlotCapacity(size_t extraSlots, size_t extraLeaves)
{
    const size_t freeAvail = m_freeSlots.size();
    const size_t growSlots = (extraSlots > freeAvail) ? (extraSlots - freeAvail) : 0;
    const size_t neededSlots = m_flags.size() + growSlots;
    const size_t targetSlots = (neededSlots > m_flags.capacity())
        ? std::max(neededSlots, std::max<size_t>(8, m_flags.capacity() * 2))
        : neededSlots;

    // Reserve each column against its own capacity so a partial allocation failure
    // on an earlier call cannot leave a later column under-reserved for noexcept allocateSlot().
    if (m_splitRatios.capacity() < targetSlots) {
        m_splitRatios.reserve(targetSlots);
    }
    if (m_firstChild.capacity() < targetSlots) {
        m_firstChild.reserve(targetSlots);
    }
    if (m_secondChild.capacity() < targetSlots) {
        m_secondChild.reserve(targetSlots);
    }
    if (m_parent.capacity() < targetSlots) {
        m_parent.reserve(targetSlots);
    }
    if (m_generations.capacity() < targetSlots) {
        m_generations.reserve(targetSlots);
    }
    if (m_slotToLeafIdx.capacity() < targetSlots) {
        m_slotToLeafIdx.reserve(targetSlots);
    }
    if (m_windowIds.capacity() < targetSlots) {
        m_windowIds.reserve(targetSlots);
    }
    // Keep m_freeSlots capacity >= total slot count so freeSlot() is strictly noexcept.
    if (m_freeSlots.capacity() < targetSlots) {
        m_freeSlots.reserve(targetSlots);
    }
    if (m_flags.capacity() < targetSlots) {
        m_flags.reserve(targetSlots);
    }

    const size_t neededLeaves = m_leafSlots.size() + extraLeaves;
    const size_t targetLeaves = (neededLeaves > m_leafSlots.capacity())
        ? std::max(neededLeaves, std::max<size_t>(4, m_leafSlots.capacity() * 2))
        : neededLeaves;
    if (m_leafSlots.capacity() < targetLeaves) {
        m_leafSlots.reserve(targetLeaves);
    }
    if (m_leafHashes.capacity() < targetLeaves) {
        m_leafHashes.reserve(targetLeaves);
    }
}

int32_t SplitTree::allocateSlot(const QString& windowId, size_t idHash, int32_t parentSlot,
                                bool registerAsLeaf) noexcept
{
    size_t idx = 0;
    if (!m_freeSlots.empty()) {
        idx = m_freeSlots.back();
        m_freeSlots.pop_back();
        m_splitRatios[idx] = DefaultSplitRatio;
        m_firstChild[idx] = -1;
        m_secondChild[idx] = -1;
        m_parent[idx] = parentSlot;
        m_flags[idx] = FlagAlive;
        m_slotToLeafIdx[idx] = -1;
        m_windowIds[idx] = windowId;
    } else {
        idx = m_flags.size();
        m_splitRatios.push_back(DefaultSplitRatio);
        m_firstChild.push_back(-1);
        m_secondChild.push_back(-1);
        m_parent.push_back(parentSlot);
        m_flags.push_back(FlagAlive);
        m_generations.push_back(1U);
        m_slotToLeafIdx.push_back(-1);
        m_windowIds.push_back(windowId);
    }

    if (registerAsLeaf) {
        const auto leafIdx = static_cast<int32_t>(m_leafSlots.size());
        m_leafSlots.push_back(static_cast<uint32_t>(idx));
        m_leafHashes.push_back(idHash);
        m_slotToLeafIdx[idx] = leafIdx;
    }
    return static_cast<int32_t>(idx);
}

void SplitTree::freeSlot(int32_t slot) noexcept
{
    if (!isSlotAlive(slot)) {
        return;
    }
    const auto idx = static_cast<size_t>(slot);
    const int32_t leafIdx = m_slotToLeafIdx[idx];
    if (leafIdx >= 0) {
        const auto uLeafIdx = static_cast<size_t>(leafIdx);
        const size_t lastIdx = m_leafSlots.size() - 1;
        if (uLeafIdx != lastIdx) {
            const uint32_t movedSlot = m_leafSlots[lastIdx];
            m_leafSlots[uLeafIdx] = movedSlot;
            m_leafHashes[uLeafIdx] = m_leafHashes[lastIdx];
            m_slotToLeafIdx[movedSlot] = leafIdx;
        }
        m_leafSlots.pop_back();
        m_leafHashes.pop_back();
        m_slotToLeafIdx[idx] = -1;
    }

    m_flags[idx] = 0;
    m_firstChild[idx] = -1;
    m_secondChild[idx] = -1;
    m_parent[idx] = -1;
    m_windowIds[idx].clear();
    uint32_t nextGen = m_generations[idx] + 1U;
    if (nextGen == 0U) {
        nextGen = 1U;
    }
    m_generations[idx] = nextGen;
    m_freeSlots.push_back(static_cast<uint32_t>(idx));
}

void SplitTree::clearSlotsKeepCapacity() noexcept
{
    m_freeSlots.clear();
    m_leafSlots.clear();
    m_leafHashes.clear();
    for (size_t i = 0; i < m_flags.size(); ++i) {
        if ((m_flags[i] & FlagAlive) != 0) {
            uint32_t nextGen = m_generations[i] + 1U;
            if (nextGen == 0U) {
                nextGen = 1U;
            }
            m_generations[i] = nextGen;
            m_flags[i] = 0;
            m_firstChild[i] = -1;
            m_secondChild[i] = -1;
            m_parent[i] = -1;
            m_slotToLeafIdx[i] = -1;
            m_windowIds[i].clear();
        }
        m_freeSlots.push_back(static_cast<uint32_t>(i));
    }
    m_rootSlot = -1;
}

// =============================================================================
// Legacy SplitNode* compatibility bridge
// =============================================================================

void SplitTree::invalidateLegacyView() noexcept
{
    m_legacyRoot.reset();
    m_legacyNodes.clear();
    m_legacyDirty = false;
}

void SplitTree::syncFromLegacyIfDirty() const noexcept
{
    if (!m_legacyDirty || !m_legacyRoot || m_rootSlot < 0) {
        return;
    }
    // m_legacyDirty is set ONLY by non-const SplitNode* accessors, which can
    // only be invoked on a non-const SplitTree object. Thus const_cast here is
    // strictly well-defined and never mutates a genuinely const SplitTree.
    // Walk the live legacy tree via unique_ptr edges rather than blindly
    // dereferencing m_legacyNodes so a replaced child never causes UAF.
    auto* self = const_cast<SplitTree*>(this);
    std::fill(self->m_legacyNodes.begin(), self->m_legacyNodes.end(), nullptr);

    struct PairFrame
    {
        int32_t slot;
        SplitNode* node;
        int depth;
    };
    std::array<PairFrame, kMaxDfsStack> stack;
    int top = 0;
    stack[top++] = PairFrame{m_rootSlot, self->m_legacyRoot.get(), 0};

    while (top > 0) {
        const PairFrame cur = stack[--top];
        if (!cur.node || !isSlotAlive(cur.slot) || cur.depth > MaxRuntimeTreeDepth) {
            continue;
        }
        const auto idx = static_cast<size_t>(cur.slot);
        if (idx < self->m_legacyNodes.size()) {
            self->m_legacyNodes[idx] = cur.node;
        }
        self->m_splitRatios[idx] = cur.node->splitRatio;
        if (cur.node->splitHorizontal) {
            self->m_flags[idx] |= FlagHorizontal;
        } else {
            self->m_flags[idx] &= static_cast<uint8_t>(~FlagHorizontal);
        }
        if (self->m_slotToLeafIdx[idx] >= 0 && cur.node->windowId.constData() != self->m_windowIds[idx].constData()
            && self->m_windowIds[idx] != cur.node->windowId) {
            self->m_windowIds[idx] = cur.node->windowId;
            self->m_leafHashes[static_cast<size_t>(self->m_slotToLeafIdx[idx])] = qHash(cur.node->windowId);
        }

        const int32_t firstSlot = self->m_firstChild[idx];
        const int32_t secondSlot = self->m_secondChild[idx];
        if (top + 2 <= kMaxDfsStack) {
            if (isSlotAlive(secondSlot) && cur.node->second) {
                stack[top++] = PairFrame{secondSlot, cur.node->second.get(), cur.depth + 1};
            }
            if (isSlotAlive(firstSlot) && cur.node->first) {
                stack[top++] = PairFrame{firstSlot, cur.node->first.get(), cur.depth + 1};
            }
        }
    }
}

const SplitNode* SplitTree::resolveLegacyNode(int32_t slot) const noexcept
{
    if (!m_legacyRoot || m_rootSlot < 0 || !isSlotAlive(slot)) {
        return nullptr;
    }
    if (slot == m_rootSlot) {
        return m_legacyRoot.get();
    }
    // Walk parent indices up to m_rootSlot, recording left/right steps, then
    // descend live unique_ptr edges from m_legacyRoot so replaced or reset
    // children never yield a dangling pointer.
    std::array<uint8_t, kMaxDfsStack> steps;
    int depth = 0;
    int32_t cur = slot;
    while (cur != m_rootSlot) {
        if (depth >= MaxRuntimeTreeDepth) {
            return nullptr;
        }
        const int32_t parentSlot = m_parent[static_cast<size_t>(cur)];
        if (!isSlotAlive(parentSlot)) {
            return nullptr;
        }
        const auto pIdx = static_cast<size_t>(parentSlot);
        if (m_firstChild[pIdx] == cur) {
            steps[static_cast<size_t>(depth++)] = 0;
        } else if (m_secondChild[pIdx] == cur) {
            steps[static_cast<size_t>(depth++)] = 1;
        } else {
            return nullptr;
        }
        cur = parentSlot;
    }

    const SplitNode* node = m_legacyRoot.get();
    for (int i = depth - 1; i >= 0 && node != nullptr; --i) {
        node = (steps[static_cast<size_t>(i)] == 0) ? node->first.get() : node->second.get();
    }
    return node;
}

void SplitTree::ensureLegacyView() const
{
    if (m_rootSlot < 0) {
        return;
    }
    if (m_legacyRoot) {
        syncFromLegacyIfDirty();
        return;
    }

    // Build into local storage and commit atomically once complete.
    std::vector<SplitNode*> legacyNodes(m_flags.size(), nullptr);
    auto makeNode = [this, &legacyNodes](int32_t slot, SplitNode* parentNode) -> std::unique_ptr<SplitNode> {
        auto n = std::make_unique<SplitNode>();
        const auto idx = static_cast<size_t>(slot);
        n->splitRatio = m_splitRatios[idx];
        n->splitHorizontal = (m_flags[idx] & FlagHorizontal) != 0;
        n->parent = parentNode;
        n->windowId = m_windowIds[idx];
        legacyNodes[idx] = n.get();
        return n;
    };

    std::unique_ptr<SplitNode> legacyRoot = makeNode(m_rootSlot, nullptr);

    struct Frame
    {
        int32_t slot;
        SplitNode* node;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    stack[top++] = Frame{m_rootSlot, legacyRoot.get(), 0};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (cur.depth >= MaxRuntimeTreeDepth) {
            continue;
        }
        const auto idx = static_cast<size_t>(cur.slot);
        const int32_t firstSlot = m_firstChild[idx];
        const int32_t secondSlot = m_secondChild[idx];
        if (isSlotAlive(firstSlot)) {
            cur.node->first = makeNode(firstSlot, cur.node);
            if (top < kMaxDfsStack) {
                stack[top++] = Frame{firstSlot, cur.node->first.get(), cur.depth + 1};
            }
        }
        if (isSlotAlive(secondSlot)) {
            cur.node->second = makeNode(secondSlot, cur.node);
            if (top < kMaxDfsStack) {
                stack[top++] = Frame{secondSlot, cur.node->second.get(), cur.depth + 1};
            }
        }
    }

    m_legacyNodes = std::move(legacyNodes);
    m_legacyRoot = std::move(legacyRoot);
}

// =============================================================================
// Generational Handle Queries
// =============================================================================

SplitNodeHandle SplitTree::rootHandle() const noexcept
{
    return handleForSlot(m_rootSlot);
}

bool SplitTree::isValidHandle(SplitNodeHandle handle) const noexcept
{
    return resolveHandle(handle) >= 0;
}

bool SplitTree::isLeaf(SplitNodeHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    return slot >= 0 && isSlotLeaf(slot);
}

qreal SplitTree::splitRatio(SplitNodeHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    if (slot < 0) {
        return DefaultSplitRatio;
    }
    if (m_legacyDirty && m_legacyRoot) {
        if (const SplitNode* legacy = resolveLegacyNode(slot)) {
            return legacy->splitRatio;
        }
    }
    return m_splitRatios[static_cast<size_t>(slot)];
}

bool SplitTree::splitHorizontal(SplitNodeHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    if (slot < 0) {
        return false;
    }
    if (m_legacyDirty && m_legacyRoot) {
        if (const SplitNode* legacy = resolveLegacyNode(slot)) {
            return legacy->splitHorizontal;
        }
    }
    return (m_flags[static_cast<size_t>(slot)] & FlagHorizontal) != 0;
}

QString SplitTree::windowId(SplitNodeHandle handle) const
{
    const int32_t slot = resolveHandle(handle);
    if (slot < 0) {
        return {};
    }
    if (m_legacyDirty && m_legacyRoot) {
        if (const SplitNode* legacy = resolveLegacyNode(slot)) {
            return legacy->windowId;
        }
    }
    return m_windowIds[static_cast<size_t>(slot)];
}

SplitNodeHandle SplitTree::firstChild(SplitNodeHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    return (slot >= 0) ? handleForSlot(m_firstChild[static_cast<size_t>(slot)]) : SplitNodeHandle{};
}

SplitNodeHandle SplitTree::secondChild(SplitNodeHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    return (slot >= 0) ? handleForSlot(m_secondChild[static_cast<size_t>(slot)]) : SplitNodeHandle{};
}

SplitNodeHandle SplitTree::parent(SplitNodeHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    return (slot >= 0) ? handleForSlot(m_parent[static_cast<size_t>(slot)]) : SplitNodeHandle{};
}

SplitNodeHandle SplitTree::leafHandleForWindow(const QString& windowId) const
{
    syncFromLegacyIfDirty();
    return handleForSlot(findLeafSlot(windowId));
}

SplitNodeHandle SplitTree::splitHandleOwningEdge(const QString& windowId, Edge edge) const
{
    syncFromLegacyIfDirty();
    return handleForSlot(splitSlotOwningEdge(windowId, edge));
}

bool SplitTree::resizeSplitHandle(SplitNodeHandle handle, qreal newRatio)
{
    syncFromLegacyIfDirty();
    const int32_t slot = resolveHandle(handle);
    if (slot < 0 || isSlotLeaf(slot)) {
        qCDebug(PhosphorTiles::lcTilesLib) << "resizeSplitHandle: invalid or leaf handle, ignoring";
        return false;
    }
    const qreal clamped = std::clamp(newRatio, MinSplitRatio, MaxSplitRatio);
    const auto idx = static_cast<size_t>(slot);
    m_splitRatios[idx] = clamped;
    if (m_legacyRoot && idx < m_legacyNodes.size() && m_legacyNodes[idx]) {
        m_legacyNodes[idx]->splitRatio = clamped;
    }
    return true;
}

// =============================================================================
// Legacy Pointer Queries & General Queries
// =============================================================================

bool SplitTree::rootSplitHorizontal() const noexcept
{
    return m_rootSplitHorizontal;
}

void SplitTree::setRootSplitHorizontal(bool horizontal) noexcept
{
    m_rootSplitHorizontal = horizontal;
}

const SplitNode* SplitTree::root() const
{
    if (m_rootSlot < 0) {
        return nullptr;
    }
    ensureLegacyView();
    return m_legacyRoot.get();
}

SplitNode* SplitTree::root()
{
    if (m_rootSlot < 0) {
        return nullptr;
    }
    ensureLegacyView();
    m_legacyDirty = true;
    return m_legacyRoot.get();
}

bool SplitTree::isEmpty() const noexcept
{
    return m_rootSlot < 0;
}

int SplitTree::leafCount() const noexcept
{
    return static_cast<int>(m_leafSlots.size());
}

int SplitTree::treeHeight() const noexcept
{
    if (m_rootSlot < 0) {
        return 0;
    }
    struct Frame
    {
        int32_t slot;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    int maxDepth = 0;
    stack[top++] = Frame{m_rootSlot, 1};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (cur.depth > maxDepth) {
            maxDepth = cur.depth;
        }
        if (cur.depth > MaxRuntimeTreeDepth) {
            continue;
        }
        const auto idx = static_cast<size_t>(cur.slot);
        const int32_t second = m_secondChild[idx];
        const int32_t first = m_firstChild[idx];
        if (isSlotAlive(second) && top < kMaxDfsStack) {
            stack[top++] = Frame{second, cur.depth + 1};
        }
        if (isSlotAlive(first) && top < kMaxDfsStack) {
            stack[top++] = Frame{first, cur.depth + 1};
        }
    }
    return maxDepth;
}

const SplitNode* SplitTree::leafForWindow(const QString& windowId) const
{
    syncFromLegacyIfDirty();
    const int32_t slot = findLeafSlot(windowId);
    if (slot < 0) {
        return nullptr;
    }
    if (!m_legacyRoot) {
        ensureLegacyView();
    }
    const auto idx = static_cast<size_t>(slot);
    return (idx < m_legacyNodes.size()) ? m_legacyNodes[idx] : nullptr;
}

SplitNode* SplitTree::leafForWindow(const QString& windowId)
{
    const SplitNode* node = std::as_const(*this).leafForWindow(windowId);
    if (node) {
        m_legacyDirty = true;
    }
    return const_cast<SplitNode*>(node);
}

QStringList SplitTree::leafOrder() const
{
    syncFromLegacyIfDirty();
    QStringList order;
    if (m_rootSlot < 0) {
        return order;
    }
    order.reserve(static_cast<qsizetype>(m_leafSlots.size()));

    struct Frame
    {
        int32_t slot;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    stack[top++] = Frame{m_rootSlot, 0};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (!isSlotAlive(cur.slot) || cur.depth > MaxRuntimeTreeDepth) {
            continue;
        }
        if (isSlotLeaf(cur.slot)) {
            const QString& id = m_windowIds[static_cast<size_t>(cur.slot)];
            if (!id.isEmpty()) {
                order.append(id);
            }
            continue;
        }
        const auto idx = static_cast<size_t>(cur.slot);
        const int32_t first = m_firstChild[idx];
        const int32_t second = m_secondChild[idx];
        if (!isSlotAlive(first) || !isSlotAlive(second)) {
            qCWarning(PhosphorTiles::lcTilesLib) << "Corrupt internal node: missing child";
            continue;
        }
        if (top + 2 <= kMaxDfsStack) {
            stack[top++] = Frame{second, cur.depth + 1};
            stack[top++] = Frame{first, cur.depth + 1};
        }
    }
    return order;
}

// =============================================================================
// Lookup & traversal helpers (iterative)
// =============================================================================

int32_t SplitTree::findLeafSlot(const QString& windowId) const noexcept
{
    if (m_leafSlots.empty()) {
        return -1;
    }
    const size_t targetHash = qHash(windowId);
    const size_t count = m_leafSlots.size();
    const size_t* hashes = m_leafHashes.data();
    const uint32_t* slots = m_leafSlots.data();
    for (size_t i = 0; i < count; ++i) {
        if (hashes[i] == targetHash && m_windowIds[slots[i]] == windowId) {
            return static_cast<int32_t>(slots[i]);
        }
    }
    return -1;
}

int32_t SplitTree::leafSlotAtIndex(int targetIndex) const noexcept
{
    if (m_rootSlot < 0 || targetIndex < 0) {
        return -1;
    }
    struct Frame
    {
        int32_t slot;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    int currentIndex = 0;
    stack[top++] = Frame{m_rootSlot, 0};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (!isSlotAlive(cur.slot) || cur.depth > MaxRuntimeTreeDepth) {
            continue;
        }
        if (isSlotLeaf(cur.slot)) {
            if (currentIndex == targetIndex) {
                return cur.slot;
            }
            ++currentIndex;
            continue;
        }
        const auto idx = static_cast<size_t>(cur.slot);
        const int32_t first = m_firstChild[idx];
        const int32_t second = m_secondChild[idx];
        if (!isSlotAlive(first) || !isSlotAlive(second)) {
            qCWarning(PhosphorTiles::lcTilesLib) << "Corrupt internal node: missing child";
            continue;
        }
        if (top + 2 <= kMaxDfsStack) {
            stack[top++] = Frame{second, cur.depth + 1};
            stack[top++] = Frame{first, cur.depth + 1};
        }
    }
    return -1;
}

int32_t SplitTree::rightmostLeafSlot(int32_t startSlot) const noexcept
{
    if (!isSlotAlive(startSlot)) {
        return -1;
    }
    int32_t current = startSlot;
    int iterations = 0;
    while (!isSlotLeaf(current) && iterations <= MaxRuntimeTreeDepth) {
        const auto idx = static_cast<size_t>(current);
        const int32_t next = isSlotAlive(m_secondChild[idx]) ? m_secondChild[idx] : m_firstChild[idx];
        if (!isSlotAlive(next)) {
            break;
        }
        current = next;
        ++iterations;
    }
    return current;
}

int SplitTree::countSubtreeLeaves(int32_t startSlot) const noexcept
{
    if (!isSlotAlive(startSlot)) {
        return 0;
    }
    struct Frame
    {
        int32_t slot;
        int depth;
    };
    std::array<Frame, kMaxDfsStack> stack;
    int top = 0;
    int count = 0;
    stack[top++] = Frame{startSlot, 0};

    while (top > 0) {
        const Frame cur = stack[--top];
        if (!isSlotAlive(cur.slot) || cur.depth > MaxRuntimeTreeDepth) {
            continue;
        }
        if (isSlotLeaf(cur.slot)) {
            ++count;
            continue;
        }
        const auto idx = static_cast<size_t>(cur.slot);
        const int32_t first = m_firstChild[idx];
        const int32_t second = m_secondChild[idx];
        if (!isSlotAlive(first) || !isSlotAlive(second)) {
            continue;
        }
        if (top + 2 <= kMaxDfsStack) {
            stack[top++] = Frame{second, cur.depth + 1};
            stack[top++] = Frame{first, cur.depth + 1};
        }
    }
    return count;
}

int32_t SplitTree::splitSlotOwningEdge(const QString& windowId, Edge edge) const noexcept
{
    int32_t child = findLeafSlot(windowId);
    if (child < 0) {
        return -1;
    }

    const bool wantHorizontal = (edge == Edge::Top || edge == Edge::Bottom);
    const bool wantFirst = (edge == Edge::Right || edge == Edge::Bottom);

    int32_t parentSlot = m_parent[static_cast<size_t>(child)];
    int depth = 0;
    while (isSlotAlive(parentSlot)) {
        if (depth > MaxRuntimeTreeDepth) {
            qCWarning(PhosphorTiles::lcTilesLib)
                << "SplitTree::splitOwningEdge: parent chain exceeded" << MaxRuntimeTreeDepth << "- corrupt tree";
            return -1;
        }
        const auto pIdx = static_cast<size_t>(parentSlot);
        const bool parentHoriz = (m_flags[pIdx] & FlagHorizontal) != 0;
        if (parentHoriz == wantHorizontal) {
            const bool childIsFirst = (m_firstChild[pIdx] == child);
            if (childIsFirst == wantFirst) {
                return parentSlot;
            }
        }
        child = parentSlot;
        parentSlot = m_parent[pIdx];
        ++depth;
    }
    return -1;
}

// =============================================================================
// Mutations — Insert
// =============================================================================

void SplitTree::splitLeafSlot(int32_t leafSlot, const QString& newId, qreal ratio, bool newFirst)
{
    Q_ASSERT(isSlotAlive(leafSlot));
    if (!isSlotAlive(leafSlot)) {
        return;
    }

    const auto leafIdx = static_cast<size_t>(leafSlot);
    const int32_t existingLeafPos = m_slotToLeafIdx[leafIdx];
    ensureSlotCapacity(2, existingLeafPos >= 0 ? 1 : 2);

    bool horizontal = m_rootSplitHorizontal;
    const int32_t parentSlot = m_parent[leafIdx];
    if (isSlotAlive(parentSlot)) {
        horizontal = (m_flags[static_cast<size_t>(parentSlot)] & FlagHorizontal) == 0;
    }

    const QString existingId = m_windowIds[leafIdx];
    const size_t existingHash =
        (existingLeafPos >= 0) ? m_leafHashes[static_cast<size_t>(existingLeafPos)] : qHash(existingId);
    const size_t newHash = qHash(newId);

    // Allocate the existing-window child without appending to m_leafSlots and reuse leafSlot's entry in place.
    const int32_t existingChildSlot = allocateSlot(existingId, existingHash, leafSlot, false);
    const int32_t newChildSlot = allocateSlot(newId, newHash, leafSlot, true);

    if (existingLeafPos >= 0) {
        m_leafSlots[static_cast<size_t>(existingLeafPos)] = static_cast<uint32_t>(existingChildSlot);
        m_slotToLeafIdx[static_cast<size_t>(existingChildSlot)] = existingLeafPos;
        m_slotToLeafIdx[leafIdx] = -1;
    } else {
        const auto pos = static_cast<int32_t>(m_leafSlots.size());
        m_leafSlots.push_back(static_cast<uint32_t>(existingChildSlot));
        m_leafHashes.push_back(existingHash);
        m_slotToLeafIdx[static_cast<size_t>(existingChildSlot)] = pos;
    }

    m_windowIds[leafIdx].clear();
    m_flags[leafIdx] = FlagAlive | (horizontal ? FlagHorizontal : uint8_t{0});
    m_splitRatios[leafIdx] = normalizeInitialRatio(ratio);
    m_firstChild[leafIdx] = newFirst ? newChildSlot : existingChildSlot;
    m_secondChild[leafIdx] = newFirst ? existingChildSlot : newChildSlot;

    invalidateLegacyView();
}

void SplitTree::wrapNodeSlot(int32_t targetSlot, const QString& newId, qreal ratio, bool newFirst)
{
    Q_ASSERT(isSlotAlive(targetSlot));
    if (!isSlotAlive(targetSlot)) {
        return;
    }
    if (isSlotLeaf(targetSlot)) {
        splitLeafSlot(targetSlot, newId, ratio, newFirst);
        return;
    }

    const auto targetIdx = static_cast<size_t>(targetSlot);
    const int32_t oldParentSlot = m_parent[targetIdx];
    if (targetSlot != m_rootSlot && !isSlotAlive(oldParentSlot)) {
        Q_ASSERT(isSlotAlive(oldParentSlot));
        qCWarning(PhosphorTiles::lcTilesLib)
            << "SplitTree::wrapNodeSlot: target node is not the root and has no live parent";
        return;
    }
    const bool targetHorizontal = (m_flags[targetIdx] & FlagHorizontal) != 0;

    ensureSlotCapacity(2, 1);

    bool horizontal = m_rootSplitHorizontal;
    if (isSlotAlive(oldParentSlot)) {
        horizontal = (m_flags[static_cast<size_t>(oldParentSlot)] & FlagHorizontal) == 0;
    }

    const int32_t newInternalSlot = allocateSlot(QString{}, 0, oldParentSlot, false);
    const int32_t newLeafSlot = allocateSlot(newId, qHash(newId), newInternalSlot, true);

    const auto internalIdx = static_cast<size_t>(newInternalSlot);
    m_flags[internalIdx] = FlagAlive | (horizontal ? FlagHorizontal : uint8_t{0});
    m_splitRatios[internalIdx] = normalizeInitialRatio(ratio);
    m_firstChild[internalIdx] = newFirst ? newLeafSlot : targetSlot;
    m_secondChild[internalIdx] = newFirst ? targetSlot : newLeafSlot;
    m_parent[targetIdx] = newInternalSlot;

    if (targetSlot == m_rootSlot) {
        m_rootSlot = newInternalSlot;
    } else {
        const auto pIdx = static_cast<size_t>(oldParentSlot);
        if (m_firstChild[pIdx] == targetSlot) {
            m_firstChild[pIdx] = newInternalSlot;
        } else {
            m_secondChild[pIdx] = newInternalSlot;
        }
    }

    // Flip split axes in the wrapped subtree only when its root matches the new parent's axis.
    if (targetHorizontal == horizontal) {
        struct Frame
        {
            int32_t slot;
            int depth;
        };
        std::array<Frame, kMaxDfsStack> stack;
        int top = 0;
        stack[top++] = Frame{targetSlot, 0};
        while (top > 0) {
            const Frame cur = stack[--top];
            if (!isSlotAlive(cur.slot) || isSlotLeaf(cur.slot) || cur.depth > MaxRuntimeTreeDepth) {
                continue;
            }
            const auto idx = static_cast<size_t>(cur.slot);
            m_flags[idx] ^= FlagHorizontal;
            const int32_t first = m_firstChild[idx];
            const int32_t second = m_secondChild[idx];
            if (top + 2 <= kMaxDfsStack) {
                if (isSlotAlive(second) && !isSlotLeaf(second)) {
                    stack[top++] = Frame{second, cur.depth + 1};
                }
                if (isSlotAlive(first) && !isSlotLeaf(first)) {
                    stack[top++] = Frame{first, cur.depth + 1};
                }
            }
        }
    }

    invalidateLegacyView();
}

SplitTree::InsertReady SplitTree::prepareInsert(const QString& windowId)
{
    syncFromLegacyIfDirty();

    if (windowId.isEmpty()) {
        qCWarning(PhosphorTiles::lcTilesLib) << "SplitTree: empty windowId rejected";
        return InsertReady::Rejected;
    }

    if (findLeafSlot(windowId) >= 0) {
        qCWarning(PhosphorTiles::lcTilesLib) << "SplitTree: duplicate insert rejected" << windowId;
        return InsertReady::Rejected;
    }

    if (m_rootSlot < 0) {
        ensureSlotCapacity(1, 1);
        m_rootSlot = allocateSlot(windowId, qHash(windowId), -1, true);
        invalidateLegacyView();
        return InsertReady::Done;
    }

    if (treeHeight() >= MaxRuntimeTreeDepth) {
        qCWarning(PhosphorTiles::lcTilesLib) << "SplitTree: max depth reached, rejecting insert";
        return InsertReady::Rejected;
    }

    return InsertReady::Proceed;
}

void SplitTree::insertAtFocused(const QString& windowId, const QString& focusedWindowId, qreal initialRatio)
{
    const auto ready = prepareInsert(windowId);
    if (ready != InsertReady::Proceed) {
        return;
    }

    const int32_t focusedSlot = focusedWindowId.isEmpty() ? -1 : findLeafSlot(focusedWindowId);
    if (focusedSlot < 0) {
        qCDebug(PhosphorTiles::lcTilesLib) << "insertAtFocused: focused window not found, falling back to insertAtEnd"
                                           << "windowId=" << focusedWindowId;
        insertAtEndImpl(windowId, initialRatio);
        return;
    }

    splitLeafSlot(focusedSlot, windowId, initialRatio);
}

void SplitTree::insertAtEnd(const QString& windowId, qreal initialRatio)
{
    const auto ready = prepareInsert(windowId);
    if (ready != InsertReady::Proceed) {
        return;
    }

    insertAtEndImpl(windowId, initialRatio);
}

void SplitTree::insertAtEndImpl(const QString& windowId, qreal initialRatio)
{
    const int32_t rm = rightmostLeafSlot(m_rootSlot);
    if (rm < 0) {
        qCWarning(PhosphorTiles::lcTilesLib) << "insertAtEndImpl: no rightmost leaf found (corrupt tree?)";
        return;
    }

    splitLeafSlot(rm, windowId, initialRatio);
}

void SplitTree::insertAtPosition(const QString& windowId, int position, qreal initialRatio)
{
    const auto ready = prepareInsert(windowId);
    if (ready != InsertReady::Proceed) {
        return;
    }

    const int32_t target = leafSlotAtIndex(position);
    if (target < 0) {
        insertAtEndImpl(windowId, initialRatio);
        return;
    }

    splitLeafSlot(target, windowId, initialRatio, /*newFirst=*/true);
}

void SplitTree::insertAtPositionAndDepth(const QString& windowId, int position, int targetDepth, qreal initialRatio,
                                         bool newFirst)
{
    const auto ready = prepareInsert(windowId);
    if (ready != InsertReady::Proceed) {
        return;
    }

    const int anchorIndex = newFirst ? position : (position - 1);
    const int32_t target = leafSlotAtIndex(anchorIndex);
    if (target < 0) {
        insertAtEndImpl(windowId, initialRatio);
        return;
    }

    int curDepth = 0;
    for (int32_t probe = m_parent[static_cast<size_t>(target)]; isSlotAlive(probe) && curDepth <= MaxRuntimeTreeDepth;
         probe = m_parent[static_cast<size_t>(probe)]) {
        ++curDepth;
    }

    const int clampedTarget = std::max(0, targetDepth);
    int32_t wrapSlot = target;
    while (wrapSlot != m_rootSlot && curDepth > clampedTarget) {
        const int32_t parentSlot = m_parent[static_cast<size_t>(wrapSlot)];
        if (!isSlotAlive(parentSlot)) {
            break;
        }
        const auto pIdx = static_cast<size_t>(parentSlot);
        const int32_t spineChild = newFirst ? m_firstChild[pIdx] : m_secondChild[pIdx];
        if (spineChild != wrapSlot) {
            break;
        }
        wrapSlot = parentSlot;
        --curDepth;
    }

    wrapNodeSlot(wrapSlot, windowId, initialRatio, newFirst);
}

// =============================================================================
// Mutations — Remove
// =============================================================================

void SplitTree::remove(const QString& windowId)
{
    syncFromLegacyIfDirty();

    const int32_t leafSlot = findLeafSlot(windowId);
    if (leafSlot < 0) {
        qCWarning(PhosphorTiles::lcTilesLib) << "remove: window not found" << "windowId=" << windowId;
        return;
    }

    if (leafSlot == m_rootSlot) {
        freeSlot(leafSlot);
        m_rootSlot = -1;
        invalidateLegacyView();
        return;
    }

    const int32_t parentSlot = m_parent[static_cast<size_t>(leafSlot)];
    Q_ASSERT(isSlotAlive(parentSlot));
    if (!isSlotAlive(parentSlot)) {
        qCWarning(PhosphorTiles::lcTilesLib)
            << "SplitTree::remove: leaf is not the root but has no parent — tree corrupt";
        return;
    }

    const auto pIdx = static_cast<size_t>(parentSlot);
    const int32_t siblingSlot = (m_firstChild[pIdx] == leafSlot) ? m_secondChild[pIdx] : m_firstChild[pIdx];
    const int32_t grandparentSlot = m_parent[pIdx];

    if (!isSlotAlive(siblingSlot)) {
        qCWarning(PhosphorTiles::lcTilesLib) << "SplitTree::remove: half-constructed node detected (missing sibling),"
                                             << "recovering by removing parent node";
        if (isSlotAlive(grandparentSlot)) {
            const auto gpIdx = static_cast<size_t>(grandparentSlot);
            if (m_firstChild[gpIdx] == parentSlot) {
                m_firstChild[gpIdx] = -1;
            } else {
                m_secondChild[gpIdx] = -1;
            }
        } else {
            m_rootSlot = -1;
        }
        freeSlot(leafSlot);
        freeSlot(parentSlot);
        invalidateLegacyView();
        return;
    }

    if (parentSlot == m_rootSlot) {
        m_parent[static_cast<size_t>(siblingSlot)] = -1;
        m_rootSlot = siblingSlot;
    } else if (isSlotAlive(grandparentSlot)) {
        const auto gpIdx = static_cast<size_t>(grandparentSlot);
        m_parent[static_cast<size_t>(siblingSlot)] = grandparentSlot;
        if (m_firstChild[gpIdx] == parentSlot) {
            m_firstChild[gpIdx] = siblingSlot;
        } else {
            m_secondChild[gpIdx] = siblingSlot;
        }
    } else {
        qCWarning(PhosphorTiles::lcTilesLib)
            << "SplitTree::remove: parent is not the root but has no grandparent — tree corrupt";
        return;
    }

    freeSlot(leafSlot);
    freeSlot(parentSlot);
    invalidateLegacyView();
}

// =============================================================================
// Mutations — Swap / Resize
// =============================================================================

void SplitTree::swap(const QString& windowId1, const QString& windowId2)
{
    syncFromLegacyIfDirty();

    if (windowId1 == windowId2) {
        return;
    }

    const int32_t slot1 = findLeafSlot(windowId1);
    const int32_t slot2 = findLeafSlot(windowId2);

    if (slot1 < 0 || slot2 < 0) {
        qCWarning(PhosphorTiles::lcTilesLib) << "swap: one or both windows not found"
                                             << "id1=" << windowId1 << "id2=" << windowId2;
        return;
    }

    const auto idx1 = static_cast<size_t>(slot1);
    const auto idx2 = static_cast<size_t>(slot2);
    std::swap(m_windowIds[idx1], m_windowIds[idx2]);
    std::swap(m_leafHashes[static_cast<size_t>(m_slotToLeafIdx[idx1])],
              m_leafHashes[static_cast<size_t>(m_slotToLeafIdx[idx2])]);
    if (m_legacyRoot && idx1 < m_legacyNodes.size() && idx2 < m_legacyNodes.size() && m_legacyNodes[idx1]
        && m_legacyNodes[idx2]) {
        std::swap(m_legacyNodes[idx1]->windowId, m_legacyNodes[idx2]->windowId);
    }
}

bool SplitTree::swapLeaves(const QString& a, const QString& b)
{
    syncFromLegacyIfDirty();

    const int32_t slotA = findLeafSlot(a);
    if (slotA < 0) {
        return false;
    }
    if (a == b) {
        return true;
    }
    const int32_t slotB = findLeafSlot(b);
    if (slotB < 0) {
        return false;
    }

    const auto idxA = static_cast<size_t>(slotA);
    const auto idxB = static_cast<size_t>(slotB);
    std::swap(m_windowIds[idxA], m_windowIds[idxB]);
    std::swap(m_leafHashes[static_cast<size_t>(m_slotToLeafIdx[idxA])],
              m_leafHashes[static_cast<size_t>(m_slotToLeafIdx[idxB])]);
    if (m_legacyRoot && idxA < m_legacyNodes.size() && idxB < m_legacyNodes.size() && m_legacyNodes[idxA]
        && m_legacyNodes[idxB]) {
        std::swap(m_legacyNodes[idxA]->windowId, m_legacyNodes[idxB]->windowId);
    }
    return true;
}

void SplitTree::resizeSplit(const QString& windowId, qreal newRatio)
{
    syncFromLegacyIfDirty();

    const int32_t leafSlot = findLeafSlot(windowId);
    if (leafSlot < 0) {
        qCWarning(PhosphorTiles::lcTilesLib) << "resizeSplit: window not found" << "windowId=" << windowId;
        return;
    }

    const int32_t parentSlot = m_parent[static_cast<size_t>(leafSlot)];
    if (!isSlotAlive(parentSlot)) {
        qCDebug(PhosphorTiles::lcTilesLib) << "resizeSplit: leaf is root, no parent split to resize";
        return;
    }

    resizeSplitHandle(handleForSlot(parentSlot), newRatio);
}

void SplitTree::resizeSplitNode(SplitNode* node, qreal newRatio)
{
    syncFromLegacyIfDirty();

    if (!node || node->isLeaf()) {
        qCDebug(PhosphorTiles::lcTilesLib) << "resizeSplitNode: null or leaf node, ignoring";
        return;
    }

    const qreal clamped = std::clamp(newRatio, MinSplitRatio, MaxSplitRatio);
    node->splitRatio = clamped;

    for (size_t i = 0; i < m_legacyNodes.size(); ++i) {
        if (m_legacyNodes[i] == node && (m_flags[i] & FlagAlive) != 0) {
            m_splitRatios[i] = clamped;
            return;
        }
    }
}

const SplitNode* SplitTree::splitOwningEdge(const QString& windowId, Edge edge) const
{
    syncFromLegacyIfDirty();
    const int32_t slot = splitSlotOwningEdge(windowId, edge);
    if (slot < 0) {
        return nullptr;
    }
    if (!m_legacyRoot) {
        ensureLegacyView();
    }
    const auto idx = static_cast<size_t>(slot);
    return (idx < m_legacyNodes.size()) ? m_legacyNodes[idx] : nullptr;
}

SplitNode* SplitTree::splitOwningEdge(const QString& windowId, Edge edge)
{
    const SplitNode* node = std::as_const(*this).splitOwningEdge(windowId, edge);
    if (node) {
        m_legacyDirty = true;
    }
    return const_cast<SplitNode*>(node);
}

// =============================================================================
// Geometry (iterative flat SoA pass)
// =============================================================================

template<typename OutVec>
void SplitTree::applyGeometryImpl(const QRect& area, int innerGap, OutVec& out) const
{
    out.clear();
    if (area.width() <= 0 || area.height() <= 0 || m_rootSlot < 0) {
        return;
    }

    syncFromLegacyIfDirty();

    const int gap = std::max(0, innerGap);
    if constexpr (std::is_same_v<OutVec, QVector<QRect>>) {
        out.reserve(static_cast<qsizetype>(m_leafSlots.size()));
    } else {
        out.reserve(m_leafSlots.size());
    }

    const auto slotCount = static_cast<int32_t>(m_flags.size());
    const qreal* ratios = m_splitRatios.data();
    const int32_t* firstChildren = m_firstChild.data();
    const int32_t* secondChildren = m_secondChild.data();
    const uint8_t* flags = m_flags.data();

    struct WorkItem
    {
        int32_t slot;
        int x;
        int y;
        int w;
        int h;
        int gap;
        int depth;
    };

    std::array<WorkItem, kMaxDfsStack> stack;
    int top = 0;

    int32_t curSlot = m_rootSlot;
    int curX = area.x();
    int curY = area.y();
    int curW = area.width();
    int curH = area.height();
    int curGap = gap;
    int curDepth = 0;

    for (;;) {
        if (curSlot < 0) {
            const QRect originRect(curX, curY, 1, 1);
            for (int i = 0; i < curGap; ++i) {
                out.push_back(originRect);
            }
        } else if (curSlot < slotCount && (flags[curSlot] & FlagAlive) != 0 && curDepth <= MaxRuntimeTreeDepth) {
            const int32_t first = firstChildren[curSlot];
            const int32_t second = secondChildren[curSlot];
            if (first < 0 && second < 0) {
                out.push_back(QRect(curX, curY, curW, curH));
            } else if (first >= 0 && first < slotCount && second >= 0 && second < slotCount) {
                const qreal ratio = std::clamp(ratios[curSlot], MinSplitRatio, MaxSplitRatio);
                const bool horizontal = (flags[curSlot] & FlagHorizontal) != 0;
                const int totalSize = horizontal ? curH : curW;
                const int contentSize = totalSize - curGap;

                if (contentSize <= 0) {
                    qCWarning(PhosphorTiles::lcTilesLib)
                        << "splitDimension: innerGap=" << curGap << "exceeds available size=" << totalSize
                        << "— second subtree collapsed to 1x1 origin rects (mapping preserved)";
                    const int secondLeaves = countSubtreeLeaves(second);
                    if (secondLeaves > 0 && top < kMaxDfsStack) {
                        stack[top++] = WorkItem{-1, curX, curY, 1, 1, secondLeaves, curDepth + 1};
                    }
                    curSlot = first;
                    curGap = 0;
                    ++curDepth;
                    continue;
                }

                const int firstSize = std::max(1, static_cast<int>(contentSize * ratio));
                const int secondSize = std::max(1, contentSize - firstSize);

                if (horizontal) {
                    const int secondY = std::min(curY + firstSize + curGap, curY + curH - 1);
                    const int clampedH = std::max(1, std::min(secondSize, curY + curH - secondY));
                    if (top < kMaxDfsStack) {
                        stack[top++] = WorkItem{second, curX, secondY, curW, clampedH, curGap, curDepth + 1};
                    }
                    curSlot = first;
                    curH = firstSize;
                    ++curDepth;
                    continue;
                }
                const int secondX = std::min(curX + firstSize + curGap, curX + curW - 1);
                const int clampedW = std::max(1, std::min(secondSize, curX + curW - secondX));
                if (top < kMaxDfsStack) {
                    stack[top++] = WorkItem{second, secondX, curY, clampedW, curH, curGap, curDepth + 1};
                }
                curSlot = first;
                curW = firstSize;
                ++curDepth;
                continue;
            } else {
                qCWarning(PhosphorTiles::lcTilesLib) << "Corrupt internal node: missing child";
            }
        }

        if (top == 0) {
            break;
        }
        const WorkItem& next = stack[--top];
        curSlot = next.slot;
        curX = next.x;
        curY = next.y;
        curW = next.w;
        curH = next.h;
        curGap = next.gap;
        curDepth = next.depth;
    }
}

QVector<QRect> SplitTree::applyGeometry(const QRect& area, int innerGap) const
{
    QVector<QRect> zones;
    applyGeometryImpl(area, innerGap, zones);
    return zones;
}

void SplitTree::applyGeometryInto(const QRect& area, int innerGap, QVector<QRect>& out) const
{
    applyGeometryImpl(area, innerGap, out);
}

void SplitTree::applyGeometryInto(const QRect& area, int innerGap, std::pmr::vector<QRect>& out) const
{
    applyGeometryImpl(area, innerGap, out);
}

} // namespace PhosphorTiles
