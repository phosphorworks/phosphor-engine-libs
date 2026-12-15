// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZones/ZoneDetector.h>
#include <PhosphorZones/ZoneGeometryTable.h>
#include <PhosphorZones/ZoneHighlighter.h>
#include "zoneslogging.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <memory_resource>
#include <span>

namespace PhosphorZones {

namespace {

// Check if two rects share an edge (left/right or top/bottom) within tolerance,
// with perpendicular overlap > 0.
bool sharesEdge(const QRectF& r1, const QRectF& r2, qreal tolerance, qreal minOverlapFraction = 0.0)
{
    if (qAbs(r1.right() - r2.left()) <= tolerance || qAbs(r2.right() - r1.left()) <= tolerance) {
        const qreal overlap = qMin(r1.bottom(), r2.bottom()) - qMax(r1.top(), r2.top());
        if (overlap > 0 && overlap >= qMin(r1.height(), r2.height()) * minOverlapFraction) {
            return true;
        }
    }
    if (qAbs(r1.bottom() - r2.top()) <= tolerance || qAbs(r2.bottom() - r1.top()) <= tolerance) {
        const qreal overlap = qMin(r1.right(), r2.right()) - qMax(r1.left(), r2.left());
        if (overlap > 0 && overlap >= qMin(r1.width(), r2.width()) * minOverlapFraction) {
            return true;
        }
    }
    return false;
}

} // namespace

ZoneDetector::ZoneDetector(QObject* parent)
    : IZoneDetector(parent)
    , m_highlighter(std::make_unique<ZoneHighlighter>(this))
{
    connect(m_highlighter.get(), &ZoneHighlighter::zoneHighlighted, this, &ZoneDetector::zoneHighlighted);
    connect(m_highlighter.get(), &ZoneHighlighter::highlightsCleared, this, &ZoneDetector::highlightsCleared);
}

ZoneDetector::~ZoneDetector() = default;

void ZoneDetector::setLayout(Layout* layout)
{
    if (m_layout != layout) {
        if (m_layout) {
            qCDebug(PhosphorZones::lcZonesLib) << "Disconnecting from previous layout";
            disconnect(m_layout, &QObject::destroyed, this, nullptr);
        }
        m_layout = layout;
        if (m_layout) {
            qCInfo(PhosphorZones::lcZonesLib) << "Layout set with" << m_layout->zones().size() << "zones";
            connect(m_layout, &QObject::destroyed, this, [this]() {
                qCDebug(PhosphorZones::lcZonesLib) << "Layout destroyed, clearing";
                m_layout = nullptr;
                m_highlighter->clearHighlights();
                Q_EMIT layoutChanged();
            });
        } else {
            qCDebug(PhosphorZones::lcZonesLib) << "Layout cleared (set to null)";
        }
        m_highlighter->clearHighlights();
        Q_EMIT layoutChanged();
    }
}

ZoneDetectionResult ZoneDetector::detectZone(const QPointF& cursorPos) const
{
    ZoneDetectionResult result;

    if (!m_layout) {
        qCDebug(PhosphorZones::lcZonesLib) << "detectZone: No layout set";
        return result;
    }

    const ZoneGeometryTable& table = m_layout->geometryTable();
    const ZoneHit hit = table.detectZone(cursorPos);
    if (!hit.isValid()) {
        qCDebug(PhosphorZones::lcZonesLib) << "No zone found for cursor at" << cursorPos;
        return result;
    }

    Zone* primary = table.zonePtr(hit.primary);
    result.primaryZone = primary;
    result.snapGeometry = hit.snapGeometry;
    result.distance = hit.distance;

    if (primary) {
        if (hit.containsCursor) {
            qCDebug(PhosphorZones::lcZonesLib) << "Cursor at" << cursorPos << "is inside zone" << primary->id();
        } else {
            qCDebug(PhosphorZones::lcZonesLib)
                << "Cursor at" << cursorPos << "nearest to zone" << primary->id() << "distance:" << result.distance;
        }
    }

    return result;
}

Zone* ZoneDetector::resolveOverlappingZone(const QPointF& point) const
{
    if (!m_layout) {
        return nullptr;
    }
    const ZoneGeometryTable& table = m_layout->geometryTable();
    const ZoneHit hit = table.detectZone(point);
    if (hit.isValid() && hit.containsCursor) {
        return table.zonePtr(hit.primary);
    }
    return nullptr;
}

ZoneDetectionResult ZoneDetector::detectMultiZone(const QPointF& cursorPos) const
{
    ZoneDetectionResult result;

    if (!m_layout) {
        return detectZone(cursorPos);
    }

    const ZoneGeometryTable& table = m_layout->geometryTable();
    alignas(std::max_align_t) std::array<std::byte, 2048> scratch;
    std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
    std::pmr::vector<ZoneHandle> overlapping(&arena);
    std::pmr::vector<ZoneHandle> adjacent(&arena);

    const ZoneHit hit = table.detectMultiZone(cursorPos, m_adjacentThreshold, overlapping, adjacent);

    if (!overlapping.empty()) {
        result.overlappingZones.reserve(static_cast<qsizetype>(overlapping.size()));
        for (const ZoneHandle h : overlapping) {
            if (Zone* z = table.zonePtr(h)) {
                result.overlappingZones.append(z);
            }
        }
    }

    if (!hit.isValid()) {
        return result;
    }

    result.primaryZone = table.zonePtr(hit.primary);
    result.snapGeometry = hit.snapGeometry;
    result.distance = hit.distance;
    result.isMultiZone = hit.isMultiZone;

    if (hit.isMultiZone && !adjacent.empty()) {
        result.adjacentZones.reserve(static_cast<qsizetype>(adjacent.size()));
        for (const ZoneHandle h : adjacent) {
            if (Zone* z = table.zonePtr(h)) {
                result.adjacentZones.append(z);
            }
        }
    }

    return result;
}

QVector<Zone*> ZoneDetector::expandPaintedZonesToRect(const QVector<Zone*>& seedZones) const
{
    if (!m_layout || seedZones.isEmpty()) {
        return seedZones;
    }

    const ZoneGeometryTable& table = m_layout->geometryTable();
    alignas(std::max_align_t) std::array<std::byte, 2048> scratch;
    std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
    std::pmr::vector<ZoneHandle> seedHandles(&arena);
    seedHandles.reserve(static_cast<size_t>(seedZones.size()));

    QRectF extraBounds;
    for (Zone* zone : seedZones) {
        if (!zone) {
            continue;
        }
        const ZoneHandle h = table.findByZonePtr(zone);
        if (h.isValid()) {
            seedHandles.push_back(h);
        } else {
            const QRectF g = zone->geometry();
            extraBounds = extraBounds.isEmpty() ? g : extraBounds.united(g);
        }
    }

    if (seedHandles.empty() && extraBounds.isEmpty()) {
        return {};
    }

    std::pmr::vector<ZoneHandle> expanded(&arena);
    table.expandByIntersection(std::span<const ZoneHandle>(seedHandles.data(), seedHandles.size()), extraBounds,
                               expanded);

    QVector<Zone*> result;
    result.reserve(static_cast<qsizetype>(expanded.size()));
    for (const ZoneHandle h : expanded) {
        if (Zone* z = table.zonePtr(h)) {
            result.append(z);
        }
    }
    return result;
}

Zone* ZoneDetector::zoneAtPoint(const QPointF& point) const
{
    if (!m_layout) {
        return nullptr;
    }

    return m_layout->zoneAtPoint(point);
}

Zone* ZoneDetector::nearestZone(const QPointF& point) const
{
    if (!m_layout) {
        return nullptr;
    }

    return m_layout->nearestZone(point);
}

QRectF ZoneDetector::combineZoneGeometries(const QVector<Zone*>& zones) const
{
    if (zones.isEmpty()) {
        return QRectF();
    }

    Zone* firstZone = zones.first();
    if (!firstZone) {
        return QRectF();
    }

    QRectF combined = firstZone->geometry();
    for (int i = 1; i < zones.size(); ++i) {
        if (zones[i]) {
            combined = combined.united(zones[i]->geometry());
        }
    }

    return combined;
}

void ZoneDetector::highlightZone(Zone* zone)
{
    m_highlighter->highlightZone(zone);
}

void ZoneDetector::highlightZones(const QVector<Zone*>& zones)
{
    m_highlighter->highlightZones(zones);
}

void ZoneDetector::clearHighlights()
{
    m_highlighter->clearHighlights();
}

bool ZoneDetector::areZonesAdjacent(Zone* zone1, Zone* zone2) const
{
    if (!zone1 || !zone2 || zone1 == zone2) {
        return false;
    }

    return sharesEdge(zone1->geometry(), zone2->geometry(), m_adjacentThreshold, 0.1);
}

qreal ZoneDetector::distanceToZoneEdge(const QPointF& point, Zone* zone) const
{
    if (!zone) {
        return std::numeric_limits<qreal>::max();
    }

    const QRectF& rect = zone->geometry();

    if (rect.contains(point)) {
        const qreal distLeft = point.x() - rect.left();
        const qreal distRight = rect.right() - point.x();
        const qreal distTop = point.y() - rect.top();
        const qreal distBottom = rect.bottom() - point.y();
        return std::min({distLeft, distRight, distTop, distBottom});
    }

    return zone->distanceToPoint(point);
}

} // namespace PhosphorZones
