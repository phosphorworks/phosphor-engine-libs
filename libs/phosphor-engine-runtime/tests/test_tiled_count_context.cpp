// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/// A rule on the number of tiled windows uses the count of the desktop that
/// the registry is asked about, and not the count of the desktop in view.

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SnapService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/WindowTypeEnum.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorWorkspaces/IActivityBackend.h>
#include <PhosphorWorkspaces/IVirtualDesktopBackend.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <memory>

namespace TiledCountContextTest {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
using Mode = PhosphorZones::AssignmentEntry::Mode;
namespace MetaKey = PhosphorProtocol::Service::WindowMetadataKey;

const QString kScreen = QStringLiteral("Acme:DisplayA:1001");
const QString kFewTiles = QStringLiteral("bsp");
const QString kManyTiles = QStringLiteral("master-stack");

class OneScreenSource final : public IPhysicalScreenSource
{
    Q_OBJECT
public:
    QVector<PhysicalScreen> screens() const override
    {
        return {primaryScreen()};
    }
    PhysicalScreen primaryScreen() const override
    {
        return PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = kScreen,
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
    }
};

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }
    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow*,
                                                            const PhosphorLayer::TransportAttachArgs&) override
    {
        return nullptr;
    }
    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback) override
    {
        return 1;
    }
    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

class FixedDesktopBackend final : public PhosphorWorkspaces::IVirtualDesktopBackend
{
public:
    explicit FixedDesktopBackend(int count)
    {
        for (int i = 1; i <= count; ++i) {
            m_snapshot.desktops.append(PhosphorWorkspaces::DesktopEntry{.position = i - 1,
                                                                        .id = QStringLiteral("desktop-%1").arg(i),
                                                                        .name = QStringLiteral("Desktop %1").arg(i)});
        }
        m_snapshot.currentId = QStringLiteral("desktop-1");
        m_snapshot.rows = 1;
    }
    bool connectToSource() override
    {
        return true;
    }
    bool isReachable() const override
    {
        return true;
    }
    void subscribe() override
    {
    }
    void unsubscribe() override
    {
    }
    std::optional<Snapshot> readSnapshot() override
    {
        return m_snapshot;
    }
    void readSnapshotAsync(SnapshotCallback done) override
    {
        if (done) {
            done(std::optional<Snapshot>(m_snapshot));
        }
    }
    void setCurrentDesktop(const QString& id) override
    {
        m_snapshot.currentId = id;
        Q_EMIT currentChanged(id);
    }
    void createDesktop(uint, const QString&, AnswerCallback done) override
    {
        if (done) {
            done(false);
        }
    }
    void removeDesktop(const QString&, AnswerCallback done) override
    {
        if (done) {
            done(false);
        }
    }
    void setDesktopName(const QString&, const QString&) override
    {
    }

private:
    Snapshot m_snapshot;
};

class FakeActivityBackend final : public PhosphorWorkspaces::IActivityBackend
{
    Q_OBJECT
public:
    explicit FakeActivityBackend(QStringList activities, QObject* parent = nullptr)
        : PhosphorWorkspaces::IActivityBackend(parent)
        , m_activities(std::move(activities))
        , m_current(m_activities.isEmpty() ? QString() : m_activities.first())
    {
    }

    void connectToSource() override
    {
    }

    bool isRunning() const override
    {
        return true;
    }

    QString currentActivity() const override
    {
        return m_current;
    }

    QStringList activities() const override
    {
        return m_activities;
    }

    QString activityName(const QString& activityId) const override
    {
        return activityId;
    }

    QString activityIcon(const QString&) const override
    {
        return {};
    }

    void setCurrentActivityNow(const QString& activityId)
    {
        if (m_current == activityId) {
            return;
        }
        m_current = activityId;
        Q_EMIT currentActivityChanged(activityId);
    }

private:
    QStringList m_activities;
    QString m_current;
};

struct World
{
    FakeActivityBackend* activities = nullptr;
    std::unique_ptr<EngineRuntime> runtime;
    bool started = false;
    QString algorithmAtSwitch;

    explicit World(const QStringList& activityIds = {})
    {
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<OneScreenSource>();
        platform.desktops = std::make_unique<FixedDesktopBackend>(3);
        if (!activityIds.isEmpty()) {
            auto backend = std::make_unique<FakeActivityBackend>(activityIds);
            activities = backend.get();
            platform.activities = std::move(backend);
        }
        platform.useGeometrySensors = false;
        platform.discoverModePlugins = true;
        platform.hostCapabilities = {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                                     QStringLiteral("drag-insert")};
#ifdef PHOSPHOR_CORE_MODE_PLUGIN_DIR
        platform.pluginSearchDirs = {QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR)};
#else
        platform.modePlugins = EngineRuntime::defaultBuiltInModePlugins();
#endif
        runtime = std::make_unique<EngineRuntime>(std::move(platform));
    }

    ~World()
    {
        if (started) {
            runtime->stop();
        }
    }

    bool start()
    {
        if (!runtime->init()) {
            return false;
        }
        // This slot is older than the ones of the runtime, so it runs before the
        // engines go to the new desktop.
        QObject::connect(runtime->virtualDesktopManager(),
                         &PhosphorWorkspaces::VirtualDesktopManager::screenDesktopChanged, runtime.get(),
                         [this](const QString&, int desktop) {
                             algorithmAtSwitch = algorithm(desktop);
                         });
        runtime->start();
        started = true;
        runtime->settings()->setScrollingEnabled(true);
        runtime->windowTracker()->seedScreenDesktop(kScreen, 1);
        return runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
    }

    void assign(int desktop, Mode mode, const QString& activity = QString()) const
    {
        PhosphorZones::AssignmentEntry entry;
        entry.mode = mode;
        entry.tilingAlgorithm = kFewTiles;
        runtime->layoutManager()->setAssignmentEntryDirect(kScreen, desktop, activity, entry);
        QCoreApplication::processEvents();
    }

    /// Two tiled windows or more give @p type the value @p value in @p param.
    bool addRuleForTwoTiles(QLatin1StringView type, QLatin1StringView param, const QString& value) const
    {
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Two tiles or more");
        rule.enabled = true;
        rule.priority = 1000000;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorEngineRules::MatchField::TiledWindowCount,
                                                              PhosphorRules::Operator::GreaterThan, 1);
        PhosphorRules::RuleAction action;
        action.type = QString(type);
        action.params = QJsonObject{{QString(param), value}};
        rule.actions.append(action);
        const bool added = runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact)));
        QCoreApplication::processEvents();
        return added;
    }

    bool addAlgorithmRule() const
    {
        return addRuleForTwoTiles(PhosphorEngineRules::ActionType::SetTilingAlgorithm,
                                  PhosphorEngineRules::ActionParam::Algorithm, kManyTiles);
    }

    void show(int desktop) const
    {
        runtime->virtualDesktopManager()->updateScreenDesktop(kScreen, desktop);
        QCoreApplication::processEvents();
    }

    /// An empty @p activity puts the window on every activity.
    QString open(const QString& instanceId, int desktop, const QString& activity = QString()) const
    {
        const QString appId = QStringLiteral("org.example.app");
        QVariantMap extended;
        extended.insert(QString(MetaKey::IsMinimized), false);
        extended.insert(QString(MetaKey::Width), 800);
        extended.insert(QString(MetaKey::Height), 600);
        extended.insert(QString(MetaKey::PositionX), 100);
        extended.insert(QString(MetaKey::PositionY), 100);
        runtime->windowTracker()->setWindowMetadata(instanceId, appId, appId, instanceId, QString(), 100, desktop,
                                                    activity, static_cast<int>(PhosphorProtocol::WindowType::Normal),
                                                    extended);
        const QString windowId = QStringLiteral("%1|%2").arg(appId, instanceId);
        runtime->windowTracker()->setFrameGeometry(windowId, 100, 100, 800, 600);
        runtime->tilingService()->windowOpened(windowId, kScreen, 0, 0);
        QCoreApplication::processEvents();
        return windowId;
    }

    /// The count of the engine that has the screen now, or -1 without one.
    int shownCount() const
    {
        for (PhosphorEngine::PlacementEngineBase* engine : {runtime->autotileEngine(), runtime->scrollEngine()}) {
            const PhosphorEngine::IPlacementState* state =
                engine->isActiveOnScreen(kScreen) ? engine->stateForScreen(kScreen) : nullptr;
            if (state) {
                return state->tiledWindowCount();
            }
        }
        return -1;
    }

    QString algorithm(int desktop, const QString& activity = QString()) const
    {
        return runtime->layoutManager()->tilingAlgorithmForScreen(kScreen, desktop, activity);
    }

    Mode mode(int desktop) const
    {
        return runtime->layoutManager()->modeForScreen(kScreen, desktop, QString());
    }
};

} // namespace TiledCountContextTest

using namespace TiledCountContextTest;

class TestTiledCountContext : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_xdgDir;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algoDir = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algoDir));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/bsp.luau"),
                            algoDir + QStringLiteral("/bsp.luau")));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/master-stack.luau"),
                            algoDir + QStringLiteral("/master-stack.luau")));
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-tiled-count-context"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void init()
    {
        m_xdgDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_xdgDir->isValid());
        const QString root = m_xdgDir->path();
        for (const char* sub : {"config", "data", "state", "cache"}) {
            QVERIFY(QDir().mkpath(root + QLatin1Char('/') + QLatin1String(sub)));
        }
        qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
        qputenv("XDG_STATE_HOME", (root + QStringLiteral("/state")).toUtf8());
        qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/cache")).toUtf8());
    }

    void cleanup()
    {
        m_xdgDir.reset();
    }

    void ruleUsesTheCountOfTheDesktopItIsAskedAbout_data()
    {
        QTest::addColumn<int>("mode");
        QTest::newRow("tiling") << int(Mode::Autotile);
        QTest::newRow("scrolling") << int(Mode::Scrolling);
    }

    void ruleUsesTheCountOfTheDesktopItIsAskedAbout()
    {
        QFETCH(int, mode);
        World world;
        QVERIFY(world.start());
        world.assign(0, Mode(mode));
        QVERIFY(world.addAlgorithmRule());

        world.show(2);
        world.open(QStringLiteral("w1"), 2);
        world.open(QStringLiteral("w2"), 2);
        QCOMPARE(world.shownCount(), 2);
        QCOMPARE(world.algorithm(2), kManyTiles);
        // A desktop of 0 stands for the one in view.
        QCOMPARE(world.algorithm(0), kManyTiles);
        // Desktop 1 is hidden and has no tile, so the two tiles in view are
        // not its tiles.
        QCOMPARE(world.algorithm(1), kFewTiles);

        world.show(1);
        // The engines were still on desktop 2 when the desktop changed.
        QCOMPARE(world.algorithmAtSwitch, kFewTiles);
        world.open(QStringLiteral("w3"), 1);
        QCOMPARE(world.shownCount(), 1);
        QCOMPARE(world.algorithm(1), kFewTiles);
        // Desktop 2 is hidden now and still has its two tiles.
        QCOMPARE(world.algorithm(2), kManyTiles);
        QCOMPARE(world.algorithm(0), kFewTiles);
    }

    /// A mode change moves no focus, so the compositor reports none.
    void modeChangeToTilingKeepsTheFocusedWindow_data()
    {
        QTest::addColumn<int>("from");
        QTest::addColumn<bool>("floating");
        QTest::newRow("from snapping") << int(Mode::Snapping) << false;
        QTest::newRow("from scrolling") << int(Mode::Scrolling) << false;
        QTest::newRow("from scrolling, a floating window") << int(Mode::Scrolling) << true;
    }

    void modeChangeToTilingKeepsTheFocusedWindow()
    {
        QFETCH(int, from);
        QFETCH(bool, floating);
        World world;
        QVERIFY(world.start());
        world.assign(0, Mode(from));
        const QString first = world.open(QStringLiteral("w1"), 1);
        const QString second = world.open(QStringLiteral("w2"), 1);
        const QString third = world.open(QStringLiteral("w3"), 1);
        if (floating) {
            // The strip keeps a column as its active one.
            world.runtime->scrollEngine()->setWindowFloat(second, true);
        } else if (Mode(from) == Mode::Scrolling) {
            world.runtime->tilingService()->notifyWindowFocused(second, kScreen);
        }
        world.runtime->windowTracker()->windowActivated(second, kScreen);
        QCoreApplication::processEvents();

        world.assign(0, Mode::Autotile);
        // The compositor announces its windows to the engine that has the screen now.
        for (const QString& windowId : {first, second, third}) {
            world.runtime->tilingService()->windowOpened(windowId, kScreen, 0, 0);
        }
        QCoreApplication::processEvents();
        QCOMPARE(world.runtime->tilingService()->managedFocusedWindow(kScreen), second);
    }

    void hiddenDesktopThatNoLongerTilesHasNoCount()
    {
        World world;
        QVERIFY(world.start());
        world.assign(0, Mode::Autotile);
        QVERIFY(world.addAlgorithmRule());
        world.show(2);
        world.open(QStringLiteral("w1"), 2);
        world.open(QStringLiteral("w2"), 2);
        world.show(1);
        QCOMPARE(world.algorithm(2), kManyTiles);

        // Nothing tiles there now, also before the engine lets the desktop go.
        PhosphorZones::AssignmentEntry snapping;
        snapping.mode = Mode::Snapping;
        snapping.tilingAlgorithm = kFewTiles;
        world.runtime->layoutManager()->setAssignmentEntryDirect(kScreen, 2, QString(), snapping);
        QVERIFY(world.runtime->autotileEngine()->stateForContext(kScreen, 2, QString()) != nullptr);
        QCOMPARE(world.algorithm(2), kFewTiles);
        QCoreApplication::processEvents();
        QVERIFY(!world.runtime->autotileEngine()->stateForContext(kScreen, 2, QString()));
        QCOMPARE(world.mode(2), Mode::Snapping);
        QCOMPARE(world.algorithm(2), kFewTiles);
    }

    void ruleOnTheCountThatChoosesTheModeStaysOnAHiddenDesktop()
    {
        World world;
        QVERIFY(world.start());
        world.assign(0, Mode::Autotile);
        world.assign(2, Mode::Scrolling);
        world.show(2);
        world.open(QStringLiteral("w1"), 2);
        world.open(QStringLiteral("w2"), 2);
        QCOMPARE(world.shownCount(), 2);
        // Only the rule keeps desktop 2 on scrolling now, and it needs the
        // count of the scrolling engine for that.
        QVERIFY(world.addRuleForTwoTiles(PhosphorEngineRules::ActionType::SetEngineMode,
                                         PhosphorEngineRules::ActionParam::Mode, QStringLiteral("scrolling")));
        world.assign(2, Mode::Autotile);
        QCOMPARE(world.mode(2), Mode::Scrolling);
        QCOMPARE(world.shownCount(), 2);

        world.show(1);
        QCOMPARE(world.mode(1), Mode::Autotile);
        QCOMPARE(world.mode(2), Mode::Scrolling);
    }

    // The count goes with the engine that lets the desktop go, but the desktop
    // leaves for the mode that the rule gave it. The windows wait for the
    // scrolling engine, so none of them goes back to its free position.
    void ruleOnTheCountTakesAHiddenDesktopToScrolling()
    {
        World world;
        QVERIFY(world.start());
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.assign(0, Mode::Snapping);
        world.show(2);
        QStringList ids;
        for (const QString& name : {QStringLiteral("w1"), QStringLiteral("w2")}) {
            ids.append(world.open(name, 2));
            tracker->setWindowFloatingForScreen(ids.constLast(), kScreen, true);
            tracker->service()->recordFreeGeometry(ids.constLast(), kScreen, QRect(100, 100, 800, 600), true);
        }
        world.assign(2, Mode::Autotile);
        for (const QString& id : std::as_const(ids)) {
            world.runtime->tilingService()->windowOpened(id, kScreen, 0, 0);
            tracker->setWindowFloating(id, false);
        }
        QCoreApplication::processEvents();
        QCOMPARE(world.shownCount(), 2);
        world.show(1);
        QVERIFY(world.runtime->autotileEngine()->stateForContext(kScreen, 2, QString()));

        const QSignalSpy moves(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        const QSignalSpy floats(tracker, &PhosphorEngineRuntime::WindowTracker::windowFloatingChanged);
        QVERIFY(world.addRuleForTwoTiles(PhosphorEngineRules::ActionType::SetEngineMode,
                                         PhosphorEngineRules::ActionParam::Mode, QStringLiteral("scrolling")));
        QTest::qWait(50);
        QVERIFY(!world.runtime->autotileEngine()->stateForContext(kScreen, 2, QString()));
        QCOMPARE(moves.count(), 0);
        QCOMPARE(batches.count(), 0);
        QCOMPARE(floats.count(), 0);
    }

    // Snap Assist opens after a "resnap", but these windows are out of view.
    void hiddenDesktopThatSnapsRestatesItsWindows()
    {
        World world;
        QVERIFY(world.start());
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.assign(0, Mode::Snapping);
        world.show(2);
        const QString window = world.open(QStringLiteral("w1"), 2);
        const QRect place(100, 100, 800, 600);
        tracker->service()->recordFreeGeometry(window, kScreen, place, true);
        world.assign(2, Mode::Autotile);
        world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(world.shownCount(), 1);
        world.show(1);

        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        world.assign(2, Mode::Snapping);
        QTest::qWait(50);
        QCOMPARE(batches.count(), 1);
        const auto placed = batches.first().first().value<PhosphorProtocol::WindowGeometryList>();
        QCOMPARE(placed.size(), 1);
        QCOMPARE(placed.first().windowId, window);
        QCOMPARE(placed.first().toRect(), place);
        QCOMPARE(batches.first().at(1).toString(), QStringLiteral("restate"));
    }

    // The user turns tiling off, and only the windows out of view move.
    void tilingOffRestatesTheWindowsOfAHiddenDesktop_data()
    {
        QTest::addColumn<bool>("zoned");
        QTest::addColumn<int>("shown");
        QTest::addColumn<bool>("noZoneInView");
        for (const bool zoned : {false, true}) {
            for (const Mode shown : {Mode::Snapping, Mode::Autotile}) {
                QTest::addRow("%s, behind %d", zoned ? "in a zone" : "free", int(shown))
                    << zoned << int(shown) << false;
            }
        }
        // The window in view was in a zone, and its desktop has a layout with no zones now.
        QTest::newRow("in a zone, behind a window that gets none") << true << int(Mode::Autotile) << true;
    }

    void tilingOffRestatesTheWindowsOfAHiddenDesktop()
    {
        QFETCH(bool, zoned);
        QFETCH(int, shown);
        QFETCH(bool, noZoneInView);
        World world;
        QVERIFY(world.start());
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Half"), layouts);
        auto* const half = new PhosphorZones::Zone(layout);
        half->setRelativeGeometry(QRectF(0, 0, 0.5, 1));
        half->setZoneNumber(1);
        layout->addZone(half);
        layouts->addLayout(layout);
        world.runtime->settings()->setSnappingEnabled(true);
        world.runtime->settings()->setDefaultLayoutId(layout->id().toString());
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.assign(0, Mode::Snapping);
        world.show(2);
        const QString window = world.open(QStringLiteral("w1"), 2);
        QRect place(100, 100, 800, 600);
        if (zoned) {
            world.runtime->snapService()->windowSnapped(window, half->id().toString(), kScreen);
            place = tracker->service()->resolveZoneGeometry({half->id().toString()}, kScreen);
        } else {
            tracker->service()->recordFreeGeometry(window, kScreen, place, true);
        }
        world.assign(2, Mode::Autotile);
        world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(world.shownCount(), 1);
        world.show(1);
        if (noZoneInView) {
            const QString inView = world.open(QStringLiteral("w2"), 1);
            world.runtime->snapService()->windowSnapped(inView, half->id().toString(), kScreen);
            tracker->service()->placementStore().clearFreeGeometry(inView);
            auto* const empty = new PhosphorZones::Layout(QStringLiteral("Empty"), layouts);
            layouts->addLayout(empty);
            PhosphorZones::AssignmentEntry entry;
            entry.mode = Mode(shown);
            entry.tilingAlgorithm = kFewTiles;
            entry.snappingLayout = empty->id().toString();
            layouts->setAssignmentEntryDirect(kScreen, 1, QString(), entry);
            world.runtime->tilingService()->windowOpened(inView, kScreen, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(world.shownCount(), 1);
            tracker->service()->placementStore().clearFreeGeometry(inView);
        } else {
            world.assign(1, Mode(shown));
        }

        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        world.runtime->settings()->setAutotileEnabled(false);
        QTest::qWait(50);
        QCOMPARE(batches.count(), 1);
        const auto placed = batches.first().first().value<PhosphorProtocol::WindowGeometryList>();
        QCOMPARE(placed.size(), 1);
        QCOMPARE(placed.first().windowId, window);
        QCOMPARE(placed.first().toRect(), place);
        QCOMPARE(batches.first().at(1).toString(), QStringLiteral("restate"));
    }

    // The user turns tiling off, which changes the desktop in view. So Snap Assist can open.
    void desktopInViewThatSnapsResnapsItsWindows()
    {
        World world;
        QVERIFY(world.start());
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.runtime->settings()->setSnappingEnabled(true);
        world.assign(0, Mode::Snapping);
        const QString window = world.open(QStringLiteral("w1"), 1);
        const QRect place(100, 100, 800, 600);
        tracker->service()->recordFreeGeometry(window, kScreen, place, true);
        world.assign(1, Mode::Autotile);
        world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(world.shownCount(), 1);

        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        world.runtime->settings()->setAutotileEnabled(false);
        QTest::qWait(50);
        QCOMPARE(batches.count(), 1);
        QCOMPARE(batches.first().first().value<PhosphorProtocol::WindowGeometryList>().first().toRect(), place);
        QCOMPARE(batches.first().at(1).toString(), QStringLiteral("resnap"));
    }

    // The desktops out of view of another activity leave their engine when that
    // activity comes into view.
    void hiddenDesktopOfAnotherActivityLeavesItsEngine()
    {
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        world.assign(0, Mode::Snapping);
        world.assign(2, Mode::Autotile);
        const PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        world.show(2);
        world.open(QStringLiteral("w1"), 2, work);
        world.activities->setCurrentActivityNow(home);
        QCoreApplication::processEvents();
        world.open(QStringLiteral("w2"), 2, home);
        world.show(1);
        world.activities->setCurrentActivityNow(work);
        QCoreApplication::processEvents();
        QVERIFY(tiling->stateForContext(kScreen, 2, work));
        QVERIFY(tiling->stateForContext(kScreen, 2, home));

        world.assign(2, Mode::Snapping);
        QTest::qWait(50);
        QVERIFY(!tiling->stateForContext(kScreen, 2, work));
        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        QVERIFY(!tiling->stateForContext(kScreen, 2, home));
    }

    // The desktop comes into view with its activity, and got another mode before that.
    void desktopOfAnotherActivityLeavesItsEngineWhenItIsShown_data()
    {
        QTest::addColumn<int>("shown");
        QTest::addColumn<int>("before");
        QTest::addColumn<int>("after");
        const auto name = [](Mode mode) {
            return mode == Mode::Snapping ? "snaps" : mode == Mode::Autotile ? "tiles" : "scrolls";
        };
        for (const Mode shown : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
            for (const Mode before : {Mode::Autotile, Mode::Scrolling}) {
                for (const Mode after : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
                    if (after != before) {
                        QTest::addRow("%s, then %s, behind one that %s", name(before), name(after), name(shown))
                            << int(shown) << int(before) << int(after);
                    }
                }
            }
        }
    }

    void desktopOfAnotherActivityLeavesItsEngineWhenItIsShown()
    {
        QFETCH(int, shown);
        QFETCH(int, before);
        QFETCH(int, after);
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        world.assign(1, Mode(shown), home);
        world.assign(1, Mode(before), work);
        PhosphorEngine::PlacementEngineBase* const tiling = world.runtime->autotileEngine();
        PhosphorEngine::PlacementEngineBase* const scrolling = world.runtime->scrollEngine();
        PhosphorEngine::PlacementEngineBase* const old = Mode(before) == Mode::Autotile ? tiling : scrolling;
        PhosphorEngine::PlacementEngineBase* const other = Mode(before) == Mode::Autotile ? scrolling : tiling;
        QStringList windows;
        for (const QString& name : {QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}) {
            windows.append(world.open(name, 1, work));
        }
        const QStringList order = old->managedWindowOrder(kScreen);
        QCOMPARE(order.size(), 3);
        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        QVERIFY(old->stateForContext(kScreen, 1, work));

        const QSignalSpy released(old, &PhosphorEngine::PlacementEngineBase::windowsReleased);
        world.assign(1, Mode(after), work);
        QTest::qWait(50);
        world.activities->setCurrentActivityNow(work);
        QTest::qWait(50);
        QVERIFY(!old->stateForContext(kScreen, 1, work));
        QCOMPARE(released.count(), 1);
        if (Mode(after) != Mode::Snapping) {
            // The compositor announces the released windows again, in an order of its own.
            for (const QString& windowId : {order.at(2), order.at(0), order.at(1)}) {
                world.runtime->tilingService()->windowOpened(windowId, kScreen, 0, 0);
            }
            QCoreApplication::processEvents();
            QCOMPARE(other->managedWindowOrder(kScreen), order);
        }
    }

    // As above, for a window that had a place of its own before its desktop tiled.
    void desktopOfAnotherActivityGivesAFreePositionBack_data()
    {
        QTest::addColumn<int>("shown");
        QTest::addColumn<int>("before");
        QTest::addColumn<bool>("floating");
        QTest::addColumn<int>("desktop");
        QTest::addColumn<bool>("everyActivity");
        for (const bool floating : {true, false}) {
            const char* const kind = floating ? "floating" : "free";
            for (const Mode shown : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
                for (const Mode before : {Mode::Autotile, Mode::Scrolling}) {
                    QTest::addRow("%s, %d behind %d", kind, int(before), int(shown))
                        << int(shown) << int(before) << floating << 1 << false;
                    QTest::addRow("%s, %d behind %d, on every desktop", kind, int(before), int(shown))
                        << int(shown) << int(before) << floating << 0 << false;
                    QTest::addRow("%s, %d behind %d, on every activity", kind, int(before), int(shown))
                        << int(shown) << int(before) << floating << 1 << true;
                }
            }
        }
    }

    void desktopOfAnotherActivityGivesAFreePositionBack()
    {
        QFETCH(int, shown);
        QFETCH(int, before);
        QFETCH(bool, floating);
        QFETCH(int, desktop);
        QFETCH(bool, everyActivity);
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.assign(1, Mode(shown), home);
        world.assign(1, Mode::Snapping, work);
        world.assign(2, Mode(before), work);
        const QString window = world.open(QStringLiteral("w1"), desktop, everyActivity ? QString() : work);
        if (desktop == 0) {
            tracker->setWindowSticky(window, true);
        }
        const QRect place(100, 100, 800, 600);
        if (floating) {
            tracker->setWindowFloatingForScreen(window, kScreen, true);
        }
        tracker->service()->recordFreeGeometry(window, kScreen, place, true);
        world.assign(1, Mode(before), work);
        world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
        if (floating) {
            tracker->setWindowFloating(window, false);
        }
        QCoreApplication::processEvents();
        QCOMPARE(world.shownCount(), 1);
        if (desktop == 0) {
            // The engine has a place for the window on desktop 2 too.
            world.show(2);
            // With no window of its own, desktop 2 would only show the tiles of desktop 1.
            world.open(QStringLiteral("w2"), 2, work);
            world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(world.shownCount(), 2);
            world.show(1);
            QCOMPARE(world.shownCount(), 1);
        }

        // The compositor reports the tile, which is not the free position.
        tracker->setFrameGeometry(window, 0, 0, 2560, 1440);
        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        if (everyActivity && Mode(shown) != Mode::Snapping) {
            world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(world.shownCount(), 1);
        }
        world.assign(1, Mode::Snapping, work);
        QTest::qWait(50);
        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        const QSignalSpy moves(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        world.activities->setCurrentActivityNow(work);
        QTest::qWait(50);
        // One move, from snapping itself or in the batch.
        QCOMPARE(batches.count() + moves.count(), 1);
        if (moves.isEmpty()) {
            const auto placed = batches.first().first().value<PhosphorProtocol::WindowGeometryList>();
            QCOMPARE(placed.size(), 1);
            QCOMPARE(placed.first().windowId, window);
            QCOMPARE(placed.first().toRect(), place);
            QCOMPARE(batches.first().at(1).toString(), QStringLiteral("restate"));
        } else {
            const QVariantList move = moves.first();
            QCOMPARE(move.at(0).toString(), window);
            QCOMPARE(QRect(move.at(1).toInt(), move.at(2).toInt(), move.at(3).toInt(), move.at(4).toInt()), place);
        }
        QVERIFY(!floating || tracker->service()->isWindowFloating(window));
    }

    // As above, for a window that was in a zone before its desktop tiled.
    void desktopOfAnotherActivityGivesAZoneBack_data()
    {
        QTest::addColumn<int>("shown");
        QTest::addColumn<int>("before");
        QTest::addColumn<int>("desktop");
        QTest::addColumn<bool>("everyActivity");
        for (const Mode shown : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
            for (const Mode before : {Mode::Autotile, Mode::Scrolling}) {
                QTest::addRow("%d behind %d", int(before), int(shown)) << int(shown) << int(before) << 1 << false;
                QTest::addRow("%d behind %d, on every desktop", int(before), int(shown))
                    << int(shown) << int(before) << 0 << false;
                QTest::addRow("%d behind %d, on every activity", int(before), int(shown))
                    << int(shown) << int(before) << 1 << true;
            }
        }
    }

    void desktopOfAnotherActivityGivesAZoneBack()
    {
        QFETCH(int, shown);
        QFETCH(int, before);
        QFETCH(int, desktop);
        QFETCH(bool, everyActivity);
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Halves"), layouts);
        for (int i = 0; i < 2; ++i) {
            auto* const zone = new PhosphorZones::Zone(layout);
            zone->setRelativeGeometry(QRectF(0.5 * i, 0, 0.5, 1));
            zone->setZoneNumber(i + 1);
            layout->addZone(zone);
        }
        layouts->addLayout(layout);
        world.runtime->settings()->setSnappingEnabled(true);
        world.runtime->settings()->setDefaultLayoutId(layout->id().toString());
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.assign(1, Mode(shown), home);
        world.assign(1, Mode::Snapping, work);
        const QString window = world.open(QStringLiteral("w1"), desktop, everyActivity ? QString() : work);
        if (desktop == 0) {
            tracker->setWindowSticky(window, true);
        }
        const QString zone = layout->zones().at(1)->id().toString();
        world.runtime->snapService()->windowSnapped(window, zone, kScreen);
        const QRect place = tracker->service()->resolveZoneGeometry({zone}, kScreen);
        QVERIFY(place.width() > 1000);
        tracker->setFrameGeometry(window, place.x(), place.y(), place.width(), place.height());
        world.assign(1, Mode(before), work);
        world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(world.shownCount(), 1);
        tracker->setFrameGeometry(window, 0, 0, 2560, 1440);

        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        world.assign(1, Mode::Snapping, work);
        QTest::qWait(50);
        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        world.activities->setCurrentActivityNow(work);
        QTest::qWait(50);
        QCOMPARE(batches.count(), 1);
        const auto placed = batches.first().first().value<PhosphorProtocol::WindowGeometryList>();
        QCOMPARE(placed.size(), 1);
        QCOMPARE(placed.first().windowId, window);
        QCOMPARE(placed.first().toRect(), place);
        // The user did not change a layout, so no Snap Assist opens.
        QCOMPARE(batches.first().at(1).toString(), QStringLiteral("restate"));
    }

    // Two desktops get snapping while their activity is out of view, and a third one snaps always.
    void eachWindowOfAnotherActivityMovesOneTime()
    {
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        PhosphorZones::LayoutRegistry* const layouts = world.runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("Whole"), layouts);
        auto* const whole = new PhosphorZones::Zone(layout);
        whole->setRelativeGeometry(QRectF(0, 0, 0.5, 1));
        whole->setZoneNumber(1);
        layout->addZone(whole);
        layouts->addLayout(layout);
        world.runtime->settings()->setSnappingEnabled(true);
        world.runtime->settings()->setDefaultLayoutId(layout->id().toString());
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.assign(0, Mode::Snapping);
        QStringList windows;
        for (const int desktop : {3, 2, 1}) {
            world.show(desktop);
            windows.prepend(world.open(QStringLiteral("w%1").arg(desktop), desktop, work));
            world.runtime->snapService()->windowSnapped(windows.constFirst(), whole->id().toString(), kScreen);
        }
        for (const int desktop : {2, 1}) {
            world.show(desktop);
            world.assign(desktop, Mode::Autotile, work);
            world.runtime->tilingService()->windowOpened(windows.at(desktop - 1), kScreen, 0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(world.shownCount(), 1);
        }
        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        world.assign(1, Mode::Snapping, work);
        world.assign(2, Mode::Snapping, work);
        QTest::qWait(50);

        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        world.activities->setCurrentActivityNow(work);
        QTest::qWait(50);
        QStringList moved;
        for (const QVariantList& batch : batches) {
            QCOMPARE(batch.at(1).toString(), QStringLiteral("restate"));
            for (const auto& entry : batch.first().value<PhosphorProtocol::WindowGeometryList>()) {
                moved.append(entry.windowId);
            }
        }
        moved.sort();
        QCOMPARE(moved, windows.first(2));
    }

    // The record says that the window floats in snapping, but not where.
    void desktopOfAnotherActivityGivesAFloatWithNoPositionBack_data()
    {
        QTest::addColumn<int>("shown");
        QTest::addColumn<int>("before");
        QTest::addColumn<bool>("everyActivity");
        for (const Mode shown : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
            for (const Mode before : {Mode::Autotile, Mode::Scrolling}) {
                QTest::addRow("%d behind %d", int(before), int(shown)) << int(shown) << int(before) << false;
                QTest::addRow("%d behind %d, on every activity", int(before), int(shown))
                    << int(shown) << int(before) << true;
            }
        }
    }

    void desktopOfAnotherActivityGivesAFloatWithNoPositionBack()
    {
        QFETCH(int, shown);
        QFETCH(int, before);
        QFETCH(bool, everyActivity);
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        world.assign(1, Mode(shown), home);
        world.assign(1, Mode(before), work);
        const QString window = world.open(QStringLiteral("w1"), 1, everyActivity ? QString() : work);
        QCOMPARE(world.shownCount(), 1);
        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        if (everyActivity && Mode(shown) != Mode::Snapping) {
            world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
            QCoreApplication::processEvents();
        }
        PhosphorEngine::WindowPlacementStore& records = tracker->service()->placementStore();
        PhosphorEngine::WindowPlacement record = records.peekExact(window).value_or(PhosphorEngine::WindowPlacement{});
        record.windowId = window;
        record.appId = QStringLiteral("org.example.app");
        record.screenId = kScreen;
        record.engines[QString(PhosphorEngine::WindowPlacement::snapEngineId())].state =
            QString(PhosphorEngine::WindowPlacement::stateFloating());
        records.record(record);
        records.clearFreeGeometry(window);
        QVERIFY(!tracker->service()->isWindowFloating(window));

        world.assign(1, Mode::Snapping, work);
        QTest::qWait(50);
        const QSignalSpy batches(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometriesBatch);
        const QSignalSpy moves(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested);
        world.activities->setCurrentActivityNow(work);
        QTest::qWait(50);
        QVERIFY(tracker->service()->isWindowFloating(window));
        QCOMPARE(batches.count() + moves.count(), 0);
    }

    // More than one pass runs before the compositor announces the windows.
    void modeChangeToScrollingKeepsTheFocusedColumn()
    {
        World world;
        QVERIFY(world.start());
        world.assign(1, Mode::Autotile);
        QStringList windows;
        for (const QString& name : {QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}) {
            windows.append(world.open(name, 1));
        }
        world.runtime->tilingService()->notifyWindowFocused(windows.at(1), kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(world.runtime->autotileEngine()->managedFocusedWindow(kScreen), windows.at(1));
        world.assign(1, Mode::Scrolling);
        QTest::qWait(50);
        PhosphorProtocol::WindowOpenedList announced;
        for (const QString& windowId : std::as_const(windows)) {
            announced.append({.windowId = windowId, .screenId = kScreen});
        }
        world.runtime->tilingService()->windowsOpenedBatch(announced);
        QTest::qWait(50);
        QCOMPARE(world.runtime->scrollEngine()->managedFocusedWindow(kScreen), windows.at(1));
    }

    // The screen scrolls already when the desktop comes into view.
    void stripFindsTheOrderOfTheTilesOnAScreenThatScrolls()
    {
        World world;
        QVERIFY(world.start());
        world.assign(1, Mode::Scrolling);
        world.assign(2, Mode::Autotile);
        world.show(2);
        for (const QString& name : {QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}) {
            world.open(name, 2);
        }
        const QStringList tiles = world.runtime->autotileEngine()->managedWindowOrder(kScreen);
        QCOMPARE(tiles.size(), 3);
        world.show(1);
        world.assign(2, Mode::Scrolling);
        QTest::qWait(50);
        world.show(2);
        // The compositor announces them in an order of its own.
        for (const QString& windowId : {tiles.at(2), tiles.at(0), tiles.at(1)}) {
            world.runtime->tilingService()->windowOpened(windowId, kScreen, 0, 0);
        }
        QCoreApplication::processEvents();
        QCOMPARE(world.runtime->scrollEngine()->managedWindowOrder(kScreen), tiles);
    }

    void windowsOnEveryDesktopCountOnAHiddenDesktop()
    {
        World world;
        QVERIFY(world.start());
        world.assign(0, Mode::Autotile);
        QVERIFY(world.addAlgorithmRule());
        // Desktop 2 had a window, so it keeps an empty state of its own.
        world.show(2);
        world.runtime->tilingService()->windowClosed(world.open(QStringLiteral("w0"), 2));
        QCoreApplication::processEvents();
        world.show(1);
        for (const QString& name : {QStringLiteral("w1"), QStringLiteral("w2")}) {
            world.runtime->windowTracker()->setWindowSticky(world.open(name, 1), true);
        }
        QCOMPARE(world.shownCount(), 2);

        // The engine pins the screen to the state of desktop 1. The
        // windows of each desktop are the pinned ones.
        world.show(3);
        QCOMPARE(world.shownCount(), 2);
        QCOMPARE(world.algorithm(3), kManyTiles);
        QCOMPARE(world.algorithm(2), kManyTiles);
    }

    // In an activity, the user floats a window on desktop 2. It is minimized on desktop 1 and restored on desktop 2.
    void minimizeEndsNoFloatOfTheUserInAnActivity_data()
    {
        QTest::addColumn<int>("minimizedOn");
        QTest::addColumn<int>("floatsOn");
        QTest::addColumn<bool>("isPolicy");
        for (const Mode minimizedOn : {Mode::Autotile, Mode::Scrolling}) {
            for (const Mode floatsOn : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
                for (const bool isPolicy : {false, true}) {
                    QTest::addRow("%d, floats in %d%s", int(minimizedOn), int(floatsOn), isPolicy ? ", policy" : "")
                        << int(minimizedOn) << int(floatsOn) << isPolicy;
                }
            }
        }
    }

    void minimizeEndsNoFloatOfTheUserInAnActivity()
    {
        QFETCH(int, minimizedOn);
        QFETCH(int, floatsOn);
        QFETCH(bool, isPolicy);
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        PhosphorEngineRuntime::WindowTracker* const tracker = world.runtime->windowTracker();
        tracker->setMinimizeFloatPolicy(isPolicy, 0, 0);
        world.assign(1, Mode(minimizedOn), work);
        world.assign(2, Mode(floatsOn), work);
        const auto push = [&](bool isMinimized) {
            const QString appId = QStringLiteral("org.example.app");
            const QVariantMap extended{{QString(MetaKey::VirtualDesktops), QVariantList{1, 2}},
                                       {QString(MetaKey::IsMinimized), isMinimized},
                                       {QString(MetaKey::Width), 800},
                                       {QString(MetaKey::Height), 600}};
            tracker->setWindowMetadata(QStringLiteral("w1"), appId, appId, QStringLiteral("w1"), QString(), 100, 1,
                                       work, static_cast<int>(PhosphorProtocol::WindowType::Normal), extended);
        };
        const QString window = world.open(QStringLiteral("w1"), 1, work);
        push(false);
        QTest::qWait(50);
        const PhosphorEngine::PlacementEngineBase* const engine = Mode(minimizedOn) == Mode::Autotile
            ? static_cast<PhosphorEngine::PlacementEngineBase*>(world.runtime->autotileEngine())
            : world.runtime->scrollEngine();
        const auto isTiled = [&] {
            const PhosphorEngine::IPlacementState* const state = engine->stateForContext(kScreen, 1, work);
            return state && state->containsWindow(window) && !state->isFloating(window);
        };
        QVERIFY(isTiled());
        world.show(2);
        if (Mode(floatsOn) != Mode::Snapping) {
            world.runtime->tilingService()->windowOpened(window, kScreen, 0, 0);
        }
        tracker->setWindowFloating(window, true);
        QTest::qWait(50);
        QVERIFY(tracker->isWindowFloating(window));
        world.show(1);
        QVERIFY(isTiled());
        push(true);
        if (!isPolicy) {
            tracker->setWindowFloatingForScreen(window, kScreen, true);
        }
        QTest::qWait(50);
        QVERIFY(!isTiled());
        world.show(2);
        push(false);
        if (!isPolicy) {
            tracker->setWindowFloatingForScreen(window, kScreen, false);
        }
        QTest::qWait(50);
        QVERIFY(tracker->isWindowFloating(window));
        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        world.activities->setCurrentActivityNow(work);
        QTest::qWait(50);
        QVERIFY(tracker->isWindowFloating(window));
        world.show(1);
        QVERIFY(isTiled());
        // Desktop 1 gets another mode while its activity is out of view.
        world.activities->setCurrentActivityNow(home);
        QTest::qWait(50);
        world.assign(1, Mode::Snapping, work);
        world.activities->setCurrentActivityNow(work);
        QTest::qWait(50);
        QVERIFY(!engine->stateForContext(kScreen, 1, work));
        world.show(2);
        QTest::qWait(50);
        QVERIFY(tracker->isWindowFloating(window));
    }

    void ruleUsesTheCountOfTheActivityItIsAskedAbout()
    {
        const QString work = QStringLiteral("work");
        const QString home = QStringLiteral("home");
        World world({work, home});
        QVERIFY(world.start());
        QCoreApplication::processEvents();
        world.assign(0, Mode::Autotile);
        QVERIFY(world.addAlgorithmRule());
        world.open(QStringLiteral("w1"), 1, work);
        world.open(QStringLiteral("w2"), 1, work);
        QCOMPARE(world.shownCount(), 2);
        QCOMPARE(world.algorithm(1, work), kManyTiles);
        QCOMPARE(world.algorithm(1, home), kFewTiles);
        // An empty activity stands for the one in view.
        QCOMPARE(world.algorithm(1), kManyTiles);

        world.activities->setCurrentActivityNow(home);
        QCoreApplication::processEvents();
        QCOMPARE(world.algorithm(1, home), kFewTiles);
        QCOMPARE(world.algorithm(1, work), kManyTiles);
        QCOMPARE(world.algorithm(1), kFewTiles);
    }
};

QTEST_MAIN(TestTiledCountContext)
#include "test_tiled_count_context.moc"
