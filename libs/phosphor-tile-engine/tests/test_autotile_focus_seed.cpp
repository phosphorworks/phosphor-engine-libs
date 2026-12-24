// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The focused window that a screen brings with it when it enters autotile. The
// compositor's focus does not change with the mode, so it reports none.

#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>

using PhosphorTileEngine::AutotileEngine;

namespace {

const QString kScreen = QStringLiteral("S1");
const QString kScreen2 = QStringLiteral("S2");
const QString kA = QStringLiteral("org.example.app|a");
const QString kB = QStringLiteral("org.example.app|b");
const QString kC = QStringLiteral("org.example.app|c");

struct World
{
    PhosphorTiles::AlgorithmRegistry registry;
    AutotileEngine engine{nullptr, nullptr, nullptr, &registry};

    World()
    {
        engine.setCurrentDesktop(1);
    }

    void open(const QStringList& windowIds, const QString& screenId = kScreen)
    {
        for (const QString& windowId : windowIds) {
            engine.windowOpened(windowId, screenId, 0, 0);
        }
        QCoreApplication::processEvents();
    }
};

} // namespace

class TestAutotileFocusSeed : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.tile-engine=false\norg.phosphor.tiles=false"));
    }

    void arrivingWindowTakesTheSeed()
    {
        World world;
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        world.open({kA});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), QString());
        world.open({kB, kC});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kB);
    }

    /// A saved order puts its windows in the state before they arrive.
    void savedOrderTakesTheSeed()
    {
        World world;
        world.engine.setInitialWindowOrder(kScreen, {kA, kB, kC});
        world.engine.setInitialFocusedWindow(kScreen, kC);
        world.engine.setActiveScreens({kScreen});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kC);
    }

    void eachScreenTakesItsOwnSeed()
    {
        World world;
        world.engine.setInitialFocusedWindow(kScreen, kA);
        world.engine.setInitialFocusedWindow(kScreen2, kC);
        world.engine.setActiveScreens({kScreen, kScreen2});
        world.open({kC}, kScreen2);
        world.open({kA, kB});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kA);
        QCOMPARE(world.engine.managedFocusedWindow(kScreen2), kC);
    }

    /// The user can change the focus while the windows still arrive.
    void newerFocusWins()
    {
        World world;
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        world.open({kA});
        world.engine.windowFocused(kA, kScreen);
        world.open({kB});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kA);
    }

    /// The report can come before the window that it names.
    void newerFocusOfAWindowThatArrivesLaterWins()
    {
        World world;
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        world.engine.windowFocused(kC, kScreen);
        world.open({kC, kA, kB});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kC);
    }

    /// A focus report from before the change, which no state took.
    void olderFocusDoesNotReplaceTheSeed()
    {
        World world;
        world.engine.windowFocused(kC, kScreen);
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        world.open({kB, kC});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kB);
    }

    /// Another screen can change its mode before the window arrives.
    void seedOfAnotherScreenKeepsTheReport()
    {
        World world;
        world.engine.setActiveScreens({kScreen});
        world.engine.windowFocused(kC, kScreen);
        world.engine.setInitialFocusedWindow(kScreen2, kB);
        world.engine.setActiveScreens({kScreen, kScreen2});
        world.open({kA, kC});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kC);
    }

    /// A window on several desktops, which the state of another desktop holds.
    /// The compositor does not announce it again.
    void windowThatTheReconcileAdoptsTakesTheSeed()
    {
        World world;
        world.engine.setCurrentDesktop(3);
        world.engine.setActiveScreens({kScreen});
        world.open({kA, kB});
        world.engine.setCurrentDesktop(2);
        world.engine.setActiveScreens({});
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), QString());
        world.engine.reconcileDesktopMemberships(kScreen, [](const QString& windowId) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = windowId == kB ? QSet<int>{2, 3} : QSet<int>{3};
            return span;
        });
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kB);
    }

    /// Another engine can hand the window over before the compositor announces it.
    void windowThatAnotherEngineHandsOverTakesTheSeed()
    {
        World world;
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        PhosphorEngine::IPlacementEngine::HandoffContext context;
        context.windowId = kB;
        context.toScreenId = kScreen;
        world.engine.handoffReceive(context);
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kB);
    }

    /// The state of a desktop keeps its windows while the desktop is hidden.
    void stateThatHoldsTheWindowTakesTheSeedAtOnce()
    {
        World world;
        world.engine.setActiveScreens({kScreen});
        world.open({kA, kB});
        world.engine.windowFocused(kA, kScreen);
        world.engine.setCurrentDesktop(2);
        world.engine.setActiveScreens({});
        world.engine.setCurrentDesktop(1);
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), kB);
    }

    /// The desktop report names the output, and the seed the virtual screen on it.
    void desktopChangeOfAnOutputClearsTheSeedOfItsVirtualScreen()
    {
        const QString virtualScreen = kScreen + QStringLiteral("/vs:0");
        World world;
        world.engine.setInitialFocusedWindow(virtualScreen, kB);
        world.engine.setActiveScreens({virtualScreen});
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        world.open({kA, kB}, virtualScreen);
        QCOMPARE(world.engine.managedFocusedWindow(virtualScreen), QString());
    }

    void emptySeedClearsAnEarlierOne()
    {
        World world;
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setInitialFocusedWindow(kScreen, QString());
        world.engine.setActiveScreens({kScreen});
        world.open({kA, kB});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), QString());
    }

    void seedDoesNotOutliveItsScreenOrItsContext_data()
    {
        QTest::addColumn<bool>("screenLeaves");
        QTest::newRow("the screen leaves autotile") << true;
        QTest::newRow("the desktop changes") << false;
    }

    void seedDoesNotOutliveItsScreenOrItsContext()
    {
        QFETCH(const bool, screenLeaves);
        World world;
        world.engine.setInitialFocusedWindow(kScreen, kB);
        world.engine.setActiveScreens({kScreen});
        if (screenLeaves) {
            world.engine.setActiveScreens({});
            world.engine.setActiveScreens({kScreen});
        } else {
            world.engine.setCurrentDesktopForScreen(kScreen, 2);
        }
        world.open({kA, kB});
        QCOMPARE(world.engine.managedFocusedWindow(kScreen), QString());
    }
};

QTEST_GUILESS_MAIN(TestAutotileFocusSeed)
#include "test_autotile_focus_seed.moc"
