// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "AutotileConstants.h"
#include "SplitTree.h"
#include "phosphortiles_export.h"

#include <QJsonObject>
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
 * @brief Generational handle referencing a tracked window in a TilingStateStore.
 *
 * Combines a 32-bit slot index with a 32-bit generation counter. When a window
 * is removed or the store is cleared, its slot generation increments so stale
 * handles fail safely without reading recycled entries.
 */
struct PHOSPHORTILES_EXPORT TiledWindowHandle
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

    constexpr bool operator==(const TiledWindowHandle&) const noexcept = default;
};

/**
 * @brief QObject-free, data-oriented backing store for per-screen tiling state.
 *
 * Stores tracked windows in a generational slot map with Structure-of-Arrays
 * (SoA) hot/cold separation:
 * - Hot columns: precomputed window-ID hashes, per-slot bit flags (alive and
 *   floating), reverse order positions, generations, and a dense 32-bit order
 *   vector. Queries such as tiledWindowCount(), floatingHasFocus(), and
 *   handle-based lookups avoid hashing and QString comparisons.
 * - Cold columns: window ID strings, calculated zones, persistent SplitTree,
 *   and opaque script-state JSON.
 *
 * TilingState wraps this store as a thin QObject and IPlacementState adapter.
 * Non-copyable, movable, not thread-safe.
 */
class PHOSPHORTILES_EXPORT TilingStateStore
{
public:
    struct RemoveResult
    {
        bool removed = false;
        bool wasFloating = false;
        bool focusCleared = false;
    };

    struct RebuildResult
    {
        bool truncated = false;
        bool focusCleared = false;
    };

    struct OrderMutationResult
    {
        bool ok = false;
        bool changed = false;
        bool truncated = false;
        bool focusCleared = false;
    };

    struct ClearResult
    {
        bool changed = false;
        bool hadWindows = false;
        bool hadFocused = false;
        bool masterCountChanged = false;
        bool splitRatioChanged = false;
    };

    explicit TilingStateStore(const QString& screenId = {});
    ~TilingStateStore();

    TilingStateStore(const TilingStateStore&) = delete;
    TilingStateStore& operator=(const TilingStateStore&) = delete;

    /// A store with the same windows, order, floats, focus, zones and split tree.
    TilingStateStore clone() const;
    TilingStateStore(TilingStateStore&& other) noexcept;
    TilingStateStore& operator=(TilingStateStore&& other) noexcept;

    /// Pre-reserve slot, order, and optional split-tree capacity for steady-state zero-allocation churn.
    void reserve(int expectedWindows);

    // ── Screen identity ──
    const QString& screenId() const noexcept;
    bool setScreenId(const QString& screenId);

    // ── Generational handle queries ──
    bool isValidHandle(TiledWindowHandle handle) const noexcept;
    TiledWindowHandle findHandle(const QString& windowId) const noexcept;
    bool isFloating(TiledWindowHandle handle) const noexcept;
    int windowIndex(TiledWindowHandle handle) const noexcept;
    int tiledWindowIndex(TiledWindowHandle handle) const noexcept;
    QString windowId(TiledWindowHandle handle) const;
    const QString& windowIdRef(TiledWindowHandle handle) const noexcept;

    TiledWindowHandle focusedHandle() const noexcept;
    TiledWindowHandle lastTiledFocusHandle() const noexcept;
    TiledWindowHandle lastFloatingFocusHandle() const noexcept;

    /// Dense ordered slice of live slot indices (for zero-copy iteration).
    std::span<const uint32_t> orderSlots() const noexcept;
    TiledWindowHandle handleAtOrderPosition(int orderIndex) const noexcept;
    bool isSlotFloating(uint32_t slot) const noexcept;
    const QString& slotWindowId(uint32_t slot) const noexcept;

    /// Collect live tiled or floating handles into a caller-owned PMR buffer.
    void collectTiledHandles(std::pmr::vector<TiledWindowHandle>& out) const;
    void collectFloatingHandles(std::pmr::vector<TiledWindowHandle>& out) const;

    // ── Window order & counts ──
    int windowCount() const noexcept;
    int tiledWindowCount() const noexcept;
    int floatingWindowCount() const noexcept;
    QStringList windowOrder() const;
    QStringList tiledWindows() const;
    QStringList floatingWindows() const;
    QStringList masterWindows() const;
    QStringList stackWindows() const;

    int windowIndex(const QString& windowId) const noexcept;
    bool containsWindow(const QString& windowId) const noexcept;
    int tiledWindowIndex(const QString& windowId) const noexcept;
    bool isMaster(const QString& windowId) const noexcept;
    bool isFloating(const QString& windowId) const noexcept;

    // ── Window mutations ──
    bool addWindow(const QString& windowId, int position = -1);
    RemoveResult removeWindow(const QString& windowId);
    OrderMutationResult moveWindow(int fromIndex, int toIndex);
    OrderMutationResult swapWindows(int index1, int index2);
    OrderMutationResult swapWindowsById(const QString& windowId1, const QString& windowId2);
    OrderMutationResult promoteToMaster(const QString& windowId);
    bool insertAfterFocused(const QString& windowId);
    OrderMutationResult moveToPosition(const QString& windowId, int position);
    OrderMutationResult moveToTiledPosition(const QString& windowId, int tiledPosition);
    OrderMutationResult rotateWindows(bool clockwise = true);

    // ── Floating ──
    struct FloatResult
    {
        bool changed = false;
        bool truncated = false;
        bool focusCleared = false;
    };
    FloatResult setFloating(const QString& windowId, bool floating);
    void markEngineFloat(const QString& windowId);
    void markUserFloat(const QString& windowId);
    bool isEngineFloat(const QString& windowId) const noexcept;

    // ── Master count & split ratio ──
    int masterCount() const noexcept;
    bool setMasterCount(int count);

    qreal splitRatio() const noexcept;
    bool setSplitRatio(qreal ratio);

    // ── Focus tracking ──
    QString focusedWindow() const;
    bool setFocusedWindow(const QString& windowId);
    int focusedTiledIndex() const noexcept;
    QString lastTiledFocus() const;
    QString lastFloatingFocus() const;
    bool floatingHasFocus() const noexcept;

    // ── Calculated zones ──
    void setCalculatedZones(const QVector<QRect>& zones);
    const QVector<QRect>& calculatedZones() const noexcept;

    // ── Split tree & portrait ──
    SplitTree* splitTree() const noexcept;
    void setSplitTree(std::unique_ptr<SplitTree> tree);
    void clearSplitTree();
    std::unique_ptr<SplitTree> takeSplitTree();
    RebuildResult rebuildSplitTree();

    bool screenPortrait() const noexcept;
    void setScreenPortrait(bool portrait);

    // ── Script state ──
    const QJsonObject& scriptState() const noexcept;
    void setScriptState(const QJsonObject& state);

    // ── Reset ──
    ClearResult clear();

    // ── Clamping helpers ──
    static int clampMasterCount(int value) noexcept;
    static qreal clampSplitRatio(qreal value) noexcept;

private:
    static constexpr uint8_t FlagAlive = 1U << 0;
    static constexpr uint8_t FlagFloating = 1U << 1;
    /// With FlagFloating: the user did not make the float. It ends with the float.
    static constexpr uint8_t FlagEngineFloat = 1U << 2;

    // ── Hot SoA columns ──
    std::vector<size_t> m_idHashes;
    std::vector<uint8_t> m_flags;
    std::vector<int32_t> m_orderPos;
    std::vector<uint32_t> m_generations;
    std::vector<uint32_t> m_freeSlots;
    std::vector<uint32_t> m_order;

    // ── Cold columns ──
    std::vector<QString> m_windowIds;
    QString m_screenId;
    QVector<QRect> m_calculatedZones;
    std::unique_ptr<SplitTree> m_splitTree;
    QJsonObject m_scriptState;

    // ── Hot scalars and handles ──
    int m_tiledCount = 0;
    int m_floatingCount = 0;
    int m_masterCount = AutotileDefaults::DefaultMasterCount;
    qreal m_splitRatio = AutotileDefaults::DefaultSplitRatio;
    bool m_screenPortrait = false;
    TiledWindowHandle m_focusedHandle;
    TiledWindowHandle m_lastTiledFocusHandle;
    TiledWindowHandle m_lastFloatingFocusHandle;

    bool isSlotAlive(uint32_t slot) const noexcept;
    TiledWindowHandle handleForSlot(uint32_t slot) const noexcept;
    int32_t resolveHandle(TiledWindowHandle handle) const noexcept;
    int32_t findSlot(const QString& windowId) const noexcept;
    void ensureSlotCapacity(size_t extraSlots);
    uint32_t allocateSlot(const QString& windowId, size_t idHash, int32_t orderPos) noexcept;
    void freeSlot(uint32_t slot) noexcept;
    void clearSlotsKeepCapacity() noexcept;

    void syncTreeInsert(const QString& windowId, int position);
    void syncTreeRemove(const QString& windowId);
    void syncTreeSwap(const QString& idA, const QString& idB);
    void syncTreeLazyCreate();
};

} // namespace PhosphorTiles
