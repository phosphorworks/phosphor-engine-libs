// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZones/Layout.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneDetector.h>

#include <QLoggingCategory>
#include <QPointF>
#include <QRectF>
#include <QTest>
#include <QUuid>
#include <QVector>

#include <memory>

using namespace PhosphorZones;

namespace {

constexpr int kCols = 6;
constexpr int kRows = 4;
constexpr int kOverlapExtras = 4;
const QRectF kScreenRect(0.0, 0.0, 3840.0, 2160.0);

std::unique_ptr<Layout> makeRealisticLayout()
{
    auto layout = std::make_unique<Layout>(QStringLiteral("Benchmark Grid + Overlaps"));
    const qreal cellW = 1.0 / kCols;
    const qreal cellH = 1.0 / kRows;

    // 24 tiled grid zones with slight inner gaps so boundaries exercise edge adjacency.
    for (int r = 0; r < kRows; ++r) {
        for (int c = 0; c < kCols; ++c) {
            auto* z = new Zone(layout.get());
            z->setRelativeGeometry(QRectF(c * cellW + 0.002, r * cellH + 0.002, cellW - 0.004, cellH - 0.004));
            layout->addZone(z);
        }
    }

    // 4 larger overlapping background zones to exercise overlap resolution and expansion filtering.
    for (int i = 0; i < kOverlapExtras; ++i) {
        auto* z = new Zone(layout.get());
        z->setRelativeGeometry(QRectF((i % 2) * 0.5, (i / 2) * 0.5, 0.5, 0.5));
        layout->addZone(z);
    }

    layout->recalculateZoneGeometries(kScreenRect);
    return layout;
}

QVector<QPointF> makeCursorSamples()
{
    QVector<QPointF> pts;
    pts.reserve(64);
    for (int i = 0; i < 64; ++i) {
        const qreal fx = static_cast<qreal>((i * 13) % 64) / 64.0;
        const qreal fy = static_cast<qreal>((i * 29) % 64) / 64.0;
        // Include interior points, boundary/gap points, and slightly off-edge points.
        pts.append(QPointF(-10.0 + fx * (kScreenRect.width() + 20.0), -10.0 + fy * (kScreenRect.height() + 20.0)));
    }
    return pts;
}

} // namespace

class TestPhosphorZonesBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.zones.*=false"));
    }

    void detectZone64CursorSamples()
    {
        auto layout = makeRealisticLayout();
        ZoneDetector detector;
        detector.setLayout(layout.get());
        detector.setAdjacentThreshold(24);
        const QVector<QPointF> pts = makeCursorSamples();

        int hits = 0;
        QBENCHMARK {
            int iterHits = 0;
            for (const QPointF& p : pts) {
                const ZoneDetectionResult res = detector.detectZone(p);
                if (res.primaryZone != nullptr) {
                    ++iterHits;
                }
            }
            hits = iterHits;
        }
        QCOMPARE(hits, pts.size());
    }

    void detectMultiZone64CursorSamples()
    {
        auto layout = makeRealisticLayout();
        ZoneDetector detector;
        detector.setLayout(layout.get());
        detector.setAdjacentThreshold(24);
        const QVector<QPointF> pts = makeCursorSamples();

        int hits = 0;
        QBENCHMARK {
            int iterHits = 0;
            for (const QPointF& p : pts) {
                const ZoneDetectionResult res = detector.detectMultiZone(p);
                if (res.primaryZone != nullptr) {
                    ++iterHits;
                }
            }
            hits = iterHits;
        }
        QCOMPARE(hits, pts.size());
    }

    void expandPaintedZonesToRect()
    {
        auto layout = makeRealisticLayout();
        ZoneDetector detector;
        detector.setLayout(layout.get());
        const QVector<Zone*> allZones = layout->zones();
        const QVector<Zone*> seeds = {allZones[0], allZones[kCols + 2]};

        int total = 0;
        QBENCHMARK {
            const QVector<Zone*> expanded = detector.expandPaintedZonesToRect(seeds);
            total = static_cast<int>(expanded.size());
        }
        QVERIFY(total >= 2);
    }

    void layoutSpatialQueries()
    {
        auto layout = makeRealisticLayout();
        const QVector<QPointF> pts = makeCursorSamples();
        const QRectF queryRect(400.0, 300.0, 1400.0, 900.0);

        int accum = 0;
        QBENCHMARK {
            int iterAccum = 0;
            for (const QPointF& p : pts) {
                if (layout->zoneAtPoint(p) != nullptr) {
                    ++iterAccum;
                }
                if (layout->nearestZone(p) != nullptr) {
                    ++iterAccum;
                }
            }
            iterAccum += static_cast<int>(layout->zonesInRect(queryRect).size());
            iterAccum += static_cast<int>(layout->adjacentZones(pts[0], 24.0).size());
            accum = iterAccum;
        }
        QVERIFY(accum > 0);
    }

    void layoutZoneLookups()
    {
        auto layout = makeRealisticLayout();
        const QVector<Zone*> zones = layout->zones();
        QVector<QUuid> ids;
        ids.reserve(zones.size());
        for (Zone* z : zones) {
            ids.append(z->id());
        }

        int found = 0;
        QBENCHMARK {
            int iterFound = 0;
            for (int i = 0; i < ids.size(); ++i) {
                if (layout->zoneById(ids[i]) != nullptr) {
                    ++iterFound;
                }
                if (layout->zoneByNumber(i + 1) != nullptr) {
                    ++iterFound;
                }
            }
            found = iterFound;
        }
        QCOMPARE(found, ids.size() * 2);
    }
};

QTEST_APPLESS_MAIN(TestPhosphorZonesBenchmark)
#include "test_phosphorzones_benchmark.moc"
