// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZones/Layout.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneDetector.h>
#include <PhosphorZones/ZoneGeometryTable.h>

#include <QPointF>
#include <QRectF>
#include <QTest>
#include <QUuid>
#include <QVector>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <memory_resource>
#include <new>
#include <span>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define ZONES_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define ZONES_SANITIZER_ACTIVE 1
#else
#define ZONES_SANITIZER_ACTIVE 0
#endif
#else
#define ZONES_SANITIZER_ACTIVE 0
#endif

namespace {

thread_local bool g_countAllocs = false;
thread_local std::size_t g_allocCount = 0;

struct ScopedAllocCounter
{
    ScopedAllocCounter()
    {
        g_allocCount = 0;
        g_countAllocs = true;
    }
    ~ScopedAllocCounter()
    {
        g_countAllocs = false;
    }
    std::size_t count() const noexcept
    {
        return g_allocCount;
    }
};

} // namespace

#if !ZONES_SANITIZER_ACTIVE
void* operator new(std::size_t size)
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    if (size == 0) {
        size = 1;
    }
    void* p = std::malloc(size);
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size)
{
    return ::operator new(size);
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    const std::size_t align = static_cast<std::size_t>(alignment);
    const std::size_t rounded = ((size == 0 ? 1 : size) + align - 1) & ~(align - 1);
    void* p = std::aligned_alloc(align, rounded);
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    return ::operator new(size, alignment);
}

void operator delete(void* p) noexcept
{
    std::free(p);
}

void operator delete[](void* p) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t, std::align_val_t) noexcept
{
    std::free(p);
}
#endif

using namespace PhosphorZones;

class TestZoneGeometryTable : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void generationalHandlesRecycleAndRejectStale()
    {
        ZoneGeometryTable table;
        table.reserve(8);

        const QUuid id1 = QUuid::createUuid();
        const QUuid id2 = QUuid::createUuid();
        const QUuid id3 = QUuid::createUuid();
        const ZoneHandle h1 = table.addZone(QRectF(0, 0, 500, 500), 1, id1);
        const ZoneHandle h2 = table.addZone(QRectF(500, 0, 500, 500), 2, id2);
        const ZoneHandle h3 = table.addZone(QRectF(0, 500, 500, 500), 3, id3);

        QCOMPARE(table.count(), 3);
        QVERIFY(table.isValidHandle(h1));
        QCOMPARE(table.denseIndex(h2), 1);
        QCOMPARE(table.findById(id2), h2);
        QCOMPARE(table.findByNumber(3), h3);

        QVERIFY(table.removeZone(h2));
        QVERIFY(!table.isValidHandle(h2));
        QCOMPARE(table.denseIndex(h2), -1);
        QCOMPARE(table.geometry(h2), QRectF());
        QCOMPARE(table.denseIndex(h3), 1);
        QVERIFY(!table.removeZone(h2));

        // Adding another zone recycles h2's slot with an incremented generation.
        const ZoneHandle h4 = table.addZone(QRectF(500, 500, 500, 500), 4);
        QVERIFY(table.isValidHandle(h4));
        QCOMPARE(h4.index, h2.index);
        QCOMPARE(h4.generation, h2.generation + 1U);
        QVERIFY(!table.isValidHandle(h2));

        // Moving preserves handle validity and updates dense indices.
        QVERIFY(table.moveZone(2, 0));
        QCOMPARE(table.denseIndex(h4), 0);
        QCOMPARE(table.denseIndex(h1), 1);
        QCOMPARE(table.denseIndex(h3), 2);

        table.clear();
        QVERIFY(table.isEmpty());
        QVERIFY(!table.isValidHandle(h1));
        QVERIFY(!table.isValidHandle(h3));
        QVERIFY(!table.isValidHandle(h4));
    }

    void overlapResolutionAndConcentricTiebreaker()
    {
        Layout layout(QStringLiteral("Overlap"));
        auto* bg = new Zone(&layout);
        bg->setRelativeGeometry(QRectF(0.0, 0.0, 1.0, 1.0));
        layout.addZone(bg);

        auto* smallCenter = new Zone(&layout);
        smallCenter->setRelativeGeometry(QRectF(0.25, 0.25, 0.5, 0.5));
        layout.addZone(smallCenter);

        auto* corner = new Zone(&layout);
        corner->setRelativeGeometry(QRectF(0.0, 0.0, 0.4, 0.4));
        layout.addZone(corner);

        layout.recalculateZoneGeometries(QRectF(0, 0, 1000, 1000));

        ZoneDetector detector;
        detector.setLayout(&layout);

        // Exact shared center of bg and smallCenter picks smaller zone as tiebreaker.
        const ZoneDetectionResult centerHit = detector.detectZone(QPointF(500, 500));
        QCOMPARE(centerHit.primaryZone, smallCenter);
        QCOMPARE(centerHit.distance, 0.0);

        // Point near corner's center picks corner.
        const ZoneDetectionResult cornerHit = detector.detectZone(QPointF(200, 200));
        QCOMPARE(cornerHit.primaryZone, corner);

        // Point outside smallCenter and corner picks bg.
        const ZoneDetectionResult bgHit = detector.detectZone(QPointF(900, 900));
        QCOMPARE(bgHit.primaryZone, bg);

        // Point outside all zones picks nearest with positive Euclidean distance.
        const ZoneDetectionResult outsideHit = detector.detectZone(QPointF(-30, -40));
        QVERIFY(outsideHit.primaryZone != nullptr);
        QVERIFY(std::abs(outsideHit.distance - 50.0) < 1e-6);
    }

    void multiZoneAndBackgroundExclusion()
    {
        Layout layout(QStringLiteral("MultiZone"));
        auto* bg = new Zone(&layout);
        bg->setRelativeGeometry(QRectF(0.0, 0.0, 1.0, 1.0));
        layout.addZone(bg);

        auto* left = new Zone(&layout);
        left->setRelativeGeometry(QRectF(0.0, 0.0, 0.49, 0.5));
        layout.addZone(left);

        auto* right = new Zone(&layout);
        right->setRelativeGeometry(QRectF(0.51, 0.0, 0.49, 0.5));
        layout.addZone(right);

        layout.recalculateZoneGeometries(QRectF(0, 0, 1000, 1000));

        ZoneDetector detector;
        detector.setLayout(&layout);
        detector.setAdjacentThreshold(20);

        // Put the cursor inside bg in the gap between left and right.
        // Because bg contains the bounds of left and right, multi-zone skips bg and spans left and right.
        const ZoneDetectionResult res = detector.detectMultiZone(QPointF(500, 250));
        QVERIFY(res.isMultiZone);
        QCOMPARE(res.adjacentZones.size(), 2);
        QVERIFY(res.adjacentZones.contains(left));
        QVERIFY(res.adjacentZones.contains(right));
        QVERIFY(!res.adjacentZones.contains(bg));
        QCOMPARE(res.snapGeometry, left->geometry().united(right->geometry()));
    }

    void paintToSpanExpansionAndDirectZoneEditInvalidation()
    {
        std::unique_ptr<Layout> layout(Layout::createGridLayout(3, 2));
        layout->recalculateZoneGeometries(QRectF(0, 0, 900, 600));

        ZoneDetector detector;
        detector.setLayout(layout.get());

        // Painting top-left (0) and bottom-right (5) expands to all 6 cells in layout order.
        const QVector<Zone*> zones = layout->zones();
        const QVector<Zone*> expanded = detector.expandPaintedZonesToRect({zones[0], zones[5]});
        QCOMPARE(expanded.size(), 6);
        QCOMPARE(expanded, zones);

        // Directly mutating a zone's geometry invalidates the cached table automatically.
        zones[0]->setGeometry(QRectF(5000, 5000, 100, 100));
        QCOMPARE(layout->zoneAtPoint(QPointF(5050, 5050)), zones[0]);

        // Cloned layout tracks direct zone mutations independently.
        std::unique_ptr<Layout> cloned(layout->clone());
        cloned->recalculateZoneGeometries(QRectF(0, 0, 900, 600));
        QCOMPARE(cloned->zoneAtPoint(QPointF(50, 50)), cloned->zone(0));
        cloned->zone(0)->setGeometry(QRectF(7000, 7000, 100, 100));
        QCOMPARE(cloned->zoneAtPoint(QPointF(7050, 7050)), cloned->zone(0));
    }

    // A highlight can be of a layout that the detector does not have. That layout can
    // go away before the highlight ends.
    void highlightOutlivesItsZone()
    {
        auto other = std::make_unique<Layout>(QStringLiteral("Other"));
        auto* zone = new Zone(other.get());
        other->addZone(zone);
        ZoneDetector detector;
        int cleared = 0;
        connect(&detector, &ZoneDetector::highlightsCleared, this, [&cleared] {
            ++cleared;
        });
        detector.highlightZones({zone});
        QVERIFY(zone->isHighlighted());
        other.reset();
        detector.clearHighlights();
        QCOMPARE(cleared, 1);
    }

    void removeZoneClearsTableAndCopyPropertiesSyncs()
    {
        Layout layout(QStringLiteral("Lifecycle"));
        auto* z1 = new Zone(QRectF(0, 0, 500, 500), &layout);
        z1->setZoneNumber(1);
        auto* z2 = new Zone(QRectF(500, 0, 500, 500), &layout);
        z2->setZoneNumber(2);
        layout.addZone(z1);
        layout.addZone(z2);

        const ZoneHandle h1 = layout.geometryTable().findByZonePtr(z1);
        QVERIFY(h1.isValid());
        QCOMPARE(layout.zoneById(z1->id()), z1);

        // Removing z1 immediately removes its raw Zone* from geometryTable and bumps generation.
        const QUuid removedId = z1->id();
        layout.removeZone(z1);
        QVERIFY(!layout.geometryTable().isValidHandle(h1));
        QCOMPARE(layout.geometryTable().findById(removedId), ZoneHandle{});
        QCOMPARE(layout.zoneById(removedId), nullptr);
        QCOMPARE(layout.geometryTable().count(), 1);
        QCOMPARE(layout.zoneByNumber(1), z2);

        // Zone::copyPropertiesFrom emits geometry and zone-number updates to Layout.
        Zone donor(QRectF(2000, 2000, 400, 400));
        donor.setZoneNumber(7);
        z2->copyPropertiesFrom(donor);
        QCOMPARE(layout.zoneByNumber(7), z2);
        QCOMPARE(layout.zoneAtPoint(QPointF(2100, 2100)), z2);

        // Syncing a table whose zone UUID changed at the same slot bumps slot generations.
        ZoneGeometryTable directTable;
        Zone zoneA(QRectF(0, 0, 100, 100));
        zoneA.setZoneNumber(1);
        directTable.syncFromZones({&zoneA});
        const ZoneHandle hA = directTable.handleAt(0);
        QVERIFY(directTable.isValidHandle(hA));

        Zone zoneB(QRectF(0, 0, 100, 100));
        zoneB.setZoneNumber(1);
        directTable.syncFromZones({&zoneB});
        QVERIFY(!directTable.isValidHandle(hA));
        QCOMPARE(directTable.zonePtr(directTable.handleAt(0)), &zoneB);
    }

    void zeroSizeAndNegativeDimensionEdgeCases()
    {
        // Zero-size zone at cursor is not a containing hit in resolveOverlappingZone.
        Layout zeroLayout(QStringLiteral("ZeroSize"));
        auto* zeroZone = new Zone(QRectF(0, 0, 0, 0), &zeroLayout);
        zeroLayout.addZone(zeroZone);

        const ZoneHit zeroHit = zeroLayout.geometryTable().detectZone(QPointF(0, 0));
        QVERIFY(zeroHit.isValid());
        QCOMPARE(zeroHit.distance, 0.0);
        QVERIFY(!zeroHit.containsCursor);

        ZoneDetector detector;
        detector.setLayout(&zeroLayout);
        QCOMPARE(zeroLayout.zoneAtPoint(QPointF(0, 0)), nullptr);
        const ZoneDetectionResult detRes = detector.detectZone(QPointF(0, 0));
        QCOMPARE(detRes.primaryZone, zeroZone);
        QCOMPARE(detRes.distance, 0.0);

        // Multiple negative-dimension zones containing cursor fall back to first containing zone.
        ZoneGeometryTable negTable;
        const ZoneHandle n1 = negTable.addZone(QRectF(100, 100, -100, -100), 1);
        const ZoneHandle n2 = negTable.addZone(QRectF(80, 80, -80, -80), 2);
        const ZoneHandle outside = negTable.addZone(QRectF(500, 500, 100, 100), 3);
        Q_UNUSED(n2);
        Q_UNUSED(outside);

        const ZoneHit negHit = negTable.detectZone(QPointF(50, 50));
        QCOMPARE(negHit.primary, n1);
        QCOMPARE(negHit.distance, 0.0);
        QVERIFY(negHit.containsCursor);

        alignas(std::max_align_t) std::array<std::byte, 1024> scratch;
        std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
        std::pmr::vector<ZoneHandle> overlapping(&arena);
        std::pmr::vector<ZoneHandle> adjacent(&arena);
        const ZoneHit negMulti = negTable.detectMultiZone(QPointF(50, 50), 20.0, overlapping, adjacent);
        QCOMPARE(negMulti.primary, n1);
        QCOMPARE(negMulti.distance, 0.0);
        QVERIFY(negMulti.containsCursor);
        QVERIFY(!negMulti.isMultiZone);
    }

    void zeroSteadyStateOperatorNewAllocations()
    {
#if !ZONES_SANITIZER_ACTIVE
        // Verify that operator new interposition observes allocations inside libPhosphorZones.
        {
            std::size_t baselineAllocs = 0;
            {
                ScopedAllocCounter baseline;
                ZoneGeometryTable probe;
                probe.reserve(64);
                QVERIFY(probe.isEmpty());
                baselineAllocs = baseline.count();
            }
            QVERIFY(baselineAllocs > 0);
        }
#endif

        constexpr int kCount = 16;
        ZoneGeometryTable table;
        table.reserve(kCount);

        std::array<ZoneHandle, kCount> handles{};
        for (int i = 0; i < kCount; ++i) {
            const int col = i % 4;
            const int row = i / 4;
            handles[static_cast<size_t>(i)] =
                table.addZone(QRectF(col * 480.0 + 4.0, row * 270.0 + 4.0, 472.0, 262.0), i + 1);
        }

        alignas(std::max_align_t) std::array<std::byte, 4096> scratch;
        std::pmr::monotonic_buffer_resource arena(scratch.data(), scratch.size());
        std::pmr::vector<ZoneHandle> overlapping(&arena);
        std::pmr::vector<ZoneHandle> adjacent(&arena);
        std::pmr::vector<ZoneHandle> expanded(&arena);
        std::pmr::vector<ZoneHandle> inRect(&arena);
        overlapping.reserve(kCount);
        adjacent.reserve(kCount);
        expanded.reserve(kCount);
        inRect.reserve(kCount);

        const std::array<ZoneHandle, 2> seeds = {handles[0], handles[5]};

        ZoneHit singleHit;
        ZoneHit multiHit;
        ZoneHandle atPt;
        ZoneHandle nearest;
        std::size_t steadyAllocs = 0;

        // Steady-state ZoneGeometryTable queries and updates invoke zero C++ operator new calls.
        {
            ScopedAllocCounter counter;

            singleHit = table.detectZone(QPointF(500.0, 300.0));
            multiHit = table.detectMultiZone(QPointF(480.0, 135.0), 20.0, overlapping, adjacent);
            atPt = table.zoneAtPoint(QPointF(100.0, 100.0));
            nearest = table.nearestZone(QPointF(-10.0, -10.0));
            table.zonesInRect(QRectF(0.0, 0.0, 1000.0, 600.0), inRect);
            table.adjacentZones(QPointF(480.0, 135.0), 20.0, adjacent);
            table.expandByIntersection(std::span<const ZoneHandle>(seeds.data(), seeds.size()), QRectF(), expanded);
            table.updateGeometry(handles[0], QRectF(4.0, 4.0, 472.0, 262.0));
            table.removeZone(handles[kCount - 1]);
            handles[kCount - 1] = table.addZone(QRectF(1444.0, 814.0, 472.0, 262.0), kCount);

            steadyAllocs = counter.count();
        }

        QVERIFY(singleHit.isValid());
        QVERIFY(multiHit.isValid());
        QVERIFY(atPt.isValid());
        QVERIFY(nearest.isValid());
        QVERIFY(!inRect.empty());
        QVERIFY(expanded.size() >= 2);
#if !ZONES_SANITIZER_ACTIVE
        QCOMPARE(steadyAllocs, std::size_t{0});
#else
        Q_UNUSED(steadyAllocs);
#endif
    }
};

QTEST_APPLESS_MAIN(TestZoneGeometryTable)
#include "test_zonegeometrytable.moc"
