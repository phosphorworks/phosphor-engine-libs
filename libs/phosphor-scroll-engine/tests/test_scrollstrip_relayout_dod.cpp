// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorScrollEngine/ScrollStrip.h>
#include <PhosphorScrollEngine/ScrollTypes.h>

#include "scrollstriptestutils.h"

#include <QHash>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTest>
#include <QVarLengthArray>
#include <QVector>

#include <optional>

using namespace PhosphorScrollEngine;

namespace {

using ScrollTestUtils::defaultParams;

void verifyResolvedParity(const ResolvedStrip& actual, const ResolvedStrip& expected)
{
    QCOMPARE(actual.viewOffset, expected.viewOffset);
    QCOMPARE(actual.stripExtent, expected.stripExtent);
    QCOMPARE(actual.columns.size(), expected.columns.size());
    for (int i = 0; i < actual.columns.size(); ++i) {
        const ResolvedColumn& a = actual.columns.at(i);
        const ResolvedColumn& e = expected.columns.at(i);
        QCOMPARE(a.columnIndex, e.columnIndex);
        QCOMPARE(a.rect, e.rect);
        QCOMPARE(a.tabbed, e.tabbed);
        QCOMPARE(a.tabIndicatorRect, e.tabIndicatorRect);
        QCOMPARE(a.tabIndicatorPosition, e.tabIndicatorPosition);
        QCOMPARE(a.extentPinnedByMinimum, e.extentPinnedByMinimum);
        QCOMPARE(a.maximizedToEdges, e.maximizedToEdges);
        QCOMPARE(a.tiles.size(), e.tiles.size());
        for (int t = 0; t < a.tiles.size(); ++t) {
            QCOMPARE(a.tiles.at(t).windowId, e.tiles.at(t).windowId);
            QCOMPARE(a.tiles.at(t).rect, e.tiles.at(t).rect);
            QCOMPARE(a.tiles.at(t).hidden, e.tiles.at(t).hidden);
            QCOMPARE(a.tiles.at(t).windowedFullscreen, e.tiles.at(t).windowedFullscreen);
        }
    }
}

} // namespace

class TestScrollStripRelayoutDod : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        AX_GUARD_SUITE();
    }

    void relayoutIntoReusesBufferAcrossShrinkGrowAndDisplayFlips()
    {
        ScrollLayoutParams params = defaultParams();
        params.respectMinimumSize = true;
        params.tabIndicator.enabled = true;
        params.tabIndicator.placeWithinColumn = true;
        params.tabIndicator.position = TabIndicatorPosition::Right;

        ScrollStrip strip;
        strip.insertWindow(QStringLiteral("org.example.app|w1"), ColumnWidth::makeProportion(0.5),
                           ColumnDisplay::Tabbed, params, 220, 140, ScrollInsertPosition::Last);
        strip.insertWindowIntoActiveColumn(QStringLiteral("org.example.app|w2"), ColumnWidth::makeProportion(0.5),
                                           std::nullopt, params, 200, 160);
        strip.insertWindow(QStringLiteral("org.example.app|w3"), ColumnWidth::makeFixed(500), ColumnDisplay::Normal,
                           params, 180, 120, ScrollInsertPosition::Last);
        strip.insertWindowIntoActiveColumn(QStringLiteral("org.example.app|w4"), ColumnWidth::makeFixed(500),
                                           std::nullopt, params, 180, 120);
        strip.insertWindow(QStringLiteral("org.example.app|w5"), ColumnWidth::makePreset(0.3333333),
                           ColumnDisplay::Normal, params, 150, 150, ScrollInsertPosition::Last);

        // First fill into scratch buffer with a tabbed column at slot 0.
        ResolvedStrip reused;
        strip.relayoutInto(params, reused);
        verifyResolvedParity(reused, strip.relayout(params));
        QCOMPARE(strip.viewOffsetFor(params), reused.viewOffset);
        QVERIFY(reused.columns.size() == 3);
        QVERIFY(reused.columns.at(0).tabbed);
        QVERIFY(reused.columns.at(0).tabIndicatorRect.isValid());
        QCOMPARE(reused.columns.at(0).tabIndicatorPosition, TabIndicatorPosition::Right);

        // Flip column 0 from Tabbed to Normal and remove column 2 to shrink reused.columns.
        strip.focusColumn(0, params);
        QVERIFY(strip.toggleActiveColumnTabbed(params));
        QVERIFY(strip.removeWindow(QStringLiteral("org.example.app|w5"), params));

        strip.relayoutInto(params, reused);
        verifyResolvedParity(reused, strip.relayout(params));
        QCOMPARE(reused.columns.size(), 2);
        // Reused column 0 must clear stale tab indicator fields from the prior pass.
        QVERIFY(!reused.columns.at(0).tabbed);
        QVERIFY(reused.columns.at(0).tabIndicatorRect.isNull());
        QCOMPARE(reused.columns.at(0).tabIndicatorPosition, TabIndicatorPosition::Left);

        // Minimize all tiles in column 0 so column 1 shifts into reused.columns[0].
        QVERIFY(strip.setWindowMinimized(QStringLiteral("org.example.app|w1"), true, params));
        QVERIFY(strip.setWindowMinimized(QStringLiteral("org.example.app|w2"), true, params));
        strip.relayoutInto(params, reused);
        verifyResolvedParity(reused, strip.relayout(params));
        QCOMPARE(reused.columns.size(), 1);
        QCOMPARE(reused.columns.at(0).columnIndex, 1);

        // Restore and add a maximized-to-edges column to grow reused.columns again.
        QVERIFY(strip.setWindowMinimized(QStringLiteral("org.example.app|w1"), false, params));
        strip.insertWindow(QStringLiteral("org.example.app|w6"), ColumnWidth::makeProportion(0.5),
                           ColumnDisplay::Normal, params, 100, 100, ScrollInsertPosition::Last);
        QVERIFY(strip.toggleMaximizeToEdgesForWindow(QStringLiteral("org.example.app|w6"), params));
        strip.relayoutInto(params, reused);
        verifyResolvedParity(reused, strip.relayout(params));
        QCOMPARE(reused.columns.size(), 3);
    }

    void windowTileCrossExtentMatchesRelayoutAcrossAllColumnShapes()
    {
        QHash<QString, QSize> floors;
        floors.insert(QStringLiteral("org.example.app|t1"), QSize(300, 260));
        // Exceed s2's distributed preset height (260 px) to exercise the
        // min-size clamp and slack rebalance path in solveStackHeights().
        floors.insert(QStringLiteral("org.example.app|s2"), QSize(250, 340));

        ScrollLayoutParams params = defaultParams();
        params.respectMinimumSize = true;
        params.tabIndicator.enabled = true;
        params.tabIndicator.placeWithinColumn = true;
        params.tabIndicator.position = TabIndicatorPosition::Top;
        params.committedFloor = [&floors](const QString& wid) {
            return floors.value(wid, QSize{});
        };
        params.committedCrossFloor = [&floors](const QString& wid) {
            return floors.value(wid, QSize{}).height();
        };

        ScrollStrip strip;
        // Column 0: tabbed with 2 visible tiles + 1 minimized tile.
        strip.insertWindow(QStringLiteral("org.example.app|t1"), ColumnWidth::makeProportion(0.5),
                           ColumnDisplay::Tabbed, params, 200, 150, ScrollInsertPosition::Last);
        strip.insertWindowIntoActiveColumn(QStringLiteral("org.example.app|t2"), ColumnWidth::makeProportion(0.5),
                                           std::nullopt, params, 180, 140);
        strip.insertWindowIntoActiveColumn(QStringLiteral("org.example.app|t3"), ColumnWidth::makeProportion(0.5),
                                           std::nullopt, params, 180, 140);
        QVERIFY(strip.setWindowMinimized(QStringLiteral("org.example.app|t3"), true, params));

        // Column 1: stacked mix of Fixed, Preset, and Auto tiles.
        strip.insertWindow(QStringLiteral("org.example.app|s1"), ColumnWidth::makeFixed(600), ColumnDisplay::Normal,
                           params, 160, 120, ScrollInsertPosition::Last);
        strip.insertWindowIntoActiveColumn(QStringLiteral("org.example.app|s2"), ColumnWidth::makeFixed(600),
                                           std::nullopt, params, 160, 180);
        strip.insertWindowIntoActiveColumn(QStringLiteral("org.example.app|s3"), ColumnWidth::makeFixed(600),
                                           std::nullopt, params, 160, 120);
        QVERIFY(strip.setWindowHeightIntent(QStringLiteral("org.example.app|s1"), WindowHeight::makeFixed(240)));
        QVERIFY(strip.setWindowHeightIntent(QStringLiteral("org.example.app|s2"), WindowHeight::makePreset(0.3333333)));

        // Column 2: maximized to edges with 2 tiles.
        strip.insertWindow(QStringLiteral("org.example.app|m1"), ColumnWidth::makeProportion(0.5),
                           ColumnDisplay::Normal, params, 150, 150, ScrollInsertPosition::Last);
        strip.insertWindowIntoActiveColumn(QStringLiteral("org.example.app|m2"), ColumnWidth::makeProportion(0.5),
                                           std::nullopt, params, 150, 150);
        QVERIFY(strip.toggleMaximizeToEdgesForWindow(QStringLiteral("org.example.app|m1"), params));

        const ResolvedStrip resolved = strip.relayout(params);
        QCOMPARE(resolved.columns.size(), 3);
        int checkedTiles = 0;
        for (const ResolvedColumn& rc : resolved.columns) {
            for (const ResolvedTile& rt : rc.tiles) {
                const int expectedCross = params.axis.crossSize(rt.rect);
                QCOMPARE(strip.windowTileCrossExtentPx(rt.windowId, params), expectedCross);
                ++checkedTiles;
            }
        }
        QCOMPARE(checkedTiles, 7);
        QVERIFY(strip.windowTileCrossExtentPx(QStringLiteral("org.example.app|s2"), params) >= 340);
        // Minimized and unknown windows return -1.
        QCOMPARE(strip.windowTileCrossExtentPx(QStringLiteral("org.example.app|t3"), params), -1);
        QCOMPARE(strip.windowTileCrossExtentPx(QStringLiteral("org.example.app|missing"), params), -1);
    }

    void stripModelAndVisibleColumnsIntoMatchResolvedStrip()
    {
        ScrollLayoutParams params = defaultParams();
        ScrollStrip strip;
        for (int i = 0; i < 6; ++i) {
            strip.insertWindow(QStringLiteral("org.example.app|c%1").arg(i), ColumnWidth::makeProportion(0.5),
                               ColumnDisplay::Normal, params, 120, 120, ScrollInsertPosition::Last);
        }
        // Fully minimize column 2 so resolved.columns skips index 2.
        QVERIFY(strip.setWindowMinimized(QStringLiteral("org.example.app|c2"), true, params));

        const ResolvedStrip resolved = strip.relayout(params);
        QCOMPARE(resolved.columns.size(), 5);
        QCOMPARE(resolved.columns.at(2).columnIndex, 3);
        QCOMPARE(resolved.columns.at(2).tiles.size(), 1);
        const ScrollStripModel model = strip.stripModel(params);
        QCOMPARE(model.viewOffsetPx, resolved.viewOffset);
        QCOMPARE(model.stripExtentPx, resolved.stripExtent);
        QCOMPARE(model.columns.size(), 6);
        QCOMPARE(model.columns.at(2).extentPx, 0);
        QCOMPARE(model.columns.at(2).tiles.size(), 1);
        QCOMPARE(model.columns.at(2).tiles.at(0).crossPx, 0);
        QVERIFY(model.columns.at(3).extentPx > 0);
        QCOMPARE(model.columns.at(3).tiles.size(), 1);
        QCOMPARE(model.columns.at(3).tiles.at(0).crossPx,
                 params.axis.crossSize(resolved.columns.at(2).tiles.at(0).rect));

        QVarLengthArray<const ResolvedColumn*, 32> into;
        visibleColumnsInto(resolved, params.workArea, into);
        const QVector<const ResolvedColumn*> direct = visibleColumnsOf(resolved, params.workArea);
        QVERIFY(!into.isEmpty());
        QVERIFY(static_cast<int>(into.size()) < resolved.columns.size());
        QCOMPARE(static_cast<int>(into.size()), static_cast<int>(direct.size()));
        for (int i = 0; i < direct.size(); ++i) {
            QCOMPARE(into.at(i), direct.at(i));
            QVERIFY(into.at(i)->rect.intersects(params.workArea));
        }

        // Reuse the populated buffer with a narrower rect to verify clear() drops stale pointers.
        const QRect singleColRect = into.at(0)->rect;
        const int prevSize = static_cast<int>(into.size());
        visibleColumnsInto(resolved, singleColRect, into);
        QCOMPARE(static_cast<int>(into.size()), 1);
        QVERIFY(static_cast<int>(into.size()) < prevSize);
        QCOMPARE(into.at(0), direct.at(0));
    }
};

QTEST_APPLESS_MAIN(TestScrollStripRelayoutDod)
#include "test_scrollstrip_relayout_dod.moc"
