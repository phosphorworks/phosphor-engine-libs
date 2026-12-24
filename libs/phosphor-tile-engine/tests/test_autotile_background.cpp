// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A tile that comes to or leaves a desktop that is not on screen. Nothing is
// laid out then, but placementChanged tells of it.

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QRect>
#include <QSet>
#include <QSignalSpy>
#include <QString>
#include <QTest>
#include <QVector>

#include <utility>

using PhosphorTileEngine::AutotileEngine;

namespace {

const QString kScreen = QStringLiteral("S1");
const QString kWindow = QStringLiteral("org.example.app|1");
const QString kOther = QStringLiteral("org.example.app|2");

class OneScreen final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT

public:
    QVector<PhosphorScreens::PhysicalScreen> screens() const override
    {
        return {primaryScreen()};
    }

    PhosphorScreens::PhysicalScreen primaryScreen() const override
    {
        return {.name = kScreen, .identifier = kScreen, .geometry = QRect(0, 0, 2000, 1200), .qscreen = nullptr};
    }
};

/// Desktop 2 has two tiles, and the screen shows desktop 1.
struct World
{
    OneScreen source;
    PhosphorScreens::ScreenManager screens{
        PhosphorScreens::ScreenManager::Config{.physicalScreenSource = &source, .useGeometrySensors = false}};
    PhosphorTiles::AlgorithmRegistry registry;
    AutotileEngine engine{nullptr, nullptr, &screens, &registry};

    World()
    {
        screens.start();
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({kScreen});
        engine.setCurrentDesktopForScreen(kScreen, 2);
        engine.windowOpened(kWindow, kScreen, 0, 0);
        engine.windowOpened(kOther, kScreen, 0, 0);
        QCoreApplication::processEvents();
        engine.setCurrentDesktopForScreen(kScreen, 1);
        QCoreApplication::processEvents();
    }

    [[nodiscard]] int tiles(int desktop)
    {
        const PhosphorEngine::IPlacementState* const state = engine.stateForContext(kScreen, desktop, {});
        return state ? state->tiledWindowCount() : 0;
    }
};

} // namespace

class TestAutotileBackground : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(
            QStringLiteral("org.phosphor.tile-engine=false\norg.phosphor.tiles=false\nphosphor.screens=false"));
    }

    void windowsThatClose()
    {
        World world;
        QCOMPARE(world.tiles(2), 2);
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.windowClosed(kWindow);
        world.engine.windowClosed(kOther);
        QCOMPARE(world.tiles(2), 0);
        // One signal for both, after the change.
        QCOMPARE(placement.count(), 0);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
        QCOMPARE(placement.at(0).at(0).toString(), kScreen);
    }

    void windowThatAnotherEngineTakes()
    {
        World world;
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.handoffRelease(kWindow);
        QCOMPARE(world.tiles(2), 1);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    void windowThatAnotherEngineGives()
    {
        World world;
        PhosphorEngine::IPlacementEngine::HandoffContext handoff;
        handoff.windowId = QStringLiteral("org.example.app|3");
        handoff.fromEngineId = QStringLiteral("snap");
        handoff.toScreenId = kScreen;
        handoff.toDesktop = 2;
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.handoffReceive(handoff);
        QCOMPARE(world.tiles(2), 3);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    // The switch comes before the retile of the open, and the screen snaps then.
    void windowThatOpensJustBeforeTheSwitch()
    {
        World world;
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        world.engine.windowOpened(QStringLiteral("org.example.app|3"), kScreen, 0, 0);
        world.engine.setCurrentDesktopForScreen(kScreen, 1);
        world.engine.setAutotileScreens({});
        QCOMPARE(world.tiles(2), 3);
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    void activityThatChangesJustAfterAWindowOpens()
    {
        World world;
        world.engine.setCurrentActivity(QStringLiteral("work"));
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        world.engine.windowOpened(QStringLiteral("org.example.app|3"), kScreen, 0, 0);
        world.engine.setCurrentActivity(QStringLiteral("home"));
        world.engine.setAutotileScreens({});
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    // The retile finds no geometry, and the switch comes before its next try.
    void screenThatLosesItsGeometry()
    {
        World world;
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        world.engine.windowOpened(QStringLiteral("org.example.app|3"), kScreen, 0, 0);
        QCOMPARE(world.tiles(2), 3);
        world.screens.stop();
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 0);
        world.engine.setCurrentDesktopForScreen(kScreen, 1);
        world.engine.setAutotileScreens({});
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    // The geometry comes back after the last try, and while the screen shows another desktop.
    void screenThatLosesItsGeometryForLong()
    {
        World world;
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        world.screens.stop();
        world.engine.windowOpened(QStringLiteral("org.example.app|3"), kScreen, 0, 0);
        // Three tries, 150 ms apart.
        QTest::qWait(900);
        world.engine.setCurrentDesktopForScreen(kScreen, 1);
        world.screens.start();
        QCoreApplication::processEvents();
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
        // The retile is done, so the next return does nothing.
        world.engine.setCurrentDesktopForScreen(kScreen, 1);
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    void windowThatFloatsAndGoesBack()
    {
        World world;
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.setWindowFloat(kWindow, true);
        QCOMPARE(world.tiles(2), 1);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
        // The screen snaps on desktop 1 now.
        world.engine.setAutotileScreens({});
        QCoreApplication::processEvents();
        placement.clear();
        world.engine.setWindowFloat(kWindow, false);
        QCOMPARE(world.tiles(2), 2);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    // The tiles that stay behind close the gap when the desktop comes back. Only a
    // retile gives a signal then.
    void desktopThatComesBack()
    {
        World world;
        world.engine.setWindowFloat(kWindow, true);
        QCoreApplication::processEvents();
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    // The screen has no desktop of its own, so it shows the one of the session.
    void desktopOfTheSessionThatComesBack()
    {
        World world;
        world.engine.clearCurrentDesktopForScreen(kScreen);
        world.engine.setWindowFloat(kWindow, true);
        QCoreApplication::processEvents();
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.setCurrentDesktop(2);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    void desktopThatLostATileToADrag()
    {
        World world;
        QVERIFY(world.engine.beginDragInsertPreview(kWindow, kScreen));
        QCOMPARE(world.tiles(2), 1);
        QCoreApplication::processEvents();
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    // Without a pin, each desktop has its own tiles again.
    void pinThatEnds()
    {
        World world;
        bool isSticky = true;
        const PhosphorEngine::StickyPredicate sticky = [&isSticky](const QString&) {
            return isSticky;
        };
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Acquire);
        QCOMPARE(world.tiles(1), 2);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
        isSticky = false;
        world.engine.updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Release);
        QCOMPARE(world.tiles(1), 0);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 2);
    }

    // The sweep also retiles the desktop on screen, and one signal tells of both.
    void windowsThatAreGone()
    {
        World world;
        world.engine.windowOpened(QStringLiteral("org.example.app|3"), kScreen, 0, 0);
        QCoreApplication::processEvents();
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.pruneStaleWindows({QStringLiteral("org.example.app|3")});
        QCOMPARE(world.tiles(2), 0);
        QCOMPARE(world.tiles(1), 1);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 1);
    }

    void screenThatGoes()
    {
        World world;
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.windowClosed(kWindow);
        world.engine.pruneStatesForRemovedScreen(kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(placement.count(), 0);
    }

    void screenWithANewId()
    {
        World world;
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.windowClosed(kWindow);
        world.engine.renameScreen(kScreen, QStringLiteral("S9"));
        QCoreApplication::processEvents();
        QVERIFY(placement.count() > 0);
        for (const QList<QVariant>& signal : std::as_const(placement)) {
            QCOMPARE(signal.at(0).toString(), QStringLiteral("S9"));
        }
    }
};

QTEST_GUILESS_MAIN(TestAutotileBackground)
#include "test_autotile_background.moc"
