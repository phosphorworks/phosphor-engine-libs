// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A tile that comes to or leaves a desktop that is not on screen. Nothing is
// laid out then, but placementChanged tells of it. A host that names the windows
// to leave out also gets the new layout of the desktop.

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QMap>
#include <QRect>
#include <QSet>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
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
        return {.name = id, .identifier = id, .geometry = QRect(0, 0, 2000, 1200), .qscreen = nullptr};
    }

    QString id = kScreen;
};

const QString kThird = QStringLiteral("org.example.app|3");

/// Equal columns from left to right, or equal rows.
class Stripes final : public PhosphorTiles::TilingAlgorithm
{
    Q_OBJECT

public:
    Stripes(Qt::Orientation orientation, QObject* parent)
        : TilingAlgorithm(parent)
        , m_orientation(orientation)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Stripes");
    }

    QString description() const override
    {
        return name();
    }

    int defaultMaxWindows() const override
    {
        return 8;
    }

    QVector<QRect> calculateZones(const PhosphorTiles::TilingParams& params) const override
    {
        QVector<QRect> zones;
        const QRect area = params.screenGeometry.adjusted(params.outerGaps.left, params.outerGaps.top,
                                                          -params.outerGaps.right, -params.outerGaps.bottom);
        for (int i = 0; i < params.windowCount; ++i) {
            const int width = area.width() / params.windowCount;
            const int height = area.height() / params.windowCount;
            zones.append(m_orientation == Qt::Horizontal
                             ? QRect(area.x() + i * width, area.y(), width, area.height())
                             : QRect(area.x(), area.y() + i * height, area.width(), height));
        }
        return zones;
    }

private:
    Qt::Orientation m_orientation;
};

using Frames = QMap<QString, QRect>;

/// The tiles of one batch.
Frames framesOf(const QList<QVariant>& batch)
{
    Frames frames;
    const QJsonArray entries = QJsonDocument::fromJson(batch.at(0).toString().toUtf8()).array();
    for (const QJsonValue& value : entries) {
        const QJsonObject tile = value.toObject();
        if (!tile.value(QLatin1String("floating")).toBool()) {
            frames.insert(tile.value(QLatin1String("windowId")).toString(),
                          QRect(tile.value(QLatin1String("x")).toInt(), tile.value(QLatin1String("y")).toInt(),
                                tile.value(QLatin1String("width")).toInt(),
                                tile.value(QLatin1String("height")).toInt()));
        }
    }
    return frames;
}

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

/// Desktop 2 has three columns, and the screen shows desktop 1. The host names the windows to leave out.
struct HiddenWorld
{
    OneScreen source;
    PhosphorScreens::ScreenManager screens{
        PhosphorScreens::ScreenManager::Config{.physicalScreenSource = &source, .useGeometrySensors = false}};
    PhosphorTiles::AlgorithmRegistry registry;
    AutotileEngine engine{nullptr, nullptr, &screens, &registry};
    QStringList leftOut;
    int asked = 0;
    QSignalSpy hidden{&engine, &AutotileEngine::hiddenWindowsTiled};

    explicit HiddenWorld(int maxWindows = 8)
    {
        screens.start();
        registry.registerAlgorithm(QStringLiteral("columns"), new Stripes(Qt::Horizontal, &registry));
        registry.registerAlgorithm(QStringLiteral("rows"), new Stripes(Qt::Vertical, &registry));
        PhosphorTileEngine::AutotileConfig config;
        config.algorithmId = QStringLiteral("columns");
        config.innerGap = 0;
        config.outerGap = 0;
        config.maxWindows = maxWindows;
        config.respectMinimumSize = true;
        config.smartGaps = false;
        engine.setAlgorithm(config.algorithmId);
        *engine.config() = config;
        engine.setHiddenLeftOutProvider([this]() {
            ++asked;
            return leftOut;
        });
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({kScreen});
        show(2);
        for (const QString& windowId : {kWindow, kOther, kThird}) {
            engine.windowOpened(windowId, kScreen, 0, 0);
        }
        QCoreApplication::processEvents();
        show(1);
        hidden.clear();
        asked = 0;
    }

    void show(int desktop)
    {
        engine.setCurrentDesktopForScreen(kScreen, desktop);
        QCoreApplication::processEvents();
    }

    [[nodiscard]] int tiles(int desktop)
    {
        const PhosphorEngine::IPlacementState* const state = engine.stateForContext(kScreen, desktop, {});
        return state ? state->tiledWindowCount() : 0;
    }

    /// The frames that the switch to desktop 2 sends.
    Frames framesInView()
    {
        QSignalSpy tiled(&engine, &AutotileEngine::windowsTiled);
        show(2);
        return tiled.isEmpty() ? Frames{} : framesOf(tiled.constLast());
    }
};

/// Two columns of the screen.
Frames halves(const QString& left, const QString& right)
{
    return {{left, QRect(0, 0, 1000, 1200)}, {right, QRect(1000, 0, 1000, 1200)}};
}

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

    // The rest of the tiles gets the place of the closed window before the desktop shows.
    void hiddenLayoutAfterAClose()
    {
        HiddenWorld world;
        QStringList order;
        const auto placed = QObject::connect(&world.engine, &AutotileEngine::placementChanged, &world.engine, [&]() {
            order.append(QStringLiteral("placement"));
        });
        const auto sent = QObject::connect(&world.engine, &AutotileEngine::hiddenWindowsTiled, &world.engine, [&]() {
            order.append(QStringLiteral("frames"));
        });
        QSignalSpy tiled(&world.engine, &AutotileEngine::windowsTiled);
        QSignalSpy activated(&world.engine, &AutotileEngine::activateWindowRequested);
        world.engine.windowClosed(kWindow);
        QCOMPARE(world.hidden.count(), 0);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), halves(kOther, kThird));
        // The receivers of the change find the frames.
        QCOMPARE(order, QStringList({QStringLiteral("frames"), QStringLiteral("placement")}));
        // The desktop in view and the focus stay.
        QCOMPARE(tiled.count(), 0);
        QCOMPARE(activated.count(), 0);
        QObject::disconnect(placed);
        QObject::disconnect(sent);
        QCOMPARE(world.engine.lastManagedRect(kThird), QRect(1000, 0, 1000, 1200));
        // The switch gives the same frames.
        QCOMPARE(world.framesInView(), halves(kOther, kThird));
    }

    void hiddenLayoutLeavesWindowsOut()
    {
        HiddenWorld world;
        world.leftOut = {kOther};
        world.engine.queueHiddenLayout(kScreen, 2);
        QCOMPARE(world.asked, 0);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), halves(kWindow, kThird));
        // Only the copy leaves it out.
        const PhosphorEngine::IPlacementState* const state = world.engine.stateForContext(kScreen, 2, {});
        QVERIFY(state);
        QCOMPARE(state->tiledWindowCount(), 3);
        QVERIFY(!state->isFloating(kOther));
        // It comes back.
        world.leftOut.clear();
        world.engine.queueHiddenLayout(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 2);
        QCOMPARE(framesOf(world.hidden.at(1)).size(), 3);
    }

    void hiddenLayoutWithoutAnyTile()
    {
        HiddenWorld world;
        world.leftOut = {kWindow, kOther, kThird};
        world.engine.queueHiddenLayout(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(world.asked, 1);
        QCOMPARE(world.hidden.count(), 0);
    }

    void oneHiddenLayoutForSeveralChanges()
    {
        HiddenWorld world;
        world.engine.windowClosed(kWindow);
        world.engine.setWindowFloat(kOther, true);
        world.engine.queueHiddenLayout(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(world.asked, 1);
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), (Frames{{kThird, QRect(0, 0, 2000, 1200)}}));
    }

    void hiddenLayoutOfTheDesktopInView()
    {
        HiddenWorld world;
        world.show(2);
        world.asked = 0;
        world.engine.queueHiddenLayout(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 0);
        // The desktop comes into view before the layout.
        world.show(1);
        world.engine.windowClosed(kWindow);
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 0);
    }

    // The engine cannot know then which windows lose their place.
    void noHiddenLayoutWithoutAProvider()
    {
        HiddenWorld world;
        world.engine.setHiddenLeftOutProvider({});
        QSignalSpy placement(&world.engine, &AutotileEngine::placementChanged);
        world.engine.windowClosed(kWindow);
        world.engine.queueHiddenLayout(kScreen, 2);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 0);
        QCOMPARE(placement.count(), 1);
    }

    // The desktop was never in view, so its settings are not known.
    void noHiddenLayoutBeforeTheFirstOne()
    {
        HiddenWorld world;
        PhosphorEngine::IPlacementEngine::HandoffContext handoff;
        handoff.windowId = kWindow;
        handoff.fromEngineId = QStringLiteral("snap");
        handoff.toScreenId = kScreen;
        handoff.toDesktop = 3;
        world.engine.handoffReceive(handoff);
        QCoreApplication::processEvents();
        world.hidden.clear();
        world.engine.queueHiddenLayout(kScreen, 3);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 0);
    }

    // Each desktop can have an algorithm of its own.
    void hiddenLayoutHasTheSettingsOfItsDesktop()
    {
        HiddenWorld world;
        world.engine.applyPerScreenConfig(kScreen, {{QStringLiteral("Algorithm"), QStringLiteral("rows")}});
        world.engine.windowOpened(QStringLiteral("org.example.app|4"), kScreen, 0, 0);
        QCoreApplication::processEvents();
        world.hidden.clear();
        world.engine.windowClosed(kWindow);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), halves(kOther, kThird));
    }

    // The frame of a window on both desktops belongs to the desktop in view.
    void hiddenLayoutWithAWindowThatIsAlsoInView()
    {
        HiddenWorld world;
        world.engine.reconcileWindowMemberships(kOther, [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = {1, 2};
            return span;
        });
        QCoreApplication::processEvents();
        QCOMPARE(world.tiles(1), 1);
        world.hidden.clear();
        world.engine.windowClosed(kWindow);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), (Frames{{kThird, QRect(1000, 0, 1000, 1200)}}));
    }

    // The window that had no room gets the free place at the switch, so the hidden layout has it already.
    void hiddenLayoutWithAWindowThatHadNoRoom()
    {
        HiddenWorld world(2);
        QCOMPARE(world.tiles(2), 2);
        world.engine.windowClosed(kWindow);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), (Frames{{kOther, QRect(0, 0, 1000, 1200)}}));
        QCOMPARE(world.framesInView(), halves(kOther, kThird));
    }

    void hiddenLayoutOfAScreenWithANewId()
    {
        HiddenWorld world;
        world.engine.windowClosed(kWindow);
        const QString newId = QStringLiteral("S9");
        world.source.id = newId;
        world.screens.stop();
        world.screens.start();
        world.engine.renameScreen(kScreen, newId);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), halves(kOther, kThird));
        QVERIFY(world.hidden.at(0).at(0).toString().contains(newId));
    }

    // A window on desktop 1 closes too, and the retile there sends its signal at once.
    void signalAfterTheHiddenLayout()
    {
        HiddenWorld world;
        world.engine.reconcileWindowMemberships(kWindow, [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = {1, 2};
            return span;
        });
        QCoreApplication::processEvents();
        world.hidden.clear();
        QRect atLastSignal;
        connect(&world.engine, &AutotileEngine::placementChanged, this, [&atLastSignal, &engine = world.engine]() {
            atLastSignal = engine.lastManagedRect(kThird);
        });
        world.engine.windowClosed(kWindow);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(atLastSignal, QRect(1000, 0, 1000, 1200));
    }

    // A host can ask for the layout again when it hears of a change.
    void hostThatAsksAtEachSignal()
    {
        HiddenWorld world;
        connect(&world.engine, &AutotileEngine::placementChanged, this, [&engine = world.engine]() {
            engine.queueHiddenLayout(kScreen, 2);
        });
        world.engine.windowClosed(kWindow);
        QTest::qWait(50);
        const int count = world.hidden.count();
        QVERIFY(count >= 1 && count <= 3);
    }

    // It has one frame, and no layout out of view can choose it.
    void hiddenLayoutWithAWindowOnTwoHiddenDesktops()
    {
        HiddenWorld world;
        world.show(3);
        world.engine.reconcileWindowMemberships(kOther, [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = {2, 3};
            return span;
        });
        QCoreApplication::processEvents();
        world.show(1);
        QCOMPARE(world.tiles(3), 1);
        world.hidden.clear();
        world.engine.windowClosed(kWindow);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), (Frames{{kThird, QRect(1000, 0, 1000, 1200)}}));
    }

    // Its maximize comes back with its tile.
    void hiddenLayoutWithAWindowThatWasMaximized()
    {
        HiddenWorld world;
        world.show(2);
        QVERIFY(world.engine.toggleMaximizeToEdges(kScreen, kWindow));
        world.engine.setWindowFloat(kWindow, true);
        world.show(1);
        world.hidden.clear();
        world.engine.setWindowFloat(kWindow, false);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        const Frames sent = framesOf(world.hidden.at(0));
        QCOMPARE(sent.value(kWindow), QRect(0, 0, 2000, 1200));
        QVERIFY(world.hidden.at(0).at(0).toString().contains(QLatin1String("maximizedToEdges")));
        QCOMPARE(world.framesInView(), sent);
    }

    // The toggle ends a maximize that came back with the tile, before the desktop shows.
    void toggleOfAMaximizeThatCameBackOutOfView()
    {
        HiddenWorld world;
        world.show(2);
        const QRect tile = world.engine.lastManagedRect(kWindow);
        QVERIFY(world.engine.toggleMaximizeToEdges(kScreen, kWindow));
        world.engine.setWindowFloat(kWindow, true);
        QCoreApplication::processEvents();
        QVERIFY(!world.engine.isMaximizedToEdges(kWindow));
        world.show(1);
        world.engine.setWindowFloat(kWindow, false);
        QCoreApplication::processEvents();
        QVERIFY(world.engine.isMaximizedToEdges(kWindow));
        world.hidden.clear();
        QVERIFY(world.engine.toggleMaximizeToEdges(kScreen, kWindow));
        QVERIFY(!world.engine.isMaximizedToEdges(kWindow));
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)).value(kWindow).size(), tile.size());
        QCOMPARE(world.framesInView(), framesOf(world.hidden.at(0)));
    }

    // The other desktop gives up its place, so desktop 2 alone chooses the frame.
    void hiddenLayoutAfterAWindowLeavesTheDesktopInView()
    {
        HiddenWorld world;
        const auto stayOn = [&engine = world.engine](const QSet<int>& desktops) {
            engine.reconcileWindowMemberships(kOther, [&desktops](const QString&) {
                PhosphorEngine::DesktopSpan span;
                span.known = true;
                span.desktops = desktops;
                return span;
            });
            QCoreApplication::processEvents();
        };
        stayOn({1, 2});
        QCOMPARE(world.tiles(1), 1);
        world.hidden.clear();
        stayOn({2});
        QCOMPARE(world.tiles(1), 0);
        QCOMPARE(world.hidden.count(), 1);
        const Frames sent = framesOf(world.hidden.at(0));
        QVERIFY(sent.contains(kOther));
        QCOMPARE(world.framesInView(), sent);
    }

    void newMinimumSizeOfAWindowThatIsAnnouncedAgain()
    {
        HiddenWorld world;
        world.show(2);
        QSignalSpy tiled(&world.engine, &AutotileEngine::windowsTiled);
        world.engine.windowOpened(kWindow, kScreen, 1200, 0);
        QCoreApplication::processEvents();
        QVERIFY(!tiled.isEmpty());
        QVERIFY(framesOf(tiled.constLast()).value(kWindow).width() >= 1200);
    }

    // Desktop 2 has a place for the window too, and its neighbors there make room.
    void hiddenLayoutAfterAnAnnounceOfAWindowOnBothDesktops()
    {
        HiddenWorld world;
        world.engine.reconcileWindowMemberships(kOther, [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = {1, 2};
            return span;
        });
        QCoreApplication::processEvents();
        world.hidden.clear();
        world.engine.windowOpened(kOther, kScreen, 1200, 0);
        QCoreApplication::processEvents();
        QCOMPARE(world.tiles(2), 3);
        QCOMPARE(world.hidden.count(), 1);
        const Frames sent = framesOf(world.hidden.at(0));
        QVERIFY(!sent.contains(kOther));
        QCOMPARE(sent.size(), 2);
        QVERIFY(sent.value(kWindow).width() + sent.value(kThird).width() <= 800);
    }

    // The desktop in view has a place for the window too.
    void newMinimumSizeOfAHandoffToAnotherDesktop()
    {
        HiddenWorld world;
        world.engine.windowOpened(QStringLiteral("org.example.app|4"), kScreen, 0, 0);
        world.engine.reconcileWindowMemberships(kWindow, [](const QString&) {
            PhosphorEngine::DesktopSpan span;
            span.known = true;
            span.desktops = {1, 2};
            return span;
        });
        QCoreApplication::processEvents();
        QCOMPARE(world.tiles(1), 2);
        PhosphorEngine::IPlacementEngine::HandoffContext handoff;
        handoff.windowId = kWindow;
        handoff.fromEngineId = QStringLiteral("snap");
        handoff.toScreenId = kScreen;
        handoff.toDesktop = 2;
        handoff.minSize = QSize(1200, 0);
        QSignalSpy tiled(&world.engine, &AutotileEngine::windowsTiled);
        world.engine.handoffReceive(handoff);
        QCoreApplication::processEvents();
        QVERIFY(!tiled.isEmpty());
        QVERIFY(framesOf(tiled.constLast()).value(kWindow).width() >= 1200);
    }

    // A client answers its new size with a larger minimum.
    void hiddenLayoutAfterANewMinimumSize()
    {
        HiddenWorld world;
        QSignalSpy tiled(&world.engine, &AutotileEngine::windowsTiled);
        world.engine.windowMinSizeUpdated(kWindow, 1200, 0);
        QCoreApplication::processEvents();
        QCOMPARE(tiled.count(), 0);
        QCOMPARE(world.hidden.count(), 1);
        const Frames sent = framesOf(world.hidden.at(0));
        QCOMPARE(sent.size(), 3);
        QVERIFY(sent.value(kWindow).width() >= 1200);
        QCOMPARE(world.framesInView(), sent);
    }

    void hiddenLayoutAfterASwap()
    {
        HiddenWorld world;
        QSignalSpy tiled(&world.engine, &AutotileEngine::windowsTiled);
        const QRect first = world.engine.lastManagedRect(kWindow);
        const QRect last = world.engine.lastManagedRect(kThird);
        world.engine.swapWindows(kWindow, kThird);
        QCoreApplication::processEvents();
        QCOMPARE(tiled.count(), 0);
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)).value(kThird), first);
        QCOMPARE(framesOf(world.hidden.at(0)).value(kWindow), last);
        world.engine.promoteToMaster(kWindow);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 2);
        QCOMPARE(framesOf(world.hidden.at(1)).value(kWindow), first);
    }

    // The gaps change while the desktop is in view with no tile.
    void hiddenLayoutOfADesktopThatWasEmpty()
    {
        HiddenWorld world;
        world.show(2);
        for (const QString& windowId : {kWindow, kOther, kThird}) {
            world.engine.windowClosed(windowId);
        }
        world.engine.config()->outerGap = 10;
        world.engine.retile(kScreen);
        world.show(1);
        PhosphorEngine::IPlacementEngine::HandoffContext handoff;
        handoff.windowId = kWindow;
        handoff.fromEngineId = QStringLiteral("snap");
        handoff.toScreenId = kScreen;
        handoff.toDesktop = 2;
        world.hidden.clear();
        world.engine.handoffReceive(handoff);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 1);
        QCOMPARE(framesOf(world.hidden.at(0)), (Frames{{kWindow, QRect(10, 10, 1980, 1180)}}));
    }

    // The settings of the new algorithm are not known on desktop 2 before it shows.
    void noHiddenLayoutAfterANewAlgorithm()
    {
        HiddenWorld world;
        world.engine.setAlgorithm(QStringLiteral("rows"));
        QCoreApplication::processEvents();
        world.hidden.clear();
        world.engine.windowClosed(kWindow);
        QCoreApplication::processEvents();
        QCOMPARE(world.hidden.count(), 0);
        QCOMPARE(world.framesInView().value(kOther), QRect(0, 0, 2000, 600));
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
