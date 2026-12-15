// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZones/ZoneGeometryTable.h>
#include <PhosphorZones/Zone.h>
#include "zoneslogging.h"

#include <QtNumeric>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory_resource>

namespace PhosphorZones {

namespace {

constexpr qreal kExpansionOverlapThreshold = 0.5;
constexpr size_t kStackZoneFlagLimit = 256;

} // anonymous namespace

ZoneGeometryTable::ZoneGeometryTable() = default;
ZoneGeometryTable::~ZoneGeometryTable() = default;
ZoneGeometryTable::ZoneGeometryTable(ZoneGeometryTable&& other) noexcept = default;
ZoneGeometryTable& ZoneGeometryTable::operator=(ZoneGeometryTable&& other) noexcept = default;

void ZoneGeometryTable::reserve(int expectedZones)
{
    if (expectedZones <= 0) {
        return;
    }
    const auto cap = static_cast<size_t>(expectedZones);
    if (m_left.capacity() < cap) {
        m_left.reserve(cap);
    }
    if (m_top.capacity() < cap) {
        m_top.reserve(cap);
    }
    if (m_right.capacity() < cap) {
        m_right.reserve(cap);
    }
    if (m_bottom.capacity() < cap) {
        m_bottom.reserve(cap);
    }
    if (m_centerX.capacity() < cap) {
        m_centerX.reserve(cap);
    }
    if (m_centerY.capacity() < cap) {
        m_centerY.reserve(cap);
    }
    if (m_invHalfW.capacity() < cap) {
        m_invHalfW.reserve(cap);
    }
    if (m_invHalfH.capacity() < cap) {
        m_invHalfH.reserve(cap);
    }
    if (m_area.capacity() < cap) {
        m_area.reserve(cap);
    }
    if (m_zoneNumbers.capacity() < cap) {
        m_zoneNumbers.reserve(cap);
    }
    if (m_denseToSlot.capacity() < cap) {
        m_denseToSlot.reserve(cap);
    }
    if (m_ids.capacity() < cap) {
        m_ids.reserve(cap);
    }
    if (m_geometries.capacity() < cap) {
        m_geometries.reserve(cap);
    }
    if (m_zonePtrs.capacity() < cap) {
        m_zonePtrs.reserve(cap);
    }
    if (m_flags.capacity() < cap) {
        m_flags.reserve(cap);
    }
    if (m_slotToDense.capacity() < cap) {
        m_slotToDense.reserve(cap);
    }
    if (m_freeSlots.capacity() < cap) {
        m_freeSlots.reserve(cap);
    }
    if (m_generations.capacity() < cap) {
        m_generations.reserve(cap);
    }
}

void ZoneGeometryTable::clear() noexcept
{
    m_freeSlots.clear();
    for (size_t slot = 0; slot < m_slotToDense.size(); ++slot) {
        if (m_slotToDense[slot] >= 0) {
            uint32_t nextGen = m_generations[slot] + 1U;
            if (nextGen == 0U) {
                nextGen = 1U;
            }
            m_generations[slot] = nextGen;
            m_slotToDense[slot] = -1;
        }
        m_freeSlots.push_back(static_cast<uint32_t>(slot));
    }

    m_left.clear();
    m_top.clear();
    m_right.clear();
    m_bottom.clear();
    m_centerX.clear();
    m_centerY.clear();
    m_invHalfW.clear();
    m_invHalfH.clear();
    m_area.clear();
    m_zoneNumbers.clear();
    m_flags.clear();
    m_denseToSlot.clear();
    m_ids.clear();
    m_geometries.clear();
    m_zonePtrs.clear();
}

int ZoneGeometryTable::count() const noexcept
{
    return static_cast<int>(m_flags.size());
}

bool ZoneGeometryTable::isEmpty() const noexcept
{
    return m_flags.empty();
}

void ZoneGeometryTable::ensureCapacityForAdd(size_t extraEntries)
{
    const size_t neededDense = m_flags.size() + extraEntries;
    const size_t targetDense = (neededDense > m_flags.capacity())
        ? std::max(neededDense, std::max<size_t>(8, m_flags.capacity() * 2))
        : neededDense;

    if (m_left.capacity() < targetDense) {
        m_left.reserve(targetDense);
    }
    if (m_top.capacity() < targetDense) {
        m_top.reserve(targetDense);
    }
    if (m_right.capacity() < targetDense) {
        m_right.reserve(targetDense);
    }
    if (m_bottom.capacity() < targetDense) {
        m_bottom.reserve(targetDense);
    }
    if (m_centerX.capacity() < targetDense) {
        m_centerX.reserve(targetDense);
    }
    if (m_centerY.capacity() < targetDense) {
        m_centerY.reserve(targetDense);
    }
    if (m_invHalfW.capacity() < targetDense) {
        m_invHalfW.reserve(targetDense);
    }
    if (m_invHalfH.capacity() < targetDense) {
        m_invHalfH.reserve(targetDense);
    }
    if (m_area.capacity() < targetDense) {
        m_area.reserve(targetDense);
    }
    if (m_zoneNumbers.capacity() < targetDense) {
        m_zoneNumbers.reserve(targetDense);
    }
    if (m_denseToSlot.capacity() < targetDense) {
        m_denseToSlot.reserve(targetDense);
    }
    if (m_ids.capacity() < targetDense) {
        m_ids.reserve(targetDense);
    }
    if (m_geometries.capacity() < targetDense) {
        m_geometries.reserve(targetDense);
    }
    if (m_zonePtrs.capacity() < targetDense) {
        m_zonePtrs.reserve(targetDense);
    }
    if (m_flags.capacity() < targetDense) {
        m_flags.reserve(targetDense);
    }

    const size_t freeAvail = m_freeSlots.size();
    const size_t growSlots = (extraEntries > freeAvail) ? (extraEntries - freeAvail) : 0;
    const size_t neededSlots = m_generations.size() + growSlots;
    const size_t targetSlots = (neededSlots > m_generations.capacity())
        ? std::max(neededSlots, std::max<size_t>(8, m_generations.capacity() * 2))
        : neededSlots;

    if (m_slotToDense.capacity() < targetSlots) {
        m_slotToDense.reserve(targetSlots);
    }
    if (m_freeSlots.capacity() < targetSlots) {
        m_freeSlots.reserve(targetSlots);
    }
    if (m_generations.capacity() < targetSlots) {
        m_generations.reserve(targetSlots);
    }
}

void ZoneGeometryTable::writeGeometryAt(size_t denseIdx, const QRectF& geometry) noexcept
{
    m_geometries[denseIdx] = geometry;

    const double rawL = geometry.x();
    const double rawW = geometry.width();
    double normL = rawL;
    double normR = rawL;
    if (rawW < 0.0) {
        normL += rawW;
    } else {
        normR += rawW;
    }

    const double rawT = geometry.y();
    const double rawH = geometry.height();
    double normT = rawT;
    double normB = rawT;
    if (rawH < 0.0) {
        normT += rawH;
    } else {
        normB += rawH;
    }

    m_left[denseIdx] = normL;
    m_top[denseIdx] = normT;
    m_right[denseIdx] = normR;
    m_bottom[denseIdx] = normB;

    const double cx = rawL + rawW * 0.5;
    const double cy = rawT + rawH * 0.5;
    m_centerX[denseIdx] = cx;
    m_centerY[denseIdx] = cy;

    const double halfW = rawW * 0.5;
    const double halfH = rawH * 0.5;
    const bool hasPositiveDims = (halfW > 0.0 && halfH > 0.0);
    m_invHalfW[denseIdx] = hasPositiveDims ? (1.0 / halfW) : 0.0;
    m_invHalfH[denseIdx] = hasPositiveDims ? (1.0 / halfH) : 0.0;
    m_area[denseIdx] = rawW * rawH;

    uint8_t flags = 0;
    if (normL != normR && normT != normB) {
        flags |= FlagNonEmpty;
    }
    if (hasPositiveDims) {
        flags |= FlagHasPositiveDims;
    }
    m_flags[denseIdx] = flags;
}

int32_t ZoneGeometryTable::resolveHandleToDense(ZoneHandle handle) const noexcept
{
    if (!handle.isValid()) {
        return -1;
    }
    const size_t slot = handle.index;
    if (slot >= m_generations.size()) {
        return -1;
    }
    if (m_generations[slot] != handle.generation) {
        return -1;
    }
    return m_slotToDense[slot];
}

ZoneHandle ZoneGeometryTable::handleForDense(size_t denseIdx) const noexcept
{
    const uint32_t slot = m_denseToSlot[denseIdx];
    return ZoneHandle{slot, m_generations[slot]};
}

ZoneHandle ZoneGeometryTable::addZone(const QRectF& geometry, int zoneNumber, const QUuid& id, Zone* zonePtr)
{
    ensureCapacityForAdd(1);

    const size_t denseIdx = m_flags.size();
    uint32_t slot = 0;
    if (!m_freeSlots.empty()) {
        slot = m_freeSlots.back();
        m_freeSlots.pop_back();
        m_slotToDense[slot] = static_cast<int32_t>(denseIdx);
    } else {
        slot = static_cast<uint32_t>(m_generations.size());
        m_generations.push_back(1U);
        m_slotToDense.push_back(static_cast<int32_t>(denseIdx));
    }

    m_left.push_back(0.0);
    m_top.push_back(0.0);
    m_right.push_back(0.0);
    m_bottom.push_back(0.0);
    m_centerX.push_back(0.0);
    m_centerY.push_back(0.0);
    m_invHalfW.push_back(0.0);
    m_invHalfH.push_back(0.0);
    m_area.push_back(0.0);
    m_zoneNumbers.push_back(zoneNumber);
    m_flags.push_back(0);
    m_denseToSlot.push_back(slot);
    m_ids.push_back(id);
    m_geometries.push_back(geometry);
    m_zonePtrs.push_back(zonePtr);

    writeGeometryAt(denseIdx, geometry);
    return ZoneHandle{slot, m_generations[slot]};
}

bool ZoneGeometryTable::removeZone(ZoneHandle handle) noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return false;
    }

    const auto dIdx = static_cast<size_t>(dense);
    const uint32_t slot = m_denseToSlot[dIdx];
    const auto erasePos = static_cast<std::ptrdiff_t>(dIdx);

    // Erase preserving layout order of all remaining zones.
    m_left.erase(m_left.begin() + erasePos);
    m_top.erase(m_top.begin() + erasePos);
    m_right.erase(m_right.begin() + erasePos);
    m_bottom.erase(m_bottom.begin() + erasePos);
    m_centerX.erase(m_centerX.begin() + erasePos);
    m_centerY.erase(m_centerY.begin() + erasePos);
    m_invHalfW.erase(m_invHalfW.begin() + erasePos);
    m_invHalfH.erase(m_invHalfH.begin() + erasePos);
    m_area.erase(m_area.begin() + erasePos);
    m_zoneNumbers.erase(m_zoneNumbers.begin() + erasePos);
    m_flags.erase(m_flags.begin() + erasePos);
    m_denseToSlot.erase(m_denseToSlot.begin() + erasePos);
    m_ids.erase(m_ids.begin() + erasePos);
    m_geometries.erase(m_geometries.begin() + erasePos);
    m_zonePtrs.erase(m_zonePtrs.begin() + erasePos);

    for (size_t i = dIdx; i < m_denseToSlot.size(); ++i) {
        m_slotToDense[m_denseToSlot[i]] = static_cast<int32_t>(i);
    }

    m_slotToDense[slot] = -1;
    uint32_t nextGen = m_generations[slot] + 1U;
    if (nextGen == 0U) {
        nextGen = 1U;
    }
    m_generations[slot] = nextGen;
    m_freeSlots.push_back(slot);
    return true;
}

bool ZoneGeometryTable::updateGeometry(ZoneHandle handle, const QRectF& geometry) noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return false;
    }
    writeGeometryAt(static_cast<size_t>(dense), geometry);
    return true;
}

bool ZoneGeometryTable::updateZoneNumber(ZoneHandle handle, int zoneNumber) noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    if (dense < 0) {
        return false;
    }
    m_zoneNumbers[static_cast<size_t>(dense)] = zoneNumber;
    return true;
}

bool ZoneGeometryTable::moveZone(int fromIndex, int toIndex) noexcept
{
    const auto n = static_cast<int>(m_flags.size());
    if (fromIndex < 0 || fromIndex >= n || toIndex < 0 || toIndex >= n) {
        return false;
    }
    if (fromIndex == toIndex) {
        return true;
    }

    auto rotateColumn = [fromIndex, toIndex](auto& vec) {
        if (fromIndex < toIndex) {
            std::rotate(vec.begin() + fromIndex, vec.begin() + fromIndex + 1, vec.begin() + toIndex + 1);
        } else {
            std::rotate(vec.begin() + toIndex, vec.begin() + fromIndex, vec.begin() + fromIndex + 1);
        }
    };

    rotateColumn(m_left);
    rotateColumn(m_top);
    rotateColumn(m_right);
    rotateColumn(m_bottom);
    rotateColumn(m_centerX);
    rotateColumn(m_centerY);
    rotateColumn(m_invHalfW);
    rotateColumn(m_invHalfH);
    rotateColumn(m_area);
    rotateColumn(m_zoneNumbers);
    rotateColumn(m_flags);
    rotateColumn(m_denseToSlot);
    rotateColumn(m_ids);
    rotateColumn(m_geometries);
    rotateColumn(m_zonePtrs);

    const int lo = std::min(fromIndex, toIndex);
    const int hi = std::max(fromIndex, toIndex);
    for (int i = lo; i <= hi; ++i) {
        m_slotToDense[m_denseToSlot[static_cast<size_t>(i)]] = i;
    }
    return true;
}

void ZoneGeometryTable::syncFromZones(const QVector<Zone*>& zones)
{
    // Fast in-place update when the zone pointer and UUID sequence is unchanged.
    bool sameOrder = (static_cast<size_t>(zones.size()) == m_zonePtrs.size());
    if (sameOrder) {
        for (size_t i = 0; i < m_zonePtrs.size(); ++i) {
            const Zone* z = zones[static_cast<qsizetype>(i)];
            if (!z || m_zonePtrs[i] != z || m_ids[i] != z->id()) {
                sameOrder = false;
                break;
            }
        }
    }

    if (sameOrder) {
        for (size_t i = 0; i < m_zonePtrs.size(); ++i) {
            const Zone* z = m_zonePtrs[i];
            m_zoneNumbers[i] = z->zoneNumber();
            writeGeometryAt(i, z->geometry());
        }
        return;
    }

    // Full sync keeping existing capacities. Reserve before clearing so OOM keeps old state.
    int nonNullCount = 0;
    for (const Zone* z : zones) {
        if (z) {
            ++nonNullCount;
        }
    }
    reserve(nonNullCount);
    clear();

    for (Zone* z : zones) {
        if (!z) {
            continue;
        }
        addZone(z->geometry(), z->zoneNumber(), z->id(), z);
    }
}

bool ZoneGeometryTable::isValidHandle(ZoneHandle handle) const noexcept
{
    return resolveHandleToDense(handle) >= 0;
}

ZoneHandle ZoneGeometryTable::handleAt(int denseIndex) const noexcept
{
    if (denseIndex < 0 || static_cast<size_t>(denseIndex) >= m_denseToSlot.size()) {
        return {};
    }
    return handleForDense(static_cast<size_t>(denseIndex));
}

int ZoneGeometryTable::denseIndex(ZoneHandle handle) const noexcept
{
    return resolveHandleToDense(handle);
}

QRectF ZoneGeometryTable::geometry(ZoneHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    return (dense >= 0) ? m_geometries[static_cast<size_t>(dense)] : QRectF{};
}

int ZoneGeometryTable::zoneNumber(ZoneHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    return (dense >= 0) ? m_zoneNumbers[static_cast<size_t>(dense)] : 0;
}

QUuid ZoneGeometryTable::id(ZoneHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    return (dense >= 0) ? m_ids[static_cast<size_t>(dense)] : QUuid{};
}

Zone* ZoneGeometryTable::zonePtr(ZoneHandle handle) const noexcept
{
    const int32_t dense = resolveHandleToDense(handle);
    return (dense >= 0) ? m_zonePtrs[static_cast<size_t>(dense)] : nullptr;
}

ZoneHandle ZoneGeometryTable::findById(const QUuid& id) const noexcept
{
    const size_t n = m_ids.size();
    const QUuid* ids = m_ids.data();
    for (size_t i = 0; i < n; ++i) {
        if (ids[i] == id) {
            return handleForDense(i);
        }
    }
    return {};
}

ZoneHandle ZoneGeometryTable::findByNumber(int zoneNumber) const noexcept
{
    const size_t n = m_zoneNumbers.size();
    const int32_t* nums = m_zoneNumbers.data();
    for (size_t i = 0; i < n; ++i) {
        if (nums[i] == zoneNumber) {
            return handleForDense(i);
        }
    }
    return {};
}

ZoneHandle ZoneGeometryTable::findByZonePtr(const Zone* zonePtr) const noexcept
{
    if (!zonePtr) {
        return {};
    }
    const size_t n = m_zonePtrs.size();
    Zone* const* ptrs = m_zonePtrs.data();
    for (size_t i = 0; i < n; ++i) {
        if (ptrs[i] == zonePtr) {
            return handleForDense(i);
        }
    }
    return {};
}

Zone* ZoneGeometryTable::zonePtrById(const QUuid& id) const noexcept
{
    const size_t n = m_ids.size();
    const QUuid* ids = m_ids.data();
    for (size_t i = 0; i < n; ++i) {
        if (ids[i] == id) {
            return m_zonePtrs[i];
        }
    }
    return nullptr;
}

Zone* ZoneGeometryTable::zonePtrByNumber(int zoneNumber) const noexcept
{
    const size_t n = m_zoneNumbers.size();
    const int32_t* nums = m_zoneNumbers.data();
    for (size_t i = 0; i < n; ++i) {
        if (nums[i] == zoneNumber) {
            return m_zonePtrs[i];
        }
    }
    return nullptr;
}

ZoneHit ZoneGeometryTable::detectZone(const QPointF& cursorPos) const noexcept
{
    ZoneHit hit;
    const size_t n = m_flags.size();
    if (n == 0) {
        return hit;
    }

    const double px = cursorPos.x();
    const double py = cursorPos.y();
    const double* left = m_left.data();
    const double* top = m_top.data();
    const double* right = m_right.data();
    const double* bottom = m_bottom.data();
    const double* centerX = m_centerX.data();
    const double* centerY = m_centerY.data();
    const double* invHalfW = m_invHalfW.data();
    const double* invHalfH = m_invHalfH.data();
    const double* area = m_area.data();
    const uint8_t* flags = m_flags.data();

    int containingCount = 0;
    size_t firstContaining = 0;
    size_t bestOverlap = 0;
    bool hasBestOverlap = false;
    double bestScore = std::numeric_limits<double>::max();
    double bestArea = std::numeric_limits<double>::max();

    size_t nearestIdx = 0;
    bool hasNearest = false;
    double minDistSq = std::numeric_limits<double>::max();

    for (size_t i = 0; i < n; ++i) {
        const uint8_t fl = flags[i];
        const bool contains =
            (fl & FlagNonEmpty) != 0 && px >= left[i] && px <= right[i] && py >= top[i] && py <= bottom[i];
        if (contains) {
            if (containingCount == 0) {
                firstContaining = i;
            }
            ++containingCount;
            if ((fl & FlagHasPositiveDims) != 0) {
                const double nx = (px - centerX[i]) * invHalfW[i];
                const double ny = (py - centerY[i]) * invHalfH[i];
                const double score = nx * nx + ny * ny;
                const double a = area[i];
                if (score < bestScore || (qFuzzyCompare(score + 1.0, bestScore + 1.0) && a < bestArea)) {
                    bestScore = score;
                    bestArea = a;
                    bestOverlap = i;
                    hasBestOverlap = true;
                }
            }
        } else if (containingCount == 0) {
            const double l = left[i];
            const double r = right[i];
            const double t = top[i];
            const double b = bottom[i];
            double dx = 0.0;
            if (px < l) {
                dx = l - px;
            } else if (px > r) {
                dx = px - r;
            }
            double dy = 0.0;
            if (py < t) {
                dy = t - py;
            } else if (py > b) {
                dy = py - b;
            }
            const double distSq = dx * dx + dy * dy;
            if (distSq < minDistSq) {
                minDistSq = distSq;
                nearestIdx = i;
                hasNearest = true;
            }
        }
    }

    if (containingCount == 1) {
        hit.primary = handleForDense(firstContaining);
        hit.snapGeometry = m_geometries[firstContaining];
        hit.distance = 0.0;
        hit.containsCursor = true;
        return hit;
    }
    if (containingCount > 1) {
        const size_t chosen = hasBestOverlap ? bestOverlap : firstContaining;
        hit.primary = handleForDense(chosen);
        hit.snapGeometry = m_geometries[chosen];
        hit.distance = 0.0;
        hit.containsCursor = true;
        return hit;
    }
    if (hasNearest) {
        hit.primary = handleForDense(nearestIdx);
        hit.snapGeometry = m_geometries[nearestIdx];
        hit.distance = std::sqrt(minDistSq);
    }
    return hit;
}

ZoneHit ZoneGeometryTable::detectMultiZone(const QPointF& cursorPos, qreal adjacentThreshold,
                                           std::pmr::vector<ZoneHandle>& outOverlapping,
                                           std::pmr::vector<ZoneHandle>& outAdjacent) const
{
    outOverlapping.clear();
    outAdjacent.clear();

    ZoneHit hit;
    const size_t n = m_flags.size();
    if (n == 0) {
        return hit;
    }

    const double px = cursorPos.x();
    const double py = cursorPos.y();
    const double* left = m_left.data();
    const double* top = m_top.data();
    const double* right = m_right.data();
    const double* bottom = m_bottom.data();
    const double* centerX = m_centerX.data();
    const double* centerY = m_centerY.data();
    const double* invHalfW = m_invHalfW.data();
    const double* invHalfH = m_invHalfH.data();
    const double* area = m_area.data();
    const uint8_t* flags = m_flags.data();

    const bool checkThreshold = (adjacentThreshold >= 0.0);
    const double thresholdSq = checkThreshold ? (adjacentThreshold * adjacentThreshold) : -1.0;

    // Track smallest-area containing zone (primaryZone), center-distance best (single fallback),
    // nearest overall zone, and closest edge-adjacent zone in one contiguous pass.
    size_t firstContaining = 0;
    size_t smallestAreaIdx = 0;
    bool hasSmallestArea = false;
    double smallestArea = std::numeric_limits<double>::max();

    size_t bestOverlapIdx = 0;
    bool hasBestOverlap = false;
    double bestScore = std::numeric_limits<double>::max();
    double bestOverlapArea = std::numeric_limits<double>::max();

    size_t nearestIdx = 0;
    bool hasNearest = false;
    double minDistSq = std::numeric_limits<double>::max();

    size_t closestAdjIdx = 0;
    bool hasClosestAdj = false;
    double minAdjDistSq = std::numeric_limits<double>::max();
    QRectF adjacentBounds;

    for (size_t i = 0; i < n; ++i) {
        const uint8_t fl = flags[i];
        const bool contains =
            (fl & FlagNonEmpty) != 0 && px >= left[i] && px <= right[i] && py >= top[i] && py <= bottom[i];
        if (contains) {
            if (outOverlapping.empty()) {
                firstContaining = i;
            }
            outOverlapping.push_back(handleForDense(i));

            const double a = area[i];
            if (a < smallestArea) {
                smallestArea = a;
                smallestAreaIdx = i;
                hasSmallestArea = true;
            }

            if ((fl & FlagHasPositiveDims) != 0) {
                const double nx = (px - centerX[i]) * invHalfW[i];
                const double ny = (py - centerY[i]) * invHalfH[i];
                const double score = nx * nx + ny * ny;
                if (score < bestScore || (qFuzzyCompare(score + 1.0, bestScore + 1.0) && a < bestOverlapArea)) {
                    bestScore = score;
                    bestOverlapArea = a;
                    bestOverlapIdx = i;
                    hasBestOverlap = true;
                }
            }
        } else {
            const double l = left[i];
            const double r = right[i];
            const double t = top[i];
            const double b = bottom[i];
            double dx = 0.0;
            if (px < l) {
                dx = l - px;
            } else if (px > r) {
                dx = px - r;
            }
            double dy = 0.0;
            if (py < t) {
                dy = t - py;
            } else if (py > b) {
                dy = py - b;
            }
            const double distSq = dx * dx + dy * dy;

            if (distSq < minDistSq) {
                minDistSq = distSq;
                nearestIdx = i;
                hasNearest = true;
            }

            if (checkThreshold && distSq <= thresholdSq) {
                outAdjacent.push_back(handleForDense(i));
                const QRectF& g = m_geometries[i];
                adjacentBounds = adjacentBounds.isEmpty() ? g : adjacentBounds.united(g);
                if (distSq < minAdjDistSq) {
                    minAdjDistSq = distSq;
                    closestAdjIdx = i;
                    hasClosestAdj = true;
                }
            }
        }
    }

    if (!outAdjacent.empty()) {
        bool includedPrimary = false;
        if (hasSmallestArea) {
            if (!m_geometries[smallestAreaIdx].contains(adjacentBounds)) {
                outAdjacent.insert(outAdjacent.begin(), handleForDense(smallestAreaIdx));
                includedPrimary = true;
            }
        }

        if (outAdjacent.size() > 1) {
            const size_t primaryIdx = includedPrimary ? smallestAreaIdx : (hasClosestAdj ? closestAdjIdx : 0);
            QRectF combined = m_geometries[static_cast<size_t>(resolveHandleToDense(outAdjacent[0]))];
            for (size_t k = 1; k < outAdjacent.size(); ++k) {
                const int32_t d = resolveHandleToDense(outAdjacent[k]);
                if (d >= 0) {
                    combined = combined.united(m_geometries[static_cast<size_t>(d)]);
                }
            }
            hit.primary = handleForDense(primaryIdx);
            hit.snapGeometry = combined;
            hit.distance = 0.0;
            hit.isMultiZone = true;
            hit.containsCursor = hasSmallestArea;
            return hit;
        }
    }

    // Fall through to single-zone result already computed in the same pass.
    outAdjacent.clear();
    if (outOverlapping.size() == 1) {
        hit.primary = handleForDense(firstContaining);
        hit.snapGeometry = m_geometries[firstContaining];
        hit.distance = 0.0;
        hit.containsCursor = true;
        return hit;
    }
    if (outOverlapping.size() > 1) {
        const size_t chosen = hasBestOverlap ? bestOverlapIdx : firstContaining;
        hit.primary = handleForDense(chosen);
        hit.snapGeometry = m_geometries[chosen];
        hit.distance = 0.0;
        hit.containsCursor = true;
        return hit;
    }
    if (hasNearest) {
        hit.primary = handleForDense(nearestIdx);
        hit.snapGeometry = m_geometries[nearestIdx];
        hit.distance = std::sqrt(minDistSq);
    }
    return hit;
}

ZoneHandle ZoneGeometryTable::zoneAtPoint(const QPointF& point) const noexcept
{
    const size_t n = m_flags.size();
    const double px = point.x();
    const double py = point.y();
    const double* left = m_left.data();
    const double* top = m_top.data();
    const double* right = m_right.data();
    const double* bottom = m_bottom.data();
    const double* area = m_area.data();
    const uint8_t* flags = m_flags.data();

    size_t bestIdx = 0;
    bool found = false;
    double bestArea = std::numeric_limits<double>::max();

    for (size_t i = 0; i < n; ++i) {
        if ((flags[i] & FlagNonEmpty) != 0 && px >= left[i] && px <= right[i] && py >= top[i] && py <= bottom[i]) {
            const double a = area[i];
            if (a < bestArea) {
                bestArea = a;
                bestIdx = i;
                found = true;
            }
        }
    }
    return found ? handleForDense(bestIdx) : ZoneHandle{};
}

ZoneHandle ZoneGeometryTable::nearestZone(const QPointF& point, qreal maxDistance) const noexcept
{
    const size_t n = m_flags.size();
    if (n == 0) {
        return {};
    }

    const double px = point.x();
    const double py = point.y();
    const double* left = m_left.data();
    const double* top = m_top.data();
    const double* right = m_right.data();
    const double* bottom = m_bottom.data();
    const uint8_t* flags = m_flags.data();

    size_t nearestIdx = 0;
    bool found = false;
    double minDistSq = std::numeric_limits<double>::max();

    for (size_t i = 0; i < n; ++i) {
        double distSq = 0.0;
        const bool contains =
            (flags[i] & FlagNonEmpty) != 0 && px >= left[i] && px <= right[i] && py >= top[i] && py <= bottom[i];
        if (!contains) {
            const double l = left[i];
            const double r = right[i];
            const double t = top[i];
            const double b = bottom[i];
            double dx = 0.0;
            if (px < l) {
                dx = l - px;
            } else if (px > r) {
                dx = px - r;
            }
            double dy = 0.0;
            if (py < t) {
                dy = t - py;
            } else if (py > b) {
                dy = py - b;
            }
            distSq = dx * dx + dy * dy;
        }
        if (distSq < minDistSq) {
            minDistSq = distSq;
            nearestIdx = i;
            found = true;
        }
    }

    if (!found) {
        return {};
    }
    if (maxDistance >= 0.0 && minDistSq > maxDistance * maxDistance) {
        return {};
    }
    return handleForDense(nearestIdx);
}

void ZoneGeometryTable::zonesInRect(const QRectF& rect, std::pmr::vector<ZoneHandle>& out) const
{
    out.clear();
    const size_t n = m_flags.size();
    if (n == 0) {
        return;
    }

    double rl = rect.x();
    double rr = rect.x();
    if (rect.width() < 0.0) {
        rl += rect.width();
    } else {
        rr += rect.width();
    }
    double rt = rect.y();
    double rb = rect.y();
    if (rect.height() < 0.0) {
        rt += rect.height();
    } else {
        rb += rect.height();
    }
    if (rl == rr || rt == rb) {
        return;
    }

    const double* left = m_left.data();
    const double* top = m_top.data();
    const double* right = m_right.data();
    const double* bottom = m_bottom.data();
    const uint8_t* flags = m_flags.data();

    for (size_t i = 0; i < n; ++i) {
        if ((flags[i] & FlagNonEmpty) != 0 && left[i] < rr && rl < right[i] && top[i] < rb && rt < bottom[i]) {
            out.push_back(handleForDense(i));
        }
    }
}

void ZoneGeometryTable::adjacentZones(const QPointF& point, qreal threshold, std::pmr::vector<ZoneHandle>& out) const
{
    out.clear();
    const size_t n = m_flags.size();
    if (n == 0 || threshold < 0.0) {
        return;
    }

    const double px = point.x();
    const double py = point.y();
    const double thresholdSq = threshold * threshold;
    const double* left = m_left.data();
    const double* top = m_top.data();
    const double* right = m_right.data();
    const double* bottom = m_bottom.data();
    const uint8_t* flags = m_flags.data();

    for (size_t i = 0; i < n; ++i) {
        double distSq = 0.0;
        const bool contains =
            (flags[i] & FlagNonEmpty) != 0 && px >= left[i] && px <= right[i] && py >= top[i] && py <= bottom[i];
        if (!contains) {
            const double l = left[i];
            const double r = right[i];
            const double t = top[i];
            const double b = bottom[i];
            double dx = 0.0;
            if (px < l) {
                dx = l - px;
            } else if (px > r) {
                dx = px - r;
            }
            double dy = 0.0;
            if (py < t) {
                dy = t - py;
            } else if (py > b) {
                dy = py - b;
            }
            distSq = dx * dx + dy * dy;
        }
        if (distSq <= thresholdSq) {
            out.push_back(handleForDense(i));
        }
    }
}

void ZoneGeometryTable::expandByIntersection(std::span<const ZoneHandle> seedHandles, const QRectF& extraSeedBounds,
                                             std::pmr::vector<ZoneHandle>& out) const
{
    out.clear();
    const size_t n = m_flags.size();
    if (n == 0 || (seedHandles.empty() && extraSeedBounds.isEmpty())) {
        return;
    }

    alignas(std::max_align_t) std::array<std::byte, kStackZoneFlagLimit> flagScratch;
    std::pmr::monotonic_buffer_resource flagArena(flagScratch.data(), flagScratch.size());
    std::pmr::vector<uint8_t> selected(n, uint8_t{0}, &flagArena);

    QRectF boundingRect = extraSeedBounds;
    bool anySelected = !extraSeedBounds.isEmpty();

    for (const ZoneHandle h : seedHandles) {
        const int32_t d = resolveHandleToDense(h);
        if (d < 0) {
            continue;
        }
        const auto idx = static_cast<size_t>(d);
        selected[idx] = 1;
        anySelected = true;
        const QRectF& g = m_geometries[idx];
        boundingRect = boundingRect.isEmpty() ? g : boundingRect.united(g);
    }

    if (!anySelected) {
        return;
    }

    const double* left = m_left.data();
    const double* top = m_top.data();
    const double* right = m_right.data();
    const double* bottom = m_bottom.data();
    const double* area = m_area.data();
    const uint8_t* flags = m_flags.data();

    bool foundNew = true;
    size_t iterations = 0;
    while (foundNew) {
        foundNew = false;
        ++iterations;

        const QRectF currentRect = boundingRect;
        double cl = currentRect.x();
        double cr = currentRect.x();
        if (currentRect.width() < 0.0) {
            cl += currentRect.width();
        } else {
            cr += currentRect.width();
        }
        double ct = currentRect.y();
        double cb = currentRect.y();
        if (currentRect.height() < 0.0) {
            ct += currentRect.height();
        } else {
            cb += currentRect.height();
        }
        if (cl == cr || ct == cb) {
            break;
        }

        for (size_t i = 0; i < n; ++i) {
            if (selected[i] != 0 || (flags[i] & FlagNonEmpty) == 0) {
                continue;
            }
            const double zl = left[i];
            const double zr = right[i];
            const double zt = top[i];
            const double zb = bottom[i];
            if (zl < cr && cl < zr && zt < cb && ct < zb) {
                const double iw = std::min(zr, cr) - std::max(zl, cl);
                const double ih = std::min(zb, cb) - std::max(zt, ct);
                const double zArea = area[i];
                if (zArea > 0.0 && (iw * ih) / zArea > kExpansionOverlapThreshold) {
                    selected[i] = 1;
                    boundingRect = boundingRect.united(m_geometries[i]);
                    foundNew = true;
                }
            }
        }

        if (iterations > n) {
            qCWarning(PhosphorZones::lcZonesLib) << "Zone expansion: iterations exceed zone count (" << iterations
                                                 << ">" << n << "), convergence invariant broken";
            break;
        }
    }

    for (size_t i = 0; i < n; ++i) {
        if (selected[i] != 0) {
            out.push_back(handleForDense(i));
        }
    }
}

} // namespace PhosphorZones
