// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A tile that comes to or leaves a desktop that is not on screen. Nothing is
// laid out then, but placementChanged tells of it. A host that names the windows
// to leave out also gets the new layout of the desktop.

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorEngine/IPlacementEngine.h>
#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>

#include <QCoreApplication>
#include <QHash>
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

#include <algorithm>
#include <utility>

using PhosphorTileEngine::AutotileEngine;

// A name, so that a test in a unity build can hold these types in a lambda.
namespace AutotileBackground {

const QString kScreen = QStringLiteral("S1");
const QString kWindow = QStringLiteral("org.example.app|1");
const QString kOther = QStringLiteral("org.example.app|2");

class OneScreen final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT

public:
    QVector<PhosphorScreens::PhysicalScreen> screens() const override
    {
        QVector<PhosphorScreens::PhysicalScreen> out{primaryScreen()};
        for (const QString& extra : extraIds) {
            out.append(
                {.name = extra, .identifier = extra, .geometry = QRect(2000, 0, 2000, 1200), .qscreen = nullptr});
        }
        return out;
    }

    PhosphorScreens::PhysicalScreen primaryScreen() const override
    {
        return {.name = id, .identifier = id, .geometry = QRect(0, 0, 2000, 1200), .qscreen = nullptr};
    }

    QString id = kScreen;
    QStringList extraIds;
};

const QString kThird = QStringLiteral("org.example.app|3");

/// Equal columns from left to right, or equal rows.
class Stripes final : public PhosphorTiles::TilingAlgorithm
{
    Q_OBJECT

public:
    Stripes(Qt::Orientation orientation, QObject* parent, bool hasMemory = false)
        : TilingAlgorithm(parent)
        , m_orientation(orientation)
        , m_hasMemory(hasMemory)
    {
    }

    bool supportsMemory() const noexcept override
    {
        return m_hasMemory;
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
    bool m_hasMemory;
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

/// kWindow is on all desktops and alone on the screen. The screen shows desktop 2 with the tiles of desktop 1.
struct PinnedWorld : HiddenWorld
{
    PhosphorEngine::WindowRegistry windows;
    QString activity;
    QHash<QString, QSet<int>> desktopsOf;
    QHash<QString, QString> activityOf;
    bool pins = true;
    const PhosphorEngine::StickyPredicate sticky = [this](const QString& windowId) {
        return pins && windowId == kWindow;
    };

    /// @p isTuned: the user changed the ratio and the count of desktop 2 before its windows closed.
    explicit PinnedWorld(const QString& activity = QString(), bool isTuned = false)
        : activity(activity)
    {
        if (isTuned) {
            show(2);
            tune();
            show(1);
        }
        for (const QString& windowId : {kWindow, kOther, kThird}) {
            engine.windowClosed(windowId);
        }
        engine.setCurrentActivity(activity);
        engine.setWindowRegistry(&windows);
        report(kWindow, {});
        engine.windowOpened(kWindow, kScreen, 0, 0);
        QCoreApplication::processEvents();
        switchTo(2);
    }

    void tune()
    {
        engine.windowFocused(kWindow, kScreen);
        engine.increaseMasterRatio(0.1);
        engine.increaseMasterCount();
        QCoreApplication::processEvents();
    }

    [[nodiscard]] const PhosphorTiles::TilingState* state(int desktop)
    {
        return static_cast<const PhosphorTiles::TilingState*>(engine.stateForContext(kScreen, desktop, activity));
    }

    /// No desktop or no activity: on all of them.
    void report(const QString& windowId, const QSet<int>& desktops, const QString& ownActivity = QString())
    {
        desktopsOf.insert(windowId, desktops);
        activityOf.insert(windowId, ownActivity);
        PhosphorEngine::WindowMetadata metadata;
        metadata.appId = windowId.section(QLatin1Char('|'), 0, 0);
        metadata.isSticky = desktops.isEmpty();
        metadata.activity = ownActivity;
        QList<int> sorted(desktops.cbegin(), desktops.cend());
        std::ranges::sort(sorted);
        metadata.virtualDesktop = sorted.value(0);
        if (sorted.size() > 1) {
            metadata.virtualDesktops = sorted;
        }
        windows.upsert(windowId.section(QLatin1Char('|'), 1), metadata);
    }

    void openOnDesktop2(const QList<std::pair<QString, QSet<int>>>& opened, int minWidth = 0)
    {
        for (const auto& [windowId, desktops] : opened) {
            report(windowId, desktops);
            engine.windowOpened(windowId, kScreen, minWidth, 0);
        }
        QCoreApplication::processEvents();
    }

    /// The steps of a host at a switch.
    void switchTo(int desktop, bool isTiling = true)
    {
        engine.updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Acquire);
        engine.setCurrentDesktopForScreen(kScreen, desktop);
        engine.updateStickyScreenPins(sticky, PhosphorEngine::StickyPinPhase::Release);
        engine.setAutotileScreens(isTiling ? QSet<QString>{kScreen} : QSet<QString>{});
        engine.reconcileDesktopMemberships(kScreen, [this](const QString& windowId) {
            PhosphorEngine::DesktopSpan span;
            span.desktops = desktopsOf.value(windowId);
            span.sticky = span.desktops.isEmpty();
            span.known = desktopsOf.contains(windowId);
            span.activity = activityOf.value(windowId);
            return span;
        });
        QCoreApplication::processEvents();
    }
};

/// Two columns of the screen.
Frames halves(const QString& left, const QString& right)
{
    return {{left, QRect(0, 0, 1000, 1200)}, {right, QRect(1000, 0, 1000, 1200)}};
}

} // namespace AutotileBackground

using namespace AutotileBackground;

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

    // A window on all desktops is alone on the screen, so desktop 1 holds the tiles of each desktop. A window that
    // opens on desktop 2 then has its tile there after the next switch.
    void pinThatEnds_givesAWindowItsDesktop_data()
    {
        QTest::addColumn<int>("shown"); // after desktop 2
        QTest::addColumn<QSet<int>>("desktops"); // of the second window
        QTest::addColumn<bool>("isFloat");
        QTest::addColumn<bool>("isTiling"); // the desktop that shows then
        QTest::newRow("back to the first desktop") << 1 << QSet<int>{2} << false << true;
        QTest::newRow("to a third desktop") << 3 << QSet<int>{2} << false << true;
        QTest::newRow("a window that the user floats") << 1 << QSet<int>{2} << true << true;
        QTest::newRow("a window on both desktops") << 1 << QSet<int>{1, 2} << false << true;
        QTest::newRow("to a third desktop without tiles") << 3 << QSet<int>{2} << false << false;
        QTest::newRow("back to the first desktop without tiles") << 1 << QSet<int>{2} << false << false;
    }
    void pinThatEnds_givesAWindowItsDesktop()
    {
        QFETCH(int, shown);
        QFETCH(QSet<int>, desktops);
        QFETCH(bool, isFloat);
        QFETCH(bool, isTiling);
        PinnedWorld world;
        world.openOnDesktop2({{kOther, desktops}});
        if (isFloat) {
            world.engine.setWindowFloat(kOther, true);
            QCoreApplication::processEvents();
        }

        QSignalSpy released(&world.engine, &AutotileEngine::windowsReleased);
        world.switchTo(shown, isTiling);
        QCOMPARE(world.engine.stickyPinnedDesktopForScreen(kScreen), 0);
        const PhosphorEngine::IPlacementState* const own = world.engine.stateForContext(kScreen, 2, {});
        QVERIFY(own);
        QVERIFY(own->containsWindow(kWindow) && own->containsWindow(kOther));
        QCOMPARE(own->isFloating(kOther), isFloat);
        const PhosphorEngine::IPlacementState* const inView = world.engine.stateForContext(kScreen, shown, {});
        if (!isTiling) {
            // The window does not go to the mode of a desktop where it is not.
            QCOMPARE(released.count(), 1);
            QCOMPARE(released.at(0).at(0).toStringList(), QStringList{kWindow});
            return;
        }
        QCOMPARE(released.count(), 0);
        QVERIFY(inView);
        QCOMPARE(inView->containsWindow(kOther), desktops.contains(shown));
        QCOMPARE(world.tiles(shown), desktops.contains(shown) ? 2 : 1);

        // The desktop out of view gets its layout.
        world.hidden.clear();
        world.engine.windowClosed(kWindow);
        QCoreApplication::processEvents();
        if (!isFloat && desktops.size() == 1) {
            QCOMPARE(world.hidden.count(), 1);
            QCOMPARE(framesOf(world.hidden.at(0)), (Frames{{kOther, QRect(0, 0, 2000, 1200)}}));
        }
    }

    // Two columns fill the screen, so the third window has no room. The copy keeps that, and no tile moves.
    void pinThatEnds_keepsWhatFits()
    {
        PinnedWorld world;
        world.engine.windowMinSizeUpdated(kWindow, 900, 0);
        world.openOnDesktop2({{kOther, {2}}, {kThird, {2}}}, 900);
        QCOMPARE(world.tiles(1), 2); // the pinned desktop
        const QRect frame = world.engine.lastManagedRect(kOther);
        QVERIFY(frame.width() >= 900);
        world.hidden.clear();
        world.switchTo(1);
        QCOMPARE(world.tiles(2), 2);
        QCOMPARE(world.engine.lastManagedRect(kOther), frame);
        for (const QList<QVariant>& batch : std::as_const(world.hidden)) {
            QCOMPARE(framesOf(batch).value(kOther, frame), frame);
        }

        // The third window does not get a tile for a moment when the desktop shows. That would drop the split ratios.
        QVERIFY(world.state(2)->isFloating(kThird));
        world.pins = false;
        QSignalSpy floats(world.state(2), &PhosphorTiles::TilingState::floatingChanged);
        world.switchTo(2);
        world.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(world.tiles(2), 2);
        for (const QList<QVariant>& change : std::as_const(floats)) {
            QVERIFY(change.first().toString() != kThird);
        }
    }

    // Only a value that the user chose comes back after a time without tiles. The copy takes the choice along, and a
    // choice from before does not become one for the values of the copy.
    void pinThatEnds_copiesTheTuning_data()
    {
        QTest::addColumn<bool>("isTuned");
        QTest::newRow("tuned under the pin") << true;
        QTest::newRow("tuned before the pin") << false;
    }
    void pinThatEnds_copiesTheTuning()
    {
        QFETCH(bool, isTuned);
        PinnedWorld world(QString(), !isTuned);
        QVERIFY(world.state(1));
        const qreal ratio = world.state(1)->splitRatio();
        const int count = world.state(1)->masterCount();
        if (isTuned) {
            world.tune();
            QVERIFY(world.state(1)->splitRatio() > ratio);
            QCOMPARE(world.state(1)->masterCount(), count + 1);
        }
        world.openOnDesktop2({{kOther, {2}}});
        world.switchTo(1);
        QVERIFY(world.state(2));
        const qreal copiedRatio = world.state(2)->splitRatio();
        const int copiedCount = world.state(2)->masterCount();
        QCOMPARE(copiedRatio, isTuned ? ratio + 0.1 : ratio);
        QCOMPARE(copiedCount, isTuned ? count + 1 : count);

        world.switchTo(2);
        world.engine.setAutotileScreens({});
        world.engine.config()->splitRatio = 0.75;
        world.engine.config()->masterCount = 4;
        world.engine.setAutotileScreens({kScreen});
        world.engine.windowOpened(kOther, kScreen, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(world.state(2) && world.state(2)->containsWindow(kOther));
        QCOMPARE(world.state(2)->splitRatio(), isTuned ? copiedRatio : 0.75);
        QCOMPARE(world.state(2)->masterCount(), isTuned ? copiedCount : 4);
    }

    // Desktop 2 stopped tiling once, and its split tree waits for it. The tree of the copy is newer.
    void pinThatEnds_keepsTheNewSplitTree()
    {
        PinnedWorld world;
        world.registry.registerAlgorithm(QStringLiteral("tree"),
                                         new Stripes(Qt::Horizontal, &world.registry, /*hasMemory=*/true));
        world.engine.config()->algorithmId = QStringLiteral("tree");
        world.engine.setAlgorithm(QStringLiteral("tree"));
        world.openOnDesktop2({{kOther, {2}}});
        world.switchTo(1);
        world.switchTo(2);
        const auto ratio = [&world](int desktop) {
            const auto* const state = world.state(desktop);
            const PhosphorTiles::SplitTree* const tree = state ? state->splitTree() : nullptr;
            return tree ? tree->splitRatio(tree->rootHandle()) : 0.0;
        };
        QVERIFY(ratio(2) > 0.0);
        QVERIFY(ratio(2) < 0.7);
        world.engine.setAutotileScreens({});

        world.switchTo(1);
        world.engine.windowOpened(kWindow, kScreen, 0, 0);
        QCoreApplication::processEvents();
        world.switchTo(2);
        QCOMPARE(world.engine.stickyPinnedDesktopForScreen(kScreen), 1);
        world.engine.windowOpened(kOther, kScreen, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(world.state(1)->splitTree());
        world.state(1)->splitTree()->resizeSplit(kOther, 0.7);
        QCOMPARE(ratio(1), 0.7);
        world.switchTo(1);
        QCOMPARE(ratio(2), 0.7);
        world.switchTo(2);
        world.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(ratio(2), 0.7);
    }

    // A rule tiles desktop 2 from two windows on. The copy has them.
    void pinThatEnds_countsTheWindowsOfTheCopy_data()
    {
        QTest::addColumn<int>("least");
        QTest::newRow("enough windows") << 2;
        QTest::newRow("too few windows") << 3;
    }
    void pinThatEnds_countsTheWindowsOfTheCopy()
    {
        QFETCH(int, least);
        PinnedWorld world;
        world.openOnDesktop2({{kOther, {2}}});
        world.engine.setContextModeResolver([&world, least](const QString&, int desktop, const QString&) {
            return desktop != 2 || world.tiles(2) >= least;
        });
        world.switchTo(1);
        QCOMPARE(world.engine.stickyPinnedDesktopForScreen(kScreen), 0);
        QCOMPARE(world.tiles(2), least == 2 ? 2 : 0);
    }

    // The window went to desktop 2 of another activity, so desktop 2 of this one has nothing to get.
    void pinThatEnds_leavesOtherActivitiesAlone()
    {
        PinnedWorld world(QStringLiteral("work"));
        world.openOnDesktop2({{kOther, {2}}});
        world.report(kOther, {2}, QStringLiteral("home"));
        QSignalSpy copied(&world.engine, &AutotileEngine::pinnedStateCopied);
        world.switchTo(1);
        QCOMPARE(world.engine.stickyPinnedDesktopForScreen(kScreen), 0);
        QCOMPARE(copied.count(), 0);
        QVERIFY(!world.state(2) || !world.state(2)->containsWindow(kWindow));
    }

    // Another screen switches while the user drags a window over this one. The windows of a preview are not in their
    // places, so the pin stays until the drag ends.
    void pinOfAScreenWithADragStays()
    {
        PinnedWorld world;
        world.openOnDesktop2({{kOther, {2}}});
        QVERIFY(world.engine.beginDragInsertPreview(kOther, kScreen));
        world.engine.updateStickyScreenPins(world.sticky, PhosphorEngine::StickyPinPhase::Release);
        QCOMPARE(world.engine.stickyPinnedDesktopForScreen(kScreen), 1);
        world.engine.cancelDragInsertPreview();
        world.engine.updateStickyScreenPins(world.sticky, PhosphorEngine::StickyPinPhase::Release);
        QCOMPARE(world.engine.stickyPinnedDesktopForScreen(kScreen), 0);
        QCOMPARE(world.tiles(2), 2);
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

    // Partial readoptParked into grants followed by a second parkOutput must preserve
    // the window that stayed pending in the older park, including its order, float state,
    // and minimum size.
    void partialReadoptThenSecondParkPreservesPendingWindow()
    {
        World world;
        // Desktop 2 has kWindow and kOther. Add kThird, float kOther with a minimum size,
        // and switch back to desktop 1.
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        world.engine.windowOpened(kThird, kScreen, 0, 0);
        world.engine.setWindowFloat(kOther, true);
        world.engine.windowMinSizeUpdated(kOther, 400, 300);
        QCoreApplication::processEvents();
        world.engine.setCurrentDesktopForScreen(kScreen, 1);
        QCoreApplication::processEvents();

        world.engine.setContextModeResolver([](const QString& screenId, int desktop, const QString&) {
            return screenId == kScreen && desktop == 2;
        });

        // First absence: park all three windows on desktop 2 and prune states.
        const QStringList firstParked = world.engine.parkOutput(kScreen);
        QVERIFY(firstParked.contains(kWindow));
        QVERIFY(firstParked.contains(kOther));
        QVERIFY(firstParked.contains(kThird));
        world.engine.pruneStatesForRemovedScreen(kScreen);

        // Return while screen is not tiling in view: readopt only kWindow into grants.
        // kOther and kThird stay pending in the prior park.
        world.engine.setAutotileScreens({});
        QVERIFY(world.engine.readoptParked(kWindow, kScreen, kScreen));
        QVERIFY(!world.engine.hasParked(kWindow, kScreen));
        QVERIFY(world.engine.hasParked(kOther, kScreen));
        QVERIFY(world.engine.hasParked(kThird, kScreen));

        // Second absence before kOther and kThird readopt: parkOutput merges the grant
        // for kWindow with the prior park holding kOther and kThird.
        const QStringList secondParked = world.engine.parkOutput(kScreen);
        QVERIFY(secondParked.contains(kWindow));
        QVERIFY(world.engine.hasParked(kWindow, kScreen));
        QVERIFY(world.engine.hasParked(kOther, kScreen));
        QVERIFY(world.engine.hasParked(kThird, kScreen));

        // Return on desktop 2 in autotile mode and readopt in reverse order.
        world.engine.setCurrentDesktopForScreen(kScreen, 2);
        world.engine.setAutotileScreens({kScreen});
        QVERIFY(world.engine.readoptParked(kThird, kScreen, kScreen));
        QVERIFY(world.engine.readoptParked(kOther, kScreen, kScreen));
        QVERIFY(world.engine.readoptParked(kWindow, kScreen, kScreen));
        // managedWindowOrder excludes genuine floats (kOther). Unfloating kOther restores
        // its exact middle position in the tiled order.
        QCOMPARE(world.engine.managedWindowOrder(kScreen), QStringList({kWindow, kThird}));
        const PhosphorEngine::IPlacementState* const state = world.engine.stateForContext(kScreen, 2, {});
        QVERIFY(state);
        QVERIFY(state->isFloating(kOther));
        QVERIFY(!state->isFloating(kWindow));
        QVERIFY(!state->isFloating(kThird));
        QCOMPARE(world.engine.windowMinimumSize(kOther), QSize(400, 300));
        world.engine.setWindowFloat(kOther, false);
        QCOMPARE(world.engine.managedWindowOrder(kScreen), QStringList({kWindow, kOther, kThird}));
    }

    // A granted parked place consumed via strict-seed (setAutotileScreens) or Tier 1
    // (windowOpened with a pending initial order) must preserve both a granted floating
    // window and a granted user-tiled window that matches a float rule.
    void grantedPlaceHonorsFloatAndTileViaSeedAndTier1()
    {
        for (const bool useStrictSeed : {true, false}) {
            World world;
            // kWindow matches a float rule, yet starts tiled on desktop 2 (user-tiled).
            // kOther is explicitly floated on desktop 2, and kThird is a regular tile.
            world.engine.setCurrentDesktopForScreen(kScreen, 2);
            world.engine.windowOpened(kThird, kScreen, 0, 0);
            world.engine.setWindowFloat(kOther, true);
            QCoreApplication::processEvents();
            world.engine.setFloatPredicate([](const QString& id, const QString&) {
                return id == kWindow;
            });
            world.engine.setCurrentDesktopForScreen(kScreen, 1);
            QCoreApplication::processEvents();

            world.engine.setContextModeResolver([](const QString& screenId, int desktop, const QString&) {
                return screenId == kScreen && desktop == 2;
            });

            // Disconnect: park desktop 2 and prune states.
            const QStringList parked = world.engine.parkOutput(kScreen);
            QVERIFY(parked.contains(kWindow));
            QVERIFY(parked.contains(kOther));
            QVERIFY(parked.contains(kThird));
            world.engine.pruneStatesForRemovedScreen(kScreen);

            // Reconnect while screen is not tiling in view: readopt all three into grants.
            world.engine.setAutotileScreens({});
            QVERIFY(world.engine.readoptParked(kWindow, kScreen, kScreen));
            QVERIFY(world.engine.readoptParked(kOther, kScreen, kScreen));
            QVERIFY(world.engine.readoptParked(kThird, kScreen, kScreen));

            // Return to desktop 2 and consume the grants either via strict-seed
            // (context.cpp) or via Tier 1 pending order on windowOpened (insert.cpp).
            world.engine.setCurrentDesktopForScreen(kScreen, 2);
            if (useStrictSeed) {
                world.engine.setInitialWindowOrder(kScreen, {kWindow, kOther, kThird});
                world.engine.setAutotileScreens({kScreen});
                QCoreApplication::processEvents();
            } else {
                world.engine.setAutotileScreens({kScreen});
                world.engine.setInitialWindowOrder(kScreen, {kWindow, kOther, kThird});
                world.engine.windowOpened(kWindow, kScreen, 0, 0);
                world.engine.windowOpened(kOther, kScreen, 0, 0);
                world.engine.windowOpened(kThird, kScreen, 0, 0);
                QCoreApplication::processEvents();
            }

            const PhosphorEngine::IPlacementState* const state = world.engine.stateForContext(kScreen, 2, {});
            QVERIFY(state);
            QVERIFY2(state->isFloating(kOther),
                     useStrictSeed ? "strict-seed must keep granted floating window floating"
                                   : "Tier 1 must keep granted floating window floating");
            QVERIFY2(!state->isFloating(kWindow),
                     useStrictSeed ? "strict-seed must keep granted user-tiled float-ruled window tiled"
                                   : "Tier 1 must keep granted user-tiled float-ruled window tiled");
            QVERIFY(!state->isFloating(kThird));
            world.engine.setFloatPredicate({});
        }
    }

    // applyDesktopRemap must move live and stateless waitingShares, stashedShares,
    // and memoryResetEpoch once without double-remapping or deleting live entries.
    void desktopRemapPreservesLiveAndStatelessSplitMemory()
    {
        const QString otherScreen = QStringLiteral("S0");
        OneScreen source;
        source.extraIds = {otherScreen};
        PhosphorScreens::ScreenManager screens(
            PhosphorScreens::ScreenManager::Config{.physicalScreenSource = &source, .useGeometrySensors = false});
        screens.start();
        PhosphorTiles::AlgorithmRegistry registry;
        registry.registerAlgorithm(QStringLiteral("memory"), new Stripes(Qt::Horizontal, &registry, true));
        registry.registerAlgorithm(QStringLiteral("plain"), new Stripes(Qt::Horizontal, &registry, false));

        AutotileEngine engine(nullptr, nullptr, &screens, &registry);
        engine.setAlgorithm(QStringLiteral("memory"));
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({kScreen});

        const QString d2a = QStringLiteral("org.example.app|d2a");
        const QString d2b = QStringLiteral("org.example.app|d2b");
        const QString d2c = QStringLiteral("org.example.app|d2c");
        const QString d3a = QStringLiteral("org.example.app|d3a");
        const QString d3b = QStringLiteral("org.example.app|d3b");
        const QString d4a = QStringLiteral("org.example.app|d4a");
        const QString d4b = QStringLiteral("org.example.app|d4b");

        // Seed desktop 2 (ratio 0.7) and desktop 3 (ratio 0.65) on kScreen.
        engine.setCurrentDesktopForScreen(kScreen, 2);
        engine.windowOpened(d2a, kScreen, 0, 0);
        engine.windowOpened(d2b, kScreen, 0, 0);
        QCoreApplication::processEvents();
        auto* s2 = engine.tilingStateForScreen(kScreen);
        QVERIFY(s2 && s2->splitTree());
        QVERIFY(s2->splitTree()->resizeSplitHandle(s2->splitTree()->rootHandle(), 0.7));

        engine.setCurrentDesktopForScreen(kScreen, 3);
        engine.windowOpened(d3a, kScreen, 0, 0);
        engine.windowOpened(d3b, kScreen, 0, 0);
        QCoreApplication::processEvents();
        auto* s3 = engine.tilingStateForScreen(kScreen);
        QVERIFY(s3 && s3->splitTree());
        QVERIFY(s3->splitTree()->resizeSplitHandle(s3->splitTree()->rootHandle(), 0.65));

        // Seed desktop 4 (ratio 0.8) on otherScreen so it parks under otherScreen.
        engine.setAutotileScreens({kScreen, otherScreen});
        engine.setCurrentDesktopForScreen(otherScreen, 4);
        engine.windowOpened(d4a, otherScreen, 0, 0);
        engine.windowOpened(d4b, otherScreen, 0, 0);
        QCoreApplication::processEvents();
        auto* s4Other = engine.tilingStateForScreen(otherScreen);
        QVERIFY(s4Other && s4Other->splitTree());
        QVERIFY(s4Other->splitTree()->resizeSplitHandle(s4Other->splitTree()->rootHandle(), 0.8));

        // Park both outputs and prune their states.
        engine.parkOutput(kScreen);
        engine.pruneStatesForRemovedScreen(kScreen);
        engine.parkOutput(otherScreen);
        engine.pruneStatesForRemovedScreen(otherScreen);
        engine.setAutotileScreens({kScreen});

        // Desktop 2: live state with waitingShares for d2a (0.7).
        engine.setCurrentDesktopForScreen(kScreen, 2);
        bool desktop3Autotile = false;
        engine.setContextModeResolver([&desktop3Autotile](const QString& sid, int desktop, const QString&) {
            if (sid == kScreen && desktop == 3) {
                return desktop3Autotile;
            }
            return sid == kScreen;
        });
        QVERIFY(engine.readoptParked(d2a, kScreen, kScreen));

        // Desktop 3: stateless stashedShares for d3a and d3b (0.65) while non-autotile.
        QVERIFY(!engine.readoptParked(d3a, kScreen, kScreen));
        QVERIFY(!engine.readoptParked(d3b, kScreen, kScreen));

        // Desktop 4 on kScreen: switch to non-memory and back, then release so memoryResetEpoch is stateless.
        engine.setCurrentDesktopForScreen(kScreen, 4);
        engine.applyPerScreenConfig(kScreen, {{QStringLiteral("Algorithm"), QStringLiteral("plain")}});
        engine.applyPerScreenConfig(kScreen, {{QStringLiteral("Algorithm"), QStringLiteral("memory")}});
        engine.setCurrentDesktopForScreen(kScreen, 2);
        engine.releaseHiddenContext({kScreen, 4, {}});

        // Step 1: Remove desktop 1 (2 -> 1 live waitingShares, 3 -> 2 stateless stashedShares, 4 -> 3 stateless epoch).
        engine.remapDesktops(PhosphorEngine::DesktopRemap::removal(1, 4));
        // Step 2: Swap desktops 1 and 2 (1 -> 2 live waitingShares, 2 -> 1 stateless stashedShares, 3 -> 3 epoch).
        engine.remapDesktops(
            PhosphorEngine::DesktopRemap::fromIds({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")},
                                                  {QStringLiteral("b"), QStringLiteral("a"), QStringLiteral("c")}));

        // Verify live waitingShares moved 2 -> 1 -> 2 without deletion or double-remapping.
        engine.setCurrentDesktopForScreen(kScreen, 2);
        engine.windowOpened(d2c, kScreen, 0, 0);
        QCoreApplication::processEvents();
        const auto* const afterD2 = engine.tilingStateForScreen(kScreen);
        QVERIFY(afterD2 && afterD2->splitTree());
        QCOMPARE(afterD2->splitTree()->splitRatio(afterD2->splitTree()->rootHandle()), 0.7);

        // Verify stateless stashedShares moved 3 -> 2 -> 1 cleanly.
        desktop3Autotile = true;
        engine.setCurrentDesktopForScreen(kScreen, 1);
        engine.windowOpened(d3a, kScreen, 0, 0);
        engine.windowOpened(d3b, kScreen, 0, 0);
        QCoreApplication::processEvents();
        const auto* const afterD1 = engine.tilingStateForScreen(kScreen);
        QVERIFY(afterD1 && afterD1->splitTree());
        QCOMPARE(afterD1->splitTree()->splitRatio(afterD1->splitTree()->rootHandle()), 0.65);

        // Verify stateless memoryResetEpoch moved 4 -> 3 and still expires pre-reset shares from otherScreen.
        engine.setCurrentDesktopForScreen(kScreen, 3);
        QVERIFY(engine.readoptParked(d4a, otherScreen, kScreen));
        QVERIFY(engine.readoptParked(d4b, otherScreen, kScreen));
        QCoreApplication::processEvents();
        const auto* const afterD3 = engine.tilingStateForScreen(kScreen);
        QVERIFY(afterD3 && afterD3->splitTree());
        QCOMPARE(afterD3->splitTree()->splitRatio(afterD3->splitTree()->rootHandle()), 0.5);
    }

    // Toggle-off teardown clears appliedDepths along with waitingShares.
    // desktopsWithActiveState drops the torn-down desktop and re-enabling drops stale depths.
    void toggleOffAfterPartialReturnClearsAppliedDepths()
    {
        const QString otherScreen = QStringLiteral("S0");
        OneScreen source;
        source.extraIds = {otherScreen};
        PhosphorScreens::ScreenManager screens(
            PhosphorScreens::ScreenManager::Config{.physicalScreenSource = &source, .useGeometrySensors = false});
        screens.start();
        PhosphorTiles::AlgorithmRegistry registry;
        registry.registerAlgorithm(QStringLiteral("memory"), new Stripes(Qt::Horizontal, &registry, true));

        AutotileEngine engine(nullptr, nullptr, &screens, &registry);
        engine.setAlgorithm(QStringLiteral("memory"));
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({kScreen, otherScreen});

        // Toggle off a disconnected output after a partial return.
        // desktopsWithActiveState must not retain desktop 3 through stale appliedDepths.
        const QString a0 = QStringLiteral("org.example.app|a0");
        const QString a1 = QStringLiteral("org.example.app|a1");
        const QString a2 = QStringLiteral("org.example.app|a2");
        engine.setCurrentDesktopForScreen(otherScreen, 3);
        engine.windowOpened(a0, otherScreen, 0, 0);
        engine.windowOpened(a1, otherScreen, 0, 0);
        engine.windowOpened(a2, otherScreen, 0, 0);
        QCoreApplication::processEvents();
        auto* const sOther = engine.tilingStateForScreen(otherScreen);
        QVERIFY(sOther && sOther->splitTree());
        const auto otherRoot = sOther->splitTree()->rootHandle();
        QVERIFY(sOther->splitTree()->resizeSplitHandle(otherRoot, 0.7));
        QVERIFY(sOther->splitTree()->resizeSplitHandle(sOther->splitTree()->secondChild(otherRoot), 0.3));

        engine.parkOutput(otherScreen);
        engine.pruneStatesForRemovedScreen(otherScreen);
        engine.setCurrentDesktopForScreen(otherScreen, 3);

        QVERIFY(engine.readoptParked(a1, otherScreen, otherScreen));
        QVERIFY(engine.readoptParked(a2, otherScreen, otherScreen));
        QCoreApplication::processEvents();
        QVERIFY(engine.tilingStateForScreen(otherScreen));
        engine.dropParked(a0, otherScreen, 3, {});
        QCoreApplication::processEvents();

        source.extraIds.clear();
        screens.stop();
        screens.start();
        engine.setAutotileScreens({kScreen});
        QCoreApplication::processEvents();
        QVERIFY(!engine.desktopsWithActiveState().contains(3));

        // Toggle off and re-enable a live output after a partial return.
        // The re-enabled context must not inherit stale appliedDepths from the torn-down state.
        const QString w0 = QStringLiteral("org.example.app|w0");
        const QString w1 = QStringLiteral("org.example.app|w1");
        const QString w2 = QStringLiteral("org.example.app|w2");
        const QString w3 = QStringLiteral("org.example.app|w3");
        engine.setCurrentDesktopForScreen(kScreen, 2);
        engine.windowOpened(w0, kScreen, 0, 0);
        engine.windowOpened(w1, kScreen, 0, 0);
        engine.windowOpened(w2, kScreen, 0, 0);
        engine.windowOpened(w3, kScreen, 0, 0);
        QCoreApplication::processEvents();
        auto* const sLive = engine.tilingStateForScreen(kScreen);
        QVERIFY(sLive && sLive->splitTree());
        const auto liveRoot = sLive->splitTree()->rootHandle();
        const auto liveN1 = sLive->splitTree()->secondChild(liveRoot);
        const auto liveN2 = sLive->splitTree()->secondChild(liveN1);
        QVERIFY(sLive->splitTree()->resizeSplitHandle(liveRoot, 0.7));
        QVERIFY(sLive->splitTree()->resizeSplitHandle(liveN1, 0.3));
        QVERIFY(sLive->splitTree()->resizeSplitHandle(liveN2, 0.6));

        engine.parkOutput(kScreen);
        engine.pruneStatesForRemovedScreen(kScreen);
        engine.setCurrentDesktopForScreen(kScreen, 2);

        // Partial return of w2 and w3 records depth 2 in appliedDepths while w0 and w1 stay parked.
        QVERIFY(engine.readoptParked(w2, kScreen, kScreen));
        QVERIFY(engine.readoptParked(w3, kScreen, kScreen));
        QCoreApplication::processEvents();
        QVERIFY(engine.tilingStateForScreen(kScreen));

        engine.setAutotileScreens({});
        QCoreApplication::processEvents();
        engine.setAutotileScreens({kScreen});
        engine.windowOpened(w2, kScreen, 0, 0);
        engine.windowOpened(w3, kScreen, 0, 0);
        QCoreApplication::processEvents();

        // Re-adopting w1 splits w2 at depth 1. Without stale appliedDepths for w2 and w3,
        // w1 stays in firstChild(root) instead of lifting to wrap both leaves.
        QVERIFY(engine.readoptParked(w1, kScreen, kScreen));
        QCoreApplication::processEvents();
        const auto* const after = engine.tilingStateForScreen(kScreen);
        QVERIFY(after && after->splitTree());
        const auto* const tree = after->splitTree();
        const auto root = tree->rootHandle();
        QVERIFY(!tree->isLeaf(tree->firstChild(root)));
        QCOMPARE(tree->windowId(tree->firstChild(tree->firstChild(root))), w1);
        QCOMPARE(tree->windowId(tree->secondChild(tree->firstChild(root))), w2);
        QCOMPARE(tree->windowId(tree->secondChild(root)), w3);
    }
};

QTEST_GUILESS_MAIN(TestAutotileBackground)
#include "test_autotile_background.moc"
