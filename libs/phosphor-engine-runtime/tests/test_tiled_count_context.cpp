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
#include <PhosphorZones/LayoutRegistry.h>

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

    void assign(int desktop, Mode mode) const
    {
        PhosphorZones::AssignmentEntry entry;
        entry.mode = mode;
        entry.tilingAlgorithm = kFewTiles;
        runtime->layoutManager()->setAssignmentEntryDirect(kScreen, desktop, QString(), entry);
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
            tracker->setWindowFloatingForScreen(id, kScreen, false);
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
