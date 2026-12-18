// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/OverflowTarget.h>

#include <QTest>

using namespace PhosphorEngine;

class TestOverflowTarget : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testScreenGeometryOrder_twoRowsAndTies()
    {
        QVector<ScreenGeometryEntry> entries{
            {QStringLiteral("bottom-right"), QRect(1920, 1080, 1920, 1080), QStringLiteral("DP-4")},
            {QStringLiteral("top-right-b"), QRect(1920, 0, 1920, 1080), QStringLiteral("DP-3")},
            {QStringLiteral("top-right-a"), QRect(1920, 0, 1920, 1080), QStringLiteral("DP-2")},
            {QStringLiteral("bottom-left"), QRect(0, 1080, 1920, 1080), QStringLiteral("HDMI-1")},
            {QStringLiteral("top-left"), QRect(0, 0, 1920, 1080), QStringLiteral("DP-1")},
            {QStringLiteral("virtual-right"), QRect(3840, 0, 960, 1080), QStringLiteral("DP-5:v1")},
        };

        const QStringList ordered = orderScreensGeometrically(entries);
        const QStringList expected{
            QStringLiteral("top-left"),    QStringLiteral("bottom-left"),  QStringLiteral("top-right-a"),
            QStringLiteral("top-right-b"), QStringLiteral("bottom-right"), QStringLiteral("virtual-right"),
        };
        QCOMPARE(ordered, expected);
    }

    void testWrappedOrder_screensAndDesktops()
    {
        const QStringList one{QStringLiteral("s1")};
        QVERIFY(wrappedScreensAfter(one, QStringLiteral("s1")).isEmpty());

        const QStringList three{QStringLiteral("s1"), QStringLiteral("s2"), QStringLiteral("s3")};
        QCOMPARE(wrappedScreensAfter(three, QStringLiteral("s1")),
                 (QStringList{QStringLiteral("s2"), QStringLiteral("s3")}));
        QCOMPARE(wrappedScreensAfter(three, QStringLiteral("s2")),
                 (QStringList{QStringLiteral("s3"), QStringLiteral("s1")}));
        QCOMPARE(wrappedScreensAfter(three, QStringLiteral("s3")),
                 (QStringList{QStringLiteral("s1"), QStringLiteral("s2")}));

        QVERIFY(wrappedDesktopsAfter({1}, 1).isEmpty());
        QCOMPARE(wrappedDesktopsAfter({1, 2, 3}, 1), (QList<int>{2, 3}));
        QCOMPARE(wrappedDesktopsAfter({1, 2, 3}, 2), (QList<int>{3, 1}));
        QCOMPARE(wrappedDesktopsAfter({1, 2, 3}, 3), (QList<int>{1, 2}));
    }

    void testResolveOverflow_table_data()
    {
        QTest::addColumn<int>("behavior");
        QTest::addColumn<QStringList>("screens");
        QTest::addColumn<QString>("sourceScreen");
        QTest::addColumn<QList<int>>("desktops");
        QTest::addColumn<int>("sourceDesktop");
        QTest::addColumn<QStringList>("fullPairs"); // "screen:desktop"
        QTest::addColumn<bool>("expectedMove");
        QTest::addColumn<QString>("expectedScreen");
        QTest::addColumn<int>("expectedDesktop");
        QTest::addColumn<bool>("expectedDesktopMove");

        const QStringList s1{QStringLiteral("DP-1")};
        const QStringList s2{QStringLiteral("DP-1"), QStringLiteral("DP-2")};
        const QStringList s3{QStringLiteral("DP-1"), QStringLiteral("DP-2"), QStringLiteral("DP-3:v1")};

        QTest::newRow("none_always_floats")
            << static_cast<int>(OverflowMoveMode::None) << s2 << QStringLiteral("DP-1") << QList<int>{1, 2} << 1
            << QStringList{} << false << QString() << 0 << false;

        QTest::newRow("nextScreen_one_screen_floats")
            << static_cast<int>(OverflowMoveMode::NextScreen) << s1 << QStringLiteral("DP-1") << QList<int>{1, 2} << 1
            << QStringList{} << false << QString() << 0 << false;

        QTest::newRow("nextScreen_two_screens_picks_next")
            << static_cast<int>(OverflowMoveMode::NextScreen) << s2 << QStringLiteral("DP-1") << QList<int>{1} << 1
            << QStringList{} << true << QStringLiteral("DP-2") << 1 << false;

        QTest::newRow("nextScreen_three_screens_wraps_including_virtual")
            << static_cast<int>(OverflowMoveMode::NextScreen) << s3 << QStringLiteral("DP-2") << QList<int>{1} << 1
            << QStringList{QStringLiteral("DP-3:v1:1")} << true << QStringLiteral("DP-1") << 1 << false;

        QTest::newRow("nextScreen_picks_virtual_screen")
            << static_cast<int>(OverflowMoveMode::NextScreen) << s3 << QStringLiteral("DP-2") << QList<int>{1} << 1
            << QStringList{} << true << QStringLiteral("DP-3:v1") << 1 << false;

        QTest::newRow("nextScreen_all_full_floats")
            << static_cast<int>(OverflowMoveMode::NextScreen) << s2 << QStringLiteral("DP-1") << QList<int>{1, 2} << 1
            << QStringList{QStringLiteral("DP-2:1")} << false << QString() << 0 << false;

        QTest::newRow("nextDesktop_one_desktop_floats")
            << static_cast<int>(OverflowMoveMode::NextDesktop) << s2 << QStringLiteral("DP-1") << QList<int>{1} << 1
            << QStringList{} << false << QString() << 0 << false;

        QTest::newRow("nextDesktop_wraps_to_desktop_1")
            << static_cast<int>(OverflowMoveMode::NextDesktop) << s2 << QStringLiteral("DP-1") << QList<int>{1, 2, 3}
            << 2 << QStringList{QStringLiteral("DP-1:3")} << true << QStringLiteral("DP-1") << 1 << true;

        QTest::newRow("nextScreenThenDesktop_prefers_screen")
            << static_cast<int>(OverflowMoveMode::NextScreenThenDesktop) << s2 << QStringLiteral("DP-1")
            << QList<int>{1, 2} << 1 << QStringList{} << true << QStringLiteral("DP-2") << 1 << false;

        QTest::newRow("nextScreenThenDesktop_falls_back_to_desktop")
            << static_cast<int>(OverflowMoveMode::NextScreenThenDesktop) << s2 << QStringLiteral("DP-1")
            << QList<int>{1, 2} << 1 << QStringList{QStringLiteral("DP-2:1")} << true << QStringLiteral("DP-1") << 2
            << true;

        QTest::newRow("nextScreenThenDesktop_all_full_floats")
            << static_cast<int>(OverflowMoveMode::NextScreenThenDesktop) << s2 << QStringLiteral("DP-1")
            << QList<int>{1, 2} << 1 << QStringList{QStringLiteral("DP-2:1"), QStringLiteral("DP-1:2")} << false
            << QString() << 0 << false;
    }

    void testResolveOverflow_table()
    {
        QFETCH(int, behavior);
        QFETCH(QStringList, screens);
        QFETCH(QString, sourceScreen);
        QFETCH(QList<int>, desktops);
        QFETCH(int, sourceDesktop);
        QFETCH(QStringList, fullPairs);
        QFETCH(bool, expectedMove);
        QFETCH(QString, expectedScreen);
        QFETCH(int, expectedDesktop);
        QFETCH(bool, expectedDesktopMove);

        OverflowQuery q;
        q.sourceScreenId = sourceScreen;
        q.sourceDesktop = sourceDesktop;
        q.sourceActivity = QStringLiteral("act-1");
        q.sourceMode = OverflowSurfaceMode::Autotile;
        q.behavior = static_cast<OverflowMoveMode>(behavior);

        for (const QString& screen : wrappedScreensAfter(screens, sourceScreen)) {
            const QString key = screen + QLatin1Char(':') + QString::number(sourceDesktop);
            q.screenCandidates.append(OverflowCandidate{
                .screenId = screen,
                .desktop = sourceDesktop,
                .activity = QStringLiteral("act-1"),
                .mode = OverflowSurfaceMode::Autotile,
                .hasRoom = !fullPairs.contains(key),
                .excluded = false,
            });
        }
        for (int dt : wrappedDesktopsAfter(desktops, sourceDesktop)) {
            const QString key = sourceScreen + QLatin1Char(':') + QString::number(dt);
            q.desktopCandidates.append(OverflowCandidate{
                .screenId = sourceScreen,
                .desktop = dt,
                .activity = QStringLiteral("act-1"),
                .mode = OverflowSurfaceMode::Autotile,
                .hasRoom = !fullPairs.contains(key),
                .excluded = false,
            });
        }

        const OverflowDecision d = resolveOverflowTarget(q);
        QCOMPARE(d.shouldMove, expectedMove);
        QCOMPARE(d.targetScreenId, expectedScreen);
        QCOMPARE(d.targetDesktop, expectedDesktop);
        QCOMPARE(d.isDesktopMove, expectedDesktopMove);
    }

    void testResolveOverflow_skipsWrongModeActivityAndExcluded()
    {
        OverflowQuery q;
        q.sourceScreenId = QStringLiteral("DP-1");
        q.sourceDesktop = 1;
        q.sourceActivity = QStringLiteral("act-1");
        q.sourceMode = OverflowSurfaceMode::Autotile;
        q.behavior = OverflowMoveMode::NextScreenThenDesktop;

        q.screenCandidates = {
            // Wrong mode (scrolling)
            {QStringLiteral("DP-2"), 1, QStringLiteral("act-1"), OverflowSurfaceMode::Scrolling, true, false},
            // Wrong mode (snapping)
            {QStringLiteral("DP-3"), 1, QStringLiteral("act-1"), OverflowSurfaceMode::Snapping, true, false},
            // Wrong activity
            {QStringLiteral("DP-4"), 1, QStringLiteral("act-2"), OverflowSurfaceMode::Autotile, true, false},
            // Excluded window on target
            {QStringLiteral("DP-5"), 1, QStringLiteral("act-1"), OverflowSurfaceMode::Autotile, true, true},
            // Valid target
            {QStringLiteral("DP-6"), 1, QStringLiteral("act-1"), OverflowSurfaceMode::Autotile, true, false},
        };

        const OverflowDecision d = resolveOverflowTarget(q);
        QVERIFY(d.shouldMove);
        QCOMPARE(d.targetScreenId, QStringLiteral("DP-6"));
        QCOMPARE(d.targetDesktop, 1);
        QVERIFY(!d.isDesktopMove);
    }

    void testResolveOverflow_snappingModeSkipsAutotile()
    {
        OverflowQuery q;
        q.sourceScreenId = QStringLiteral("DP-1");
        q.sourceDesktop = 1;
        q.sourceActivity = QStringLiteral("act-1");
        q.sourceMode = OverflowSurfaceMode::Snapping;
        q.behavior = OverflowMoveMode::NextScreen;

        q.screenCandidates = {
            {QStringLiteral("DP-2"), 1, QStringLiteral("act-1"), OverflowSurfaceMode::Autotile, true, false},
            {QStringLiteral("DP-3"), 1, QStringLiteral("act-1"), OverflowSurfaceMode::Snapping, true, false},
        };

        const OverflowDecision d = resolveOverflowTarget(q);
        QVERIFY(d.shouldMove);
        QCOMPARE(d.targetScreenId, QStringLiteral("DP-3"));
    }

    void testResolveOverflow_ineligibleWindowsFloat()
    {
        auto makeEligible = []() {
            OverflowQuery q;
            q.sourceScreenId = QStringLiteral("DP-1");
            q.sourceDesktop = 1;
            q.sourceActivity = QStringLiteral("act-1");
            q.sourceMode = OverflowSurfaceMode::Autotile;
            q.behavior = OverflowMoveMode::NextScreenThenDesktop;
            q.screenCandidates = {
                {QStringLiteral("DP-2"), 1, QStringLiteral("act-1"), OverflowSurfaceMode::Autotile, true, false},
            };
            q.desktopCandidates = {
                {QStringLiteral("DP-1"), 2, QStringLiteral("act-1"), OverflowSurfaceMode::Autotile, true, false},
            };
            return q;
        };

        QVERIFY(resolveOverflowTarget(makeEligible()).shouldMove);

        {
            OverflowQuery q = makeEligible();
            q.sticky = true;
            QVERIFY(!resolveOverflowTarget(q).shouldMove);
        }
        {
            OverflowQuery q = makeEligible();
            q.multiDesktop = true;
            QVERIFY(!resolveOverflowTarget(q).shouldMove);
        }
        {
            OverflowQuery q = makeEligible();
            q.transient = true;
            QVERIFY(!resolveOverflowTarget(q).shouldMove);
        }
        {
            OverflowQuery q = makeEligible();
            q.fullscreen = true;
            QVERIFY(!resolveOverflowTarget(q).shouldMove);
        }
        {
            OverflowQuery q = makeEligible();
            q.ruleRouted = true;
            QVERIFY(!resolveOverflowTarget(q).shouldMove);
        }
        {
            OverflowQuery q = makeEligible();
            q.restored = true;
            QVERIFY(!resolveOverflowTarget(q).shouldMove);
        }
        {
            OverflowQuery q = makeEligible();
            q.alreadyMoved = true;
            QVERIFY(!resolveOverflowTarget(q).shouldMove);
        }
    }
};

QTEST_GUILESS_MAIN(TestOverflowTarget)
#include "test_overflowtarget.moc"
