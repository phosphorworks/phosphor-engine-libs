// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/TilingStateStore.h>

#include <QHashFunctions>
#include <QtMath>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory_resource>
#include <utility>

namespace PhosphorTiles {

using namespace AutotileDefaults;

namespace {

const QString& emptyWindowId() noexcept
{
    static const QString kEmpty;
    return kEmpty;
}

} // anonymous namespace

TilingStateStore::TilingStateStore(const QString& screenId)
    : m_screenId(screenId)
{
}

TilingStateStore::~TilingStateStore() = default;

TilingStateStore::TilingStateStore(TilingStateStore&& other) noexcept
    : m_idHashes(std::move(other.m_idHashes))
    , m_flags(std::move(other.m_flags))
    , m_orderPos(std::move(other.m_orderPos))
    , m_generations(std::move(other.m_generations))
    , m_freeSlots(std::move(other.m_freeSlots))
    , m_order(std::move(other.m_order))
    , m_windowIds(std::move(other.m_windowIds))
    , m_screenId(std::move(other.m_screenId))
    , m_calculatedZones(std::move(other.m_calculatedZones))
    , m_splitTree(std::move(other.m_splitTree))
    , m_scriptState(std::move(other.m_scriptState))
    , m_tiledCount(std::exchange(other.m_tiledCount, 0))
    , m_floatingCount(std::exchange(other.m_floatingCount, 0))
    , m_masterCount(std::exchange(other.m_masterCount, DefaultMasterCount))
    , m_splitRatio(std::exchange(other.m_splitRatio, DefaultSplitRatio))
    , m_screenPortrait(std::exchange(other.m_screenPortrait, false))
    , m_focusedHandle(std::exchange(other.m_focusedHandle, TiledWindowHandle{}))
    , m_lastTiledFocusHandle(std::exchange(other.m_lastTiledFocusHandle, TiledWindowHandle{}))
    , m_lastFloatingFocusHandle(std::exchange(other.m_lastFloatingFocusHandle, TiledWindowHandle{}))
{
}

TilingStateStore TilingStateStore::clone() const
{
    TilingStateStore copy(m_screenId);
    copy.m_idHashes = m_idHashes;
    copy.m_flags = m_flags;
    copy.m_orderPos = m_orderPos;
    copy.m_generations = m_generations;
    copy.m_freeSlots = m_freeSlots;
    copy.m_order = m_order;
    copy.m_windowIds = m_windowIds;
    copy.m_calculatedZones = m_calculatedZones;
    copy.m_splitTree = m_splitTree ? std::make_unique<SplitTree>(m_splitTree->clone()) : nullptr;
    copy.m_scriptState = m_scriptState;
    copy.m_tiledCount = m_tiledCount;
    copy.m_floatingCount = m_floatingCount;
    copy.m_masterCount = m_masterCount;
    copy.m_splitRatio = m_splitRatio;
    copy.m_screenPortrait = m_screenPortrait;
    copy.m_focusedHandle = m_focusedHandle;
    copy.m_lastTiledFocusHandle = m_lastTiledFocusHandle;
    copy.m_lastFloatingFocusHandle = m_lastFloatingFocusHandle;
    return copy;
}

TilingStateStore& TilingStateStore::operator=(TilingStateStore&& other) noexcept
{
    if (this != &other) {
        m_idHashes = std::move(other.m_idHashes);
        m_flags = std::move(other.m_flags);
        m_orderPos = std::move(other.m_orderPos);
        m_generations = std::move(other.m_generations);
        m_freeSlots = std::move(other.m_freeSlots);
        m_order = std::move(other.m_order);
        m_windowIds = std::move(other.m_windowIds);
        m_screenId = std::move(other.m_screenId);
        m_calculatedZones = std::move(other.m_calculatedZones);
        m_splitTree = std::move(other.m_splitTree);
        m_scriptState = std::move(other.m_scriptState);
        m_tiledCount = std::exchange(other.m_tiledCount, 0);
        m_floatingCount = std::exchange(other.m_floatingCount, 0);
        m_masterCount = std::exchange(other.m_masterCount, DefaultMasterCount);
        m_splitRatio = std::exchange(other.m_splitRatio, DefaultSplitRatio);
        m_screenPortrait = std::exchange(other.m_screenPortrait, false);
        m_focusedHandle = std::exchange(other.m_focusedHandle, TiledWindowHandle{});
        m_lastTiledFocusHandle = std::exchange(other.m_lastTiledFocusHandle, TiledWindowHandle{});
        m_lastFloatingFocusHandle = std::exchange(other.m_lastFloatingFocusHandle, TiledWindowHandle{});
    }
    return *this;
}

void TilingStateStore::reserve(int expectedWindows)
{
    if (expectedWindows <= 0) {
        return;
    }
    const auto cap = static_cast<size_t>(expectedWindows);
    if (m_idHashes.capacity() < cap) {
        m_idHashes.reserve(cap);
    }
    if (m_orderPos.capacity() < cap) {
        m_orderPos.reserve(cap);
    }
    if (m_generations.capacity() < cap) {
        m_generations.reserve(cap);
    }
    if (m_freeSlots.capacity() < cap) {
        m_freeSlots.reserve(cap);
    }
    if (m_windowIds.capacity() < cap) {
        m_windowIds.reserve(cap);
    }
    if (m_flags.capacity() < cap) {
        m_flags.reserve(cap);
    }
    if (m_order.capacity() < cap) {
        m_order.reserve(cap);
    }
    if (m_splitTree) {
        m_splitTree->reserveNodes(expectedWindows);
    }
}

// =============================================================================
// Slot-map internals
// =============================================================================

bool TilingStateStore::isSlotAlive(uint32_t slot) const noexcept
{
    return slot < m_flags.size() && ((m_flags[slot] & FlagAlive) != 0);
}

TiledWindowHandle TilingStateStore::handleForSlot(uint32_t slot) const noexcept
{
    if (!isSlotAlive(slot)) {
        return {};
    }
    return TiledWindowHandle{slot, m_generations[slot]};
}

int32_t TilingStateStore::resolveHandle(TiledWindowHandle handle) const noexcept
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

int32_t TilingStateStore::findSlot(const QString& windowId) const noexcept
{
    if (m_order.empty() || windowId.isEmpty()) {
        return -1;
    }
    const size_t targetHash = qHash(windowId);
    const size_t* hashes = m_idHashes.data();
    const uint32_t* order = m_order.data();
    const size_t count = m_order.size();
    for (size_t i = 0; i < count; ++i) {
        const uint32_t slot = order[i];
        if (hashes[slot] == targetHash && m_windowIds[slot] == windowId) {
            return static_cast<int32_t>(slot);
        }
    }
    return -1;
}

void TilingStateStore::ensureSlotCapacity(size_t extraSlots)
{
    const size_t freeAvail = m_freeSlots.size();
    const size_t grow = (extraSlots > freeAvail) ? (extraSlots - freeAvail) : 0;
    const size_t needed = m_flags.size() + grow;
    const size_t target =
        (needed > m_flags.capacity()) ? std::max(needed, std::max<size_t>(8, m_flags.capacity() * 2)) : needed;

    // Reserve each column against its own capacity so a partial allocation failure
    // cannot leave a later column under-reserved for noexcept allocateSlot().
    if (m_idHashes.capacity() < target) {
        m_idHashes.reserve(target);
    }
    if (m_orderPos.capacity() < target) {
        m_orderPos.reserve(target);
    }
    if (m_generations.capacity() < target) {
        m_generations.reserve(target);
    }
    if (m_windowIds.capacity() < target) {
        m_windowIds.reserve(target);
    }
    // Keep m_freeSlots capacity >= total slot count so freeSlot() is strictly noexcept.
    if (m_freeSlots.capacity() < target) {
        m_freeSlots.reserve(target);
    }
    if (m_flags.capacity() < target) {
        m_flags.reserve(target);
    }

    const size_t neededOrder = m_order.size() + extraSlots;
    const size_t targetOrder = (neededOrder > m_order.capacity())
        ? std::max(neededOrder, std::max<size_t>(8, m_order.capacity() * 2))
        : neededOrder;
    if (m_order.capacity() < targetOrder) {
        m_order.reserve(targetOrder);
    }
}

uint32_t TilingStateStore::allocateSlot(const QString& windowId, size_t idHash, int32_t orderPos) noexcept
{
    size_t idx = 0;
    if (!m_freeSlots.empty()) {
        idx = m_freeSlots.back();
        m_freeSlots.pop_back();
        m_idHashes[idx] = idHash;
        m_flags[idx] = FlagAlive;
        m_orderPos[idx] = orderPos;
        m_windowIds[idx] = windowId;
    } else {
        idx = m_flags.size();
        m_idHashes.push_back(idHash);
        m_flags.push_back(FlagAlive);
        m_orderPos.push_back(orderPos);
        m_generations.push_back(1U);
        m_windowIds.push_back(windowId);
    }
    return static_cast<uint32_t>(idx);
}

void TilingStateStore::freeSlot(uint32_t slot) noexcept
{
    if (!isSlotAlive(slot)) {
        return;
    }
    m_flags[slot] = 0;
    m_orderPos[slot] = -1;
    m_idHashes[slot] = 0;
    m_windowIds[slot].clear();
    uint32_t nextGen = m_generations[slot] + 1U;
    if (nextGen == 0U) {
        nextGen = 1U;
    }
    m_generations[slot] = nextGen;
    m_freeSlots.push_back(slot);
}

void TilingStateStore::clearSlotsKeepCapacity() noexcept
{
    m_freeSlots.clear();
    m_order.clear();
    for (size_t i = 0; i < m_flags.size(); ++i) {
        if ((m_flags[i] & FlagAlive) != 0) {
            uint32_t nextGen = m_generations[i] + 1U;
            if (nextGen == 0U) {
                nextGen = 1U;
            }
            m_generations[i] = nextGen;
            m_flags[i] = 0;
            m_orderPos[i] = -1;
            m_idHashes[i] = 0;
            m_windowIds[i].clear();
        }
        m_freeSlots.push_back(static_cast<uint32_t>(i));
    }
    m_tiledCount = 0;
    m_floatingCount = 0;
}

// =============================================================================
// Screen identity
// =============================================================================

const QString& TilingStateStore::screenId() const noexcept
{
    return m_screenId;
}

bool TilingStateStore::setScreenId(const QString& screenId)
{
    if (m_screenId == screenId) {
        return false;
    }
    m_screenId = screenId;
    return true;
}

// =============================================================================
// Generational handle queries
// =============================================================================

bool TilingStateStore::isValidHandle(TiledWindowHandle handle) const noexcept
{
    return resolveHandle(handle) >= 0;
}

TiledWindowHandle TilingStateStore::findHandle(const QString& windowId) const noexcept
{
    const int32_t slot = findSlot(windowId);
    return (slot >= 0) ? handleForSlot(static_cast<uint32_t>(slot)) : TiledWindowHandle{};
}

bool TilingStateStore::isFloating(TiledWindowHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    return slot >= 0 && ((m_flags[static_cast<size_t>(slot)] & FlagFloating) != 0);
}

int TilingStateStore::windowIndex(TiledWindowHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    return (slot >= 0) ? m_orderPos[static_cast<size_t>(slot)] : -1;
}

int TilingStateStore::tiledWindowIndex(TiledWindowHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    if (slot < 0) {
        return -1;
    }
    const auto uSlot = static_cast<size_t>(slot);
    if ((m_flags[uSlot] & FlagFloating) != 0) {
        return -1;
    }
    const int32_t rawPos = m_orderPos[uSlot];
    if (rawPos < 0) {
        return -1;
    }
    // When no windows float, the tiled index equals the raw order position in O(1).
    if (m_floatingCount == 0) {
        return rawPos;
    }
    int tiledIdx = 0;
    const uint32_t* order = m_order.data();
    const uint8_t* flags = m_flags.data();
    for (int32_t i = 0; i < rawPos; ++i) {
        if ((flags[order[i]] & FlagFloating) == 0) {
            ++tiledIdx;
        }
    }
    return tiledIdx;
}

QString TilingStateStore::windowId(TiledWindowHandle handle) const
{
    const int32_t slot = resolveHandle(handle);
    return (slot >= 0) ? m_windowIds[static_cast<size_t>(slot)] : QString{};
}

const QString& TilingStateStore::windowIdRef(TiledWindowHandle handle) const noexcept
{
    const int32_t slot = resolveHandle(handle);
    return (slot >= 0) ? m_windowIds[static_cast<size_t>(slot)] : emptyWindowId();
}

TiledWindowHandle TilingStateStore::focusedHandle() const noexcept
{
    return m_focusedHandle;
}

TiledWindowHandle TilingStateStore::lastTiledFocusHandle() const noexcept
{
    return m_lastTiledFocusHandle;
}

TiledWindowHandle TilingStateStore::lastFloatingFocusHandle() const noexcept
{
    return m_lastFloatingFocusHandle;
}

std::span<const uint32_t> TilingStateStore::orderSlots() const noexcept
{
    return std::span<const uint32_t>(m_order.data(), m_order.size());
}

TiledWindowHandle TilingStateStore::handleAtOrderPosition(int orderIndex) const noexcept
{
    if (orderIndex < 0 || static_cast<size_t>(orderIndex) >= m_order.size()) {
        return {};
    }
    return handleForSlot(m_order[static_cast<size_t>(orderIndex)]);
}

bool TilingStateStore::isSlotFloating(uint32_t slot) const noexcept
{
    return isSlotAlive(slot) && ((m_flags[slot] & FlagFloating) != 0);
}

const QString& TilingStateStore::slotWindowId(uint32_t slot) const noexcept
{
    return isSlotAlive(slot) ? m_windowIds[slot] : emptyWindowId();
}

void TilingStateStore::collectTiledHandles(std::pmr::vector<TiledWindowHandle>& out) const
{
    out.clear();
    out.reserve(static_cast<size_t>(m_tiledCount));
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) == 0) {
            out.push_back(TiledWindowHandle{slot, m_generations[slot]});
        }
    }
}

void TilingStateStore::collectFloatingHandles(std::pmr::vector<TiledWindowHandle>& out) const
{
    out.clear();
    out.reserve(static_cast<size_t>(m_floatingCount));
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) != 0) {
            out.push_back(TiledWindowHandle{slot, m_generations[slot]});
        }
    }
}

// =============================================================================
// Window order & counts
// =============================================================================

int TilingStateStore::windowCount() const noexcept
{
    return static_cast<int>(m_order.size());
}

int TilingStateStore::tiledWindowCount() const noexcept
{
    return m_tiledCount;
}

int TilingStateStore::floatingWindowCount() const noexcept
{
    return m_floatingCount;
}

QStringList TilingStateStore::windowOrder() const
{
    QStringList list;
    list.reserve(static_cast<qsizetype>(m_order.size()));
    for (uint32_t slot : m_order) {
        list.append(m_windowIds[slot]);
    }
    return list;
}

QStringList TilingStateStore::tiledWindows() const
{
    QStringList tiled;
    tiled.reserve(m_tiledCount);
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) == 0) {
            tiled.append(m_windowIds[slot]);
        }
    }
    return tiled;
}

QStringList TilingStateStore::floatingWindows() const
{
    QStringList list;
    list.reserve(m_floatingCount);
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) != 0) {
            list.append(m_windowIds[slot]);
        }
    }
    // Sort alphabetically for deterministic ordering across tests and fallback pools.
    list.sort();
    return list;
}

QStringList TilingStateStore::masterWindows() const
{
    QStringList masters;
    const int limit = std::min(m_masterCount, m_tiledCount);
    masters.reserve(limit);
    int tiledIdx = 0;
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) != 0) {
            continue;
        }
        if (tiledIdx >= m_masterCount) {
            break;
        }
        masters.append(m_windowIds[slot]);
        ++tiledIdx;
    }
    return masters;
}

QStringList TilingStateStore::stackWindows() const
{
    QStringList stack;
    if (m_tiledCount <= m_masterCount) {
        return stack;
    }
    stack.reserve(m_tiledCount - m_masterCount);
    int tiledIdx = 0;
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) != 0) {
            continue;
        }
        if (tiledIdx >= m_masterCount) {
            stack.append(m_windowIds[slot]);
        }
        ++tiledIdx;
    }
    return stack;
}

int TilingStateStore::windowIndex(const QString& windowId) const noexcept
{
    const int32_t slot = findSlot(windowId);
    return (slot >= 0) ? m_orderPos[static_cast<size_t>(slot)] : -1;
}

bool TilingStateStore::containsWindow(const QString& windowId) const noexcept
{
    return findSlot(windowId) >= 0;
}

int TilingStateStore::tiledWindowIndex(const QString& windowId) const noexcept
{
    const int32_t slot = findSlot(windowId);
    if (slot < 0) {
        return -1;
    }
    return tiledWindowIndex(handleForSlot(static_cast<uint32_t>(slot)));
}

bool TilingStateStore::isMaster(const QString& windowId) const noexcept
{
    const int idx = tiledWindowIndex(windowId);
    return idx >= 0 && idx < m_masterCount;
}

bool TilingStateStore::isFloating(const QString& windowId) const noexcept
{
    const int32_t slot = findSlot(windowId);
    return slot >= 0 && ((m_flags[static_cast<size_t>(slot)] & FlagFloating) != 0);
}

// =============================================================================
// Window mutations
// =============================================================================

bool TilingStateStore::addWindow(const QString& windowId, int position)
{
    if (windowId.isEmpty() || findSlot(windowId) >= 0) {
        return false;
    }

    if (m_tiledCount >= MaxRuntimeTreeDepth) {
        return false;
    }

    ensureSlotCapacity(1);

    const auto orderSize = static_cast<int>(m_order.size());
    const bool appendToEnd = (position < 0 || position >= orderSize);
    const int insertPos = appendToEnd ? orderSize : position;

    const uint32_t slot = allocateSlot(windowId, qHash(windowId), insertPos);
    if (appendToEnd) {
        m_order.push_back(slot);
    } else {
        m_order.insert(m_order.begin() + insertPos, slot);
        for (size_t i = static_cast<size_t>(insertPos) + 1; i < m_order.size(); ++i) {
            m_orderPos[m_order[i]] = static_cast<int32_t>(i);
        }
    }
    ++m_tiledCount;

    if (m_splitTree) {
        syncTreeInsert(windowId, appendToEnd ? -1 : insertPos);
    } else {
        syncTreeLazyCreate();
    }
    return true;
}

TilingStateStore::RemoveResult TilingStateStore::removeWindow(const QString& windowId)
{
    RemoveResult result;
    const int32_t slot = findSlot(windowId);
    if (slot < 0) {
        return result;
    }

    const auto uSlot = static_cast<uint32_t>(slot);
    const int32_t pos = m_orderPos[uSlot];
    const bool wasFloating = (m_flags[uSlot] & FlagFloating) != 0;
    const TiledWindowHandle handle = handleForSlot(uSlot);

    m_order.erase(m_order.begin() + pos);
    for (size_t i = static_cast<size_t>(pos); i < m_order.size(); ++i) {
        m_orderPos[m_order[i]] = static_cast<int32_t>(i);
    }

    if (wasFloating) {
        if (m_floatingCount > 0) {
            --m_floatingCount;
        }
    } else {
        if (m_tiledCount > 0) {
            --m_tiledCount;
        }
        syncTreeRemove(windowId);
    }

    if (m_lastTiledFocusHandle == handle) {
        m_lastTiledFocusHandle = {};
    }
    if (m_lastFloatingFocusHandle == handle) {
        m_lastFloatingFocusHandle = {};
    }
    if (m_focusedHandle == handle) {
        m_focusedHandle = {};
        result.focusCleared = true;
    }

    freeSlot(uSlot);

    result.removed = true;
    result.wasFloating = wasFloating;
    return result;
}

TilingStateStore::OrderMutationResult TilingStateStore::moveWindow(int fromIndex, int toIndex)
{
    OrderMutationResult result;
    const auto orderSize = static_cast<int>(m_order.size());
    if (fromIndex < 0 || fromIndex >= orderSize || toIndex < 0 || toIndex >= orderSize) {
        return result;
    }
    if (fromIndex == toIndex) {
        result.ok = true;
        return result;
    }

    const uint32_t srcSlot = m_order[static_cast<size_t>(fromIndex)];
    const uint32_t dstSlot = m_order[static_cast<size_t>(toIndex)];
    const bool adjacent = (std::abs(fromIndex - toIndex) == 1);
    const bool srcFloating = (m_flags[srcSlot] & FlagFloating) != 0;
    const bool dstFloating = (m_flags[dstSlot] & FlagFloating) != 0;

    const bool fastPathCandidate = adjacent && m_splitTree && !srcFloating && !dstFloating
        && m_splitTree->leafHandleForWindow(m_windowIds[srcSlot]).isValid()
        && m_splitTree->leafHandleForWindow(m_windowIds[dstSlot]).isValid();

    bool fastPathDone = false;
    if (fastPathCandidate) {
        fastPathDone = m_splitTree->swapLeaves(m_windowIds[srcSlot], m_windowIds[dstSlot]);
    }

    if (fromIndex < toIndex) {
        std::rotate(m_order.begin() + fromIndex, m_order.begin() + fromIndex + 1, m_order.begin() + toIndex + 1);
        for (int i = fromIndex; i <= toIndex; ++i) {
            m_orderPos[m_order[static_cast<size_t>(i)]] = i;
        }
    } else {
        std::rotate(m_order.begin() + toIndex, m_order.begin() + fromIndex, m_order.begin() + fromIndex + 1);
        for (int i = toIndex; i <= fromIndex; ++i) {
            m_orderPos[m_order[static_cast<size_t>(i)]] = i;
        }
    }

    if (!fastPathDone) {
        const RebuildResult rb = rebuildSplitTree();
        result.truncated = rb.truncated;
        result.focusCleared = rb.focusCleared;
    }

    result.ok = true;
    result.changed = true;
    return result;
}

TilingStateStore::OrderMutationResult TilingStateStore::swapWindows(int index1, int index2)
{
    OrderMutationResult result;
    const auto orderSize = static_cast<int>(m_order.size());
    if (index1 < 0 || index1 >= orderSize || index2 < 0 || index2 >= orderSize) {
        return result;
    }
    if (index1 == index2) {
        result.ok = true;
        return result;
    }

    const uint32_t slot1 = m_order[static_cast<size_t>(index1)];
    const uint32_t slot2 = m_order[static_cast<size_t>(index2)];
    const bool floating1 = (m_flags[slot1] & FlagFloating) != 0;
    const bool floating2 = (m_flags[slot2] & FlagFloating) != 0;

    std::swap(m_order[static_cast<size_t>(index1)], m_order[static_cast<size_t>(index2)]);
    m_orderPos[slot1] = index2;
    m_orderPos[slot2] = index1;

    if (floating1 && floating2) {
        // Two floating slots swapping leave the tiled subsequence unchanged.
    } else if (!floating1 && !floating2 && m_splitTree && m_splitTree->leafHandleForWindow(m_windowIds[slot1]).isValid()
               && m_splitTree->leafHandleForWindow(m_windowIds[slot2]).isValid()) {
        syncTreeSwap(m_windowIds[slot1], m_windowIds[slot2]);
    } else {
        const RebuildResult rb = rebuildSplitTree();
        result.truncated = rb.truncated;
        result.focusCleared = rb.focusCleared;
    }

    result.ok = true;
    result.changed = true;
    return result;
}

TilingStateStore::OrderMutationResult TilingStateStore::swapWindowsById(const QString& windowId1,
                                                                        const QString& windowId2)
{
    const int index1 = windowIndex(windowId1);
    const int index2 = windowIndex(windowId2);
    if (index1 < 0 || index2 < 0) {
        return {};
    }
    return swapWindows(index1, index2);
}

TilingStateStore::OrderMutationResult TilingStateStore::promoteToMaster(const QString& windowId)
{
    OrderMutationResult result;
    const int index = windowIndex(windowId);
    if (index < 0) {
        return result;
    }
    if (index == 0) {
        result.ok = true;
        return result;
    }

    std::rotate(m_order.begin(), m_order.begin() + index, m_order.begin() + index + 1);
    for (int i = 0; i <= index; ++i) {
        m_orderPos[m_order[static_cast<size_t>(i)]] = i;
    }

    const RebuildResult rb = rebuildSplitTree();
    result.ok = true;
    result.changed = true;
    result.truncated = rb.truncated;
    result.focusCleared = rb.focusCleared;
    return result;
}

bool TilingStateStore::insertAfterFocused(const QString& windowId)
{
    if (windowId.isEmpty() || findSlot(windowId) >= 0) {
        return false;
    }
    int insertPos = -1;
    const int focusedIdx = windowIndex(m_focusedHandle);
    if (focusedIdx >= 0) {
        insertPos = focusedIdx + 1;
    }
    return addWindow(windowId, insertPos);
}

TilingStateStore::OrderMutationResult TilingStateStore::moveToPosition(const QString& windowId, int position)
{
    const int fromIndex = windowIndex(windowId);
    if (fromIndex < 0) {
        return {};
    }
    const int clampedPos = std::clamp(position, 0, static_cast<int>(m_order.size()) - 1);
    return moveWindow(fromIndex, clampedPos);
}

TilingStateStore::OrderMutationResult TilingStateStore::moveToTiledPosition(const QString& windowId, int tiledPosition)
{
    int rawTarget = -1;
    int tiledIdx = 0;
    for (size_t i = 0; i < m_order.size(); ++i) {
        if ((m_flags[m_order[i]] & FlagFloating) != 0) {
            continue;
        }
        if (tiledIdx == tiledPosition) {
            rawTarget = static_cast<int>(i);
            break;
        }
        ++tiledIdx;
    }

    if (rawTarget < 0) {
        rawTarget = std::max(0, static_cast<int>(m_order.size()) - 1);
    }

    const int fromIndex = windowIndex(windowId);
    if (fromIndex < 0) {
        return {};
    }
    return moveWindow(fromIndex, rawTarget);
}

TilingStateStore::OrderMutationResult TilingStateStore::rotateWindows(bool clockwise)
{
    OrderMutationResult result;
    if (m_tiledCount < 2) {
        return result;
    }

    // Rotate tiled entries in m_order in place while leaving floating slots pinned.
    if (clockwise) {
        // [A, B, C] -> [C, A, B]
        size_t prevTiledPos = m_order.size();
        uint32_t savedLastSlot = 0;
        for (size_t i = m_order.size(); i > 0; --i) {
            const size_t pos = i - 1;
            const uint32_t slot = m_order[pos];
            if ((m_flags[slot] & FlagFloating) != 0) {
                continue;
            }
            if (prevTiledPos == m_order.size()) {
                savedLastSlot = slot;
            } else {
                m_order[prevTiledPos] = slot;
                m_orderPos[slot] = static_cast<int32_t>(prevTiledPos);
            }
            prevTiledPos = pos;
        }
        if (prevTiledPos < m_order.size()) {
            m_order[prevTiledPos] = savedLastSlot;
            m_orderPos[savedLastSlot] = static_cast<int32_t>(prevTiledPos);
        }
    } else {
        // [A, B, C] -> [B, C, A]
        size_t prevTiledPos = m_order.size();
        uint32_t savedFirstSlot = 0;
        for (size_t pos = 0; pos < m_order.size(); ++pos) {
            const uint32_t slot = m_order[pos];
            if ((m_flags[slot] & FlagFloating) != 0) {
                continue;
            }
            if (prevTiledPos == m_order.size()) {
                savedFirstSlot = slot;
            } else {
                m_order[prevTiledPos] = slot;
                m_orderPos[slot] = static_cast<int32_t>(prevTiledPos);
            }
            prevTiledPos = pos;
        }
        if (prevTiledPos < m_order.size()) {
            m_order[prevTiledPos] = savedFirstSlot;
            m_orderPos[savedFirstSlot] = static_cast<int32_t>(prevTiledPos);
        }
    }

    const RebuildResult rb = rebuildSplitTree();
    result.ok = true;
    result.changed = true;
    result.truncated = rb.truncated;
    result.focusCleared = rb.focusCleared;
    return result;
}

// =============================================================================
// Floating
// =============================================================================

TilingStateStore::FloatResult TilingStateStore::setFloating(const QString& windowId, bool floating)
{
    FloatResult result;
    const int32_t slot = findSlot(windowId);
    if (slot < 0) {
        return result;
    }

    const auto uSlot = static_cast<uint32_t>(slot);
    const bool wasFloating = (m_flags[uSlot] & FlagFloating) != 0;
    if (wasFloating == floating) {
        return result;
    }

    if (floating) {
        m_flags[uSlot] |= FlagFloating;
        ++m_floatingCount;
        if (m_tiledCount > 0) {
            --m_tiledCount;
        }
        syncTreeRemove(windowId);
    } else {
        m_flags[uSlot] &= static_cast<uint8_t>(~(FlagFloating | FlagEngineFloat));
        if (m_floatingCount > 0) {
            --m_floatingCount;
        }
        ++m_tiledCount;
        const RebuildResult rb = rebuildSplitTree();
        result.truncated = rb.truncated;
        result.focusCleared = rb.focusCleared;
    }

    const TiledWindowHandle handle = handleForSlot(uSlot);
    if (m_focusedHandle == handle && isValidHandle(handle)) {
        if (floating) {
            m_lastTiledFocusHandle = {};
            m_lastFloatingFocusHandle = handle;
        } else {
            m_lastFloatingFocusHandle = {};
            m_lastTiledFocusHandle = handle;
        }
    }

    result.changed = true;
    return result;
}

void TilingStateStore::markEngineFloat(const QString& windowId)
{
    const int32_t slot = findSlot(windowId);
    if (slot >= 0 && (m_flags[static_cast<size_t>(slot)] & FlagFloating) != 0) {
        m_flags[static_cast<size_t>(slot)] |= FlagEngineFloat;
    }
}

void TilingStateStore::markUserFloat(const QString& windowId)
{
    if (const int32_t slot = findSlot(windowId); slot >= 0) {
        m_flags[static_cast<size_t>(slot)] &= static_cast<uint8_t>(~FlagEngineFloat);
    }
}

bool TilingStateStore::isEngineFloat(const QString& windowId) const noexcept
{
    const int32_t slot = findSlot(windowId);
    return slot >= 0 && (m_flags[static_cast<size_t>(slot)] & FlagEngineFloat) != 0;
}

// =============================================================================
// Master count & split ratio
// =============================================================================

int TilingStateStore::masterCount() const noexcept
{
    return m_masterCount;
}

bool TilingStateStore::setMasterCount(int count)
{
    count = clampMasterCount(count);
    if (m_masterCount == count) {
        return false;
    }
    m_masterCount = count;
    return true;
}

qreal TilingStateStore::splitRatio() const noexcept
{
    return m_splitRatio;
}

bool TilingStateStore::setSplitRatio(qreal ratio)
{
    ratio = clampSplitRatio(ratio);
    if (qFuzzyCompare(1.0 + m_splitRatio, 1.0 + ratio)) {
        return false;
    }
    m_splitRatio = ratio;
    return true;
}

// =============================================================================
// Focus tracking
// =============================================================================

QString TilingStateStore::focusedWindow() const
{
    return windowId(m_focusedHandle);
}

bool TilingStateStore::setFocusedWindow(const QString& windowId)
{
    if (windowId.isEmpty()) {
        if (!m_focusedHandle.isValid()) {
            return false;
        }
        m_focusedHandle = {};
        return true;
    }

    const int32_t slot = findSlot(windowId);
    if (slot < 0) {
        return false;
    }

    const auto uSlot = static_cast<uint32_t>(slot);
    const TiledWindowHandle handle = handleForSlot(uSlot);

    if ((m_flags[uSlot] & FlagFloating) != 0) {
        m_lastFloatingFocusHandle = handle;
    } else {
        m_lastTiledFocusHandle = handle;
    }

    if (m_focusedHandle == handle) {
        return false;
    }
    m_focusedHandle = handle;
    return true;
}

int TilingStateStore::focusedTiledIndex() const noexcept
{
    if (!m_focusedHandle.isValid() || floatingHasFocus()) {
        return -1;
    }
    return tiledWindowIndex(m_focusedHandle);
}

QString TilingStateStore::lastTiledFocus() const
{
    return windowId(m_lastTiledFocusHandle);
}

QString TilingStateStore::lastFloatingFocus() const
{
    return windowId(m_lastFloatingFocusHandle);
}

bool TilingStateStore::floatingHasFocus() const noexcept
{
    return isFloating(m_focusedHandle);
}

// =============================================================================
// Calculated zones
// =============================================================================

void TilingStateStore::setCalculatedZones(const QVector<QRect>& zones)
{
    m_calculatedZones = zones;
}

const QVector<QRect>& TilingStateStore::calculatedZones() const noexcept
{
    return m_calculatedZones;
}

// =============================================================================
// Split tree & portrait
// =============================================================================

SplitTree* TilingStateStore::splitTree() const noexcept
{
    return m_splitTree.get();
}

void TilingStateStore::setSplitTree(std::unique_ptr<SplitTree> tree)
{
    m_splitTree = std::move(tree);
    if (m_splitTree) {
        m_splitTree->setRootSplitHorizontal(m_screenPortrait);
    }
}

void TilingStateStore::clearSplitTree()
{
    m_splitTree.reset();
}

std::unique_ptr<SplitTree> TilingStateStore::takeSplitTree()
{
    return std::move(m_splitTree);
}

TilingStateStore::RebuildResult TilingStateStore::rebuildSplitTree()
{
    RebuildResult result;
    if (!m_splitTree) {
        return result;
    }

    alignas(std::max_align_t) std::array<std::byte, 2048> scratch;
    std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
    std::pmr::vector<const QString*> tiledPtrs(&arena);
    tiledPtrs.reserve(static_cast<size_t>(m_tiledCount));
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) == 0) {
            tiledPtrs.push_back(&m_windowIds[slot]);
        }
    }

    const bool fullyRebuilt = m_splitTree->rebuildFromOrderSpan(
        std::span<const QString* const>(tiledPtrs.data(), tiledPtrs.size()), m_splitRatio);
    if (!fullyRebuilt) {
        // rebuildFromOrder kept the first MaxRuntimeTreeDepth unique tiled windows.
        // Drop any tiled slots past that cap in place so TilingStateStore stays aligned with SplitTree.
        int keptTiled = 0;
        size_t writePos = 0;
        for (size_t readPos = 0; readPos < m_order.size(); ++readPos) {
            const uint32_t slot = m_order[readPos];
            const bool floating = (m_flags[slot] & FlagFloating) != 0;
            if (floating || keptTiled < MaxRuntimeTreeDepth) {
                if (!floating) {
                    ++keptTiled;
                }
                m_order[writePos] = slot;
                m_orderPos[slot] = static_cast<int32_t>(writePos);
                ++writePos;
            } else {
                const TiledWindowHandle dropped = handleForSlot(slot);
                if (m_focusedHandle == dropped) {
                    m_focusedHandle = {};
                    result.focusCleared = true;
                }
                if (m_lastTiledFocusHandle == dropped) {
                    m_lastTiledFocusHandle = {};
                }
                if (m_lastFloatingFocusHandle == dropped) {
                    m_lastFloatingFocusHandle = {};
                }
                freeSlot(slot);
                result.truncated = true;
            }
        }
        m_order.resize(writePos);
        m_tiledCount = keptTiled;
    }
    return result;
}

bool TilingStateStore::screenPortrait() const noexcept
{
    return m_screenPortrait;
}

void TilingStateStore::setScreenPortrait(bool portrait)
{
    m_screenPortrait = portrait;
    if (m_splitTree) {
        m_splitTree->setRootSplitHorizontal(portrait);
    }
}

// =============================================================================
// Script state
// =============================================================================

const QJsonObject& TilingStateStore::scriptState() const noexcept
{
    return m_scriptState;
}

void TilingStateStore::setScriptState(const QJsonObject& state)
{
    m_scriptState = state;
}

// =============================================================================
// Reset
// =============================================================================

TilingStateStore::ClearResult TilingStateStore::clear()
{
    ClearResult result;
    const bool hadWindows = !m_order.empty();
    const bool hadFocused = m_focusedHandle.isValid();
    const int oldMasterCount = m_masterCount;
    const qreal oldSplitRatio = m_splitRatio;

    if (!hadWindows && !hadFocused && m_calculatedZones.isEmpty() && oldMasterCount == DefaultMasterCount
        && qFuzzyCompare(1.0 + oldSplitRatio, 1.0 + DefaultSplitRatio) && !m_splitTree && m_scriptState.isEmpty()
        && !m_lastTiledFocusHandle.isValid() && !m_lastFloatingFocusHandle.isValid()) {
        return result;
    }

    clearSlotsKeepCapacity();
    m_focusedHandle = {};
    m_lastTiledFocusHandle = {};
    m_lastFloatingFocusHandle = {};
    m_calculatedZones.clear();
    m_masterCount = DefaultMasterCount;
    m_splitRatio = DefaultSplitRatio;
    m_splitTree.reset();
    m_scriptState = QJsonObject{};

    result.changed = true;
    result.hadWindows = hadWindows;
    result.hadFocused = hadFocused;
    result.masterCountChanged = (oldMasterCount != DefaultMasterCount);
    result.splitRatioChanged = !qFuzzyCompare(1.0 + oldSplitRatio, 1.0 + DefaultSplitRatio);
    return result;
}

// =============================================================================
// Clamping helpers
// =============================================================================

int TilingStateStore::clampMasterCount(int value) noexcept
{
    return std::clamp(value, MinMasterCount, MaxMasterCount);
}

qreal TilingStateStore::clampSplitRatio(qreal value) noexcept
{
    return std::clamp(value, MinSplitRatio, MaxSplitRatio);
}

// =============================================================================
// Tree synchronization helpers
// =============================================================================

void TilingStateStore::syncTreeInsert(const QString& windowId, int position)
{
    if (!m_splitTree) {
        return;
    }
    if (position < 0) {
        m_splitTree->insertAtEnd(windowId, m_splitRatio);
        return;
    }

    int tiledPos = 0;
    const size_t limit = std::min(static_cast<size_t>(position), m_order.size());
    for (size_t i = 0; i < limit; ++i) {
        const uint32_t slot = m_order[i];
        if ((m_flags[slot] & FlagFloating) == 0 && m_windowIds[slot] != windowId) {
            ++tiledPos;
        }
    }
    m_splitTree->insertAtPosition(windowId, tiledPos, m_splitRatio);
}

void TilingStateStore::syncTreeRemove(const QString& windowId)
{
    if (!m_splitTree) {
        return;
    }
    m_splitTree->remove(windowId);
}

void TilingStateStore::syncTreeSwap(const QString& idA, const QString& idB)
{
    if (!m_splitTree) {
        return;
    }
    m_splitTree->swap(idA, idB);
}

void TilingStateStore::syncTreeLazyCreate()
{
    if (m_splitTree || m_tiledCount < 2) {
        return;
    }
    auto tree = std::make_unique<SplitTree>();
    tree->setRootSplitHorizontal(m_screenPortrait);
    tree->reserveNodes(m_tiledCount);
    for (uint32_t slot : m_order) {
        if ((m_flags[slot] & FlagFloating) == 0) {
            tree->insertAtEnd(m_windowIds[slot], m_splitRatio);
        }
    }
    m_splitTree = std::move(tree);
}

} // namespace PhosphorTiles
