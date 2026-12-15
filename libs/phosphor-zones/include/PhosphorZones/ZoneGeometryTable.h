// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorzones_export.h"

#include <QPointF>
#include <QRectF>
#include <QUuid>
#include <QVector>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory_resource>
#include <span>
#include <vector>

namespace PhosphorZones {

class Zone;

/**
 * @brief Generational handle referencing a zone entry in a ZoneGeometryTable.
 *
 * Combines a 32-bit slot index with a 32-bit generation counter. Removing a
 * zone or clearing the table increments the slot generation so stale handles
 * fail safely without reading recycled entries.
 */
struct PHOSPHORZONES_EXPORT ZoneHandle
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

    constexpr bool operator==(const ZoneHandle&) const noexcept = default;
};

/**
 * @brief Result of a spatial zone hit query on a ZoneGeometryTable.
 */
struct PHOSPHORZONES_EXPORT ZoneHit
{
    ZoneHandle primary;
    QRectF snapGeometry;
    qreal distance = 0.0;
    bool isMultiZone = false;
    bool containsCursor = false;

    constexpr bool isValid() const noexcept
    {
        return primary.isValid();
    }
};

/**
 * @brief QObject-free, data-oriented spatial geometry table for zones.
 *
 * Stores zone bounds, precomputed centers, inverse half-extents, and areas in
 * dense Structure-of-Arrays (SoA) columns. Each entry stays in layout order
 * and is addressed by a generational @ref ZoneHandle. Cold fields (UUIDs, exact
 * QRectF values, and optional Zone pointers) live in separate parallel arrays.
 * Pointer-motion hit testing streams contiguous hot columns without chasing
 * QObject pointers.
 *
 * Non-copyable, movable, not thread-safe.
 */
class PHOSPHORZONES_EXPORT ZoneGeometryTable
{
public:
    ZoneGeometryTable();
    ~ZoneGeometryTable();

    ZoneGeometryTable(const ZoneGeometryTable&) = delete;
    ZoneGeometryTable& operator=(const ZoneGeometryTable&) = delete;
    ZoneGeometryTable(ZoneGeometryTable&& other) noexcept;
    ZoneGeometryTable& operator=(ZoneGeometryTable&& other) noexcept;

    /// Pre-reserve dense and slot-map storage for up to @p expectedZones entries.
    void reserve(int expectedZones);

    /// Remove all zones, incrementing generations of live slots while keeping vector capacities.
    void clear() noexcept;

    /// Number of live zones in the table.
    int count() const noexcept;

    /// True if the table holds no zones.
    bool isEmpty() const noexcept;

    // ── Mutations ──

    /// Append a zone entry and return its generational handle.
    ZoneHandle addZone(const QRectF& geometry, int zoneNumber, const QUuid& id = {}, Zone* zonePtr = nullptr);

    /// Remove the zone referenced by @p handle. Returns true if it was live.
    bool removeZone(ZoneHandle handle) noexcept;

    /// Update the geometry of a live zone entry. Returns true if updated.
    bool updateGeometry(ZoneHandle handle, const QRectF& geometry) noexcept;

    /// Update the zone number of a live zone entry. Returns true if updated.
    bool updateZoneNumber(ZoneHandle handle, int zoneNumber) noexcept;

    /// Move the dense entry at @p fromIndex to @p toIndex while preserving handles.
    bool moveZone(int fromIndex, int toIndex) noexcept;

    /// Rebuild the dense table in place from a layout's QObject zone list, reusing capacity.
    void syncFromZones(const QVector<Zone*>& zones);

    // ── Handle & property queries ──

    bool isValidHandle(ZoneHandle handle) const noexcept;
    ZoneHandle handleAt(int denseIndex) const noexcept;
    int denseIndex(ZoneHandle handle) const noexcept;
    QRectF geometry(ZoneHandle handle) const noexcept;
    int zoneNumber(ZoneHandle handle) const noexcept;
    QUuid id(ZoneHandle handle) const noexcept;
    Zone* zonePtr(ZoneHandle handle) const noexcept;

    ZoneHandle findById(const QUuid& id) const noexcept;
    ZoneHandle findByNumber(int zoneNumber) const noexcept;
    ZoneHandle findByZonePtr(const Zone* zonePtr) const noexcept;
    Zone* zonePtrById(const QUuid& id) const noexcept;
    Zone* zonePtrByNumber(int zoneNumber) const noexcept;

    // ── Single-pass spatial queries ──

    /// Single-pass zone detection (normalized center-distance overlap resolution, else nearest).
    ZoneHit detectZone(const QPointF& cursorPos) const noexcept;

    /// Single-pass multi-zone detection matching ZoneDetector::detectMultiZone semantics.
    ZoneHit detectMultiZone(const QPointF& cursorPos, qreal adjacentThreshold,
                            std::pmr::vector<ZoneHandle>& outOverlapping,
                            std::pmr::vector<ZoneHandle>& outAdjacent) const;

    /// Smallest-area zone containing @p point, or invalid handle if none.
    ZoneHandle zoneAtPoint(const QPointF& point) const noexcept;

    /// Nearest zone to @p point (optional @p maxDistance cap when >= 0).
    ZoneHandle nearestZone(const QPointF& point, qreal maxDistance = -1.0) const noexcept;

    /// Collect all zones whose geometry intersects @p rect, in layout order.
    void zonesInRect(const QRectF& rect, std::pmr::vector<ZoneHandle>& out) const;

    /// Collect all zones within @p threshold distance of @p point, in layout order.
    void adjacentZones(const QPointF& point, qreal threshold, std::pmr::vector<ZoneHandle>& out) const;

    /// Iteratively expand @p seedHandles (and optional @p extraSeedBounds) to include all zones
    /// whose intersection covers more than half of the zone's area. Output is in layout order.
    /// Uses a 256-zone stack flag buffer. Tables with more than 256 zones fall back to a heap buffer.
    void expandByIntersection(std::span<const ZoneHandle> seedHandles, const QRectF& extraSeedBounds,
                              std::pmr::vector<ZoneHandle>& out) const;

private:
    static constexpr uint8_t FlagNonEmpty = 1U << 0;
    static constexpr uint8_t FlagHasPositiveDims = 1U << 1;

    // ── Hot dense SoA geometry columns (layout order, 0 .. count - 1) ──
    std::vector<double> m_left;
    std::vector<double> m_top;
    std::vector<double> m_right;
    std::vector<double> m_bottom;
    std::vector<double> m_centerX;
    std::vector<double> m_centerY;
    std::vector<double> m_invHalfW;
    std::vector<double> m_invHalfH;
    std::vector<double> m_area;
    std::vector<int32_t> m_zoneNumbers;
    std::vector<uint8_t> m_flags;
    std::vector<uint32_t> m_denseToSlot;

    // ── Generational slot map (handle index -> dense index) ──
    std::vector<int32_t> m_slotToDense;
    std::vector<uint32_t> m_generations;
    std::vector<uint32_t> m_freeSlots;

    // ── Cold dense columns (layout order, 0 .. count - 1) ──
    std::vector<QUuid> m_ids;
    std::vector<QRectF> m_geometries;
    std::vector<Zone*> m_zonePtrs;

    int32_t resolveHandleToDense(ZoneHandle handle) const noexcept;
    ZoneHandle handleForDense(std::size_t denseIdx) const noexcept;
    void ensureCapacityForAdd(std::size_t extraEntries);
    void writeGeometryAt(std::size_t denseIdx, const QRectF& geometry) noexcept;
};

} // namespace PhosphorZones
