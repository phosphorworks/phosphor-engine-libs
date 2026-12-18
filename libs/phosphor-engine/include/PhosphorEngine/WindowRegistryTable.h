// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/IWindowRegistry.h>
#include <PhosphorEngine/WindowMetadata.h>
#include "phosphorengine_export.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory_resource>
#include <optional>
#include <vector>

namespace PhosphorEngine {

/**
 * @brief Generational handle referencing a window entry in a WindowRegistryTable.
 *
 * Combines a 32-bit slot index with a 32-bit generation counter. Removing a
 * window or clearing the table increments the slot generation so stale handles
 * fail safely without reading recycled entries.
 */
struct PHOSPHORENGINE_EXPORT WindowHandle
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

    constexpr bool operator==(const WindowHandle&) const noexcept = default;
};

/**
 * @brief QObject-free, data-oriented window metadata and canonical-ID table.
 *
 * Stores packed boolean state bitmasks, virtual desktop numbers, app IDs, and
 * canonical mappings in dense Structure-of-Arrays (SoA) columns. Cold
 * WindowMetadata structs live in a separate parallel array. Hot queries probe
 * contiguous open-addressed QStringView indices without allocating temporary
 * QString slices.
 *
 * Non-copyable, movable, not thread-safe.
 */
class PHOSPHORENGINE_EXPORT WindowRegistryTable
{
public:
    enum class UpsertStatus : uint8_t {
        Rejected,
        Inserted,
        Updated,
        Unchanged,
    };

    WindowRegistryTable();
    ~WindowRegistryTable();

    WindowRegistryTable(const WindowRegistryTable&) = delete;
    WindowRegistryTable& operator=(const WindowRegistryTable&) = delete;
    WindowRegistryTable(WindowRegistryTable&& other) noexcept;
    WindowRegistryTable& operator=(WindowRegistryTable&& other) noexcept;

    /// Pre-reserve dense arrays, slot-map storage, and open-addressed hash indices.
    void reserve(int expectedWindows);

    /// Remove all metadata records and canonical mappings while retaining capacities.
    void clear() noexcept;

    /// Number of live metadata records.
    int recordCount() const noexcept;

    /// Number of live canonical-ID entries.
    int canonicalCount() const noexcept;

    /// True when the table has no metadata records.
    bool isEmpty() const noexcept;

    // ── Record mutations ──

    /// Insert or update a window metadata record. Writes the previous metadata into
    /// @p outOldMetadata when returning UpsertStatus::Updated.
    UpsertStatus upsert(const QString& instanceId, const WindowMetadata& metadata,
                        WindowMetadata* outOldMetadata = nullptr);

    /// Remove only the metadata record for @p instanceId (leaving any canonical entry intact).
    bool removeRecord(QStringView instanceId) noexcept;

    /// Remove a live metadata record by handle.
    bool removeRecord(WindowHandle handle) noexcept;

    /// Update desktop fields on an existing record in place. Returns true when the record changed.
    bool updateDesktops(WindowHandle handle, int virtualDesktop, const QList<int>& virtualDesktops,
                        WindowMetadata* outOldMetadata = nullptr, WindowMetadata* outNewMetadata = nullptr);

    // ── Canonical-ID mutations & queries ──

    /// Freeze @p rawWindowId as the canonical ID for its instance if not already stored.
    QString canonicalizeWindowId(const QString& rawWindowId);

    /// Look up the frozen canonical ID for @p rawWindowId without allocating on composite IDs.
    QString canonicalizeForLookup(const QString& rawWindowId) const;

    /// Return the stored canonical ID for @p instanceId, or an empty string if absent.
    QString canonicalValue(QStringView instanceId) const;

    /// True if @p instanceId has a stored canonical mapping.
    bool hasCanonical(QStringView instanceId) const noexcept;

    /// Explicitly set the canonical mapping for @p instanceId.
    void setCanonical(const QString& instanceId, const QString& canonicalId);

    /// Remove the canonical mapping for @p instanceId. Returns true if removed.
    bool removeCanonical(QStringView instanceId) noexcept;

    // ── Handle & hot SoA queries ──

    bool isValidHandle(WindowHandle handle) const noexcept;
    WindowHandle handleForInstance(QStringView instanceId) const noexcept;
    WindowHandle handleForWindowId(QStringView windowId) const noexcept;
    WindowHandle handleAt(int denseIndex) const noexcept;

    bool contains(QStringView instanceId) const noexcept;
    QString appIdFor(QStringView instanceId) const;
    QString appId(WindowHandle handle) const;
    QString instanceId(WindowHandle handle) const;
    int virtualDesktop(WindowHandle handle) const noexcept;

    std::optional<bool> minimizedState(WindowHandle handle) const noexcept;
    std::optional<bool> minimizedState(QStringView windowId) const noexcept;
    std::optional<bool> fillsOutputState(WindowHandle handle) const noexcept;
    std::optional<bool> fillsOutputState(QStringView windowId) const noexcept;
    bool isTransientOrFullscreen(WindowHandle handle) const noexcept;
    bool isTransientOrFullscreen(QStringView windowId) const noexcept;

    std::optional<WindowDesktopContext> desktopContext(WindowHandle handle) const;
    std::optional<WindowDesktopContext> desktopContext(QStringView windowId) const;
    std::optional<WindowMetadata> metadata(WindowHandle handle) const;
    std::optional<WindowMetadata> metadata(QStringView instanceId) const;

    /// Return instance IDs under @p appId ordered most-recently-indexed first.
    QStringList instancesWithAppId(QStringView appId) const;

    /// Collect live handles under @p appId into @p out ordered most-recently-indexed first.
    /// Uses a 64-entry stack sort buffer. Apps with more than 64 live windows fall back to heap sorting.
    void collectHandlesWithAppId(QStringView appId, std::pmr::vector<WindowHandle>& out) const;

    /// All recorded instance IDs, unordered.
    QStringList instanceIds() const;

    /// Union of all recorded instance IDs and canonical-only instance IDs.
    void collectAllTrackedInstanceIds(std::pmr::vector<QString>& out) const;

private:
    struct IndexBucket
    {
        uint64_t hash = 0;
        uint32_t value = std::numeric_limits<uint32_t>::max();
    };

    // Packed bitmasks for the 19 std::optional<bool> fields of WindowMetadata.
    static constexpr uint32_t FlagMinimized = 1U << 0;
    static constexpr uint32_t FlagDemandingAttention = 1U << 1;
    static constexpr uint32_t FlagFullscreen = 1U << 2;
    static constexpr uint32_t FlagSticky = 1U << 3;
    static constexpr uint32_t FlagMaximized = 1U << 4;
    static constexpr uint32_t FlagFocused = 1U << 5;
    static constexpr uint32_t FlagTransient = 1U << 6;
    static constexpr uint32_t FlagNotification = 1U << 7;
    static constexpr uint32_t FlagKeepAbove = 1U << 8;
    static constexpr uint32_t FlagKeepBelow = 1U << 9;
    static constexpr uint32_t FlagSkipTaskbar = 1U << 10;
    static constexpr uint32_t FlagSkipPager = 1U << 11;
    static constexpr uint32_t FlagSkipSwitcher = 1U << 12;
    static constexpr uint32_t FlagModal = 1U << 13;
    static constexpr uint32_t FlagHasDecoration = 1U << 14;
    static constexpr uint32_t FlagResizable = 1U << 15;
    static constexpr uint32_t FlagMovable = 1U << 16;
    static constexpr uint32_t FlagMaximizable = 1U << 17;
    static constexpr uint32_t FlagAxisMaximized = 1U << 18;

    // ── Hot dense SoA columns (0 .. recordCount - 1) ──
    std::vector<uint32_t> m_flagPresentMask;
    std::vector<uint32_t> m_flagValueMask;
    std::vector<int32_t> m_virtualDesktop;
    std::vector<uint32_t> m_denseToSlot;
    std::vector<uint64_t> m_appIdHashes;
    std::vector<uint64_t> m_appIndexSeq;
    std::vector<QString> m_instanceIds;
    std::vector<QString> m_appIds;
    std::vector<QString> m_activities;
    std::vector<QList<int>> m_virtualDesktops;
    std::vector<QStringList> m_activitiesLists;

    // ── Cold dense column (0 .. recordCount - 1) ──
    std::vector<WindowMetadata> m_coldMetadata;

    // ── Generational slot map ──
    std::vector<int32_t> m_slotToDense;
    std::vector<uint32_t> m_generations;
    std::vector<uint32_t> m_freeSlots;

    // ── Open-addressed record lookup index (QStringView instanceId -> dense index) ──
    std::vector<IndexBucket> m_recordBuckets;
    std::size_t m_recordBucketCount = 0;

    // ── Flat canonical-ID table (QStringView instanceId -> canonical rawWindowId) ──
    std::vector<QString> m_canonicalKeys;
    std::vector<QString> m_canonicalValues;
    std::vector<IndexBucket> m_canonicalBuckets;
    std::size_t m_canonicalBucketCount = 0;

    uint64_t m_nextAppIndexSeq = 1;

    int32_t resolveHandleToDense(WindowHandle handle) const noexcept;
    WindowHandle handleForDense(std::size_t denseIdx) const noexcept;
    uint32_t findRecordDense(QStringView instanceId) const noexcept;
    uint32_t findCanonicalDense(QStringView instanceId) const noexcept;
    void removeRecordDense(std::size_t denseIdx) noexcept;
    void ensureRecordCapacityForAdd();
    void ensureCanonicalCapacityForAdd();
    void writeHotColumns(std::size_t denseIdx, const WindowMetadata& metadata, bool appIdChanged) noexcept;
};

} // namespace PhosphorEngine
