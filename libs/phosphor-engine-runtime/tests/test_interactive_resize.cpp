// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorGeometry/GeometryUtils.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollState.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/LuauTileAlgorithm.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/SplitTreeResize.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneDetector.h>

#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace PhosphorEngine;
using namespace PhosphorTiles;
using namespace PhosphorTileEngine;
using namespace PhosphorScrollEngine;

namespace {

/// Minimal SplitTree-backed algorithm for deterministic headless testing of
/// AutotileEngine's Tier-A interactive resize session without loading scripts.
class TestSplitTreeAlgorithm : public TilingAlgorithm
{
    Q_OBJECT

public:
    explicit TestSplitTreeAlgorithm(QObject* parent = nullptr)
        : TilingAlgorithm(parent)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Test Tree");
    }

    QString description() const override
    {
        return QStringLiteral("Headless SplitTree test algorithm");
    }

    bool supportsMemory() const noexcept override
    {
        return true;
    }

    void prepareTilingState(TilingState* state) const override
    {
        if (!state) {
            return;
        }
        if (!state->splitTree()) {
            state->setSplitTree(std::make_unique<SplitTree>());
        }
        SplitTree* tree = state->splitTree();
        if (!tree) {
            return;
        }
        const QStringList tiled = state->tiledWindows();
        if (tree->leafOrder() != tiled) {
            tree->rebuildFromOrder(tiled, state->splitRatio());
        }
    }

    QVector<QRect> calculateZones(const TilingParams& params) const override
    {
        if (!params.state || !params.state->splitTree() || params.windowCount <= 0) {
            return {};
        }
        const QRect area(params.screenGeometry.x() + params.outerGaps.left,
                         params.screenGeometry.y() + params.outerGaps.top,
                         params.screenGeometry.width() - params.outerGaps.left - params.outerGaps.right,
                         params.screenGeometry.height() - params.outerGaps.top - params.outerGaps.bottom);
        return params.state->splitTree()->applyGeometry(area, params.innerGap);
    }
};

/// The same algorithm with a split ratio of its own, as the bundled master-stack has.
class TestOwnRatioAlgorithm final : public TestSplitTreeAlgorithm
{
    Q_OBJECT

public:
    using TestSplitTreeAlgorithm::TestSplitTreeAlgorithm;

    qreal defaultSplitRatio() const noexcept override
    {
        return 0.6;
    }
};

class TestPhysicalScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT

public:
    explicit TestPhysicalScreenSource(const QString& screenId, const QRect& geometry, QObject* parent = nullptr)
        : PhosphorScreens::IPhysicalScreenSource(parent)
    {
        PhosphorScreens::PhysicalScreen s;
        s.name = screenId;
        s.identifier = screenId;
        s.geometry = geometry;
        s.qscreen = nullptr;
        m_screens.append(s);
    }

    QVector<PhosphorScreens::PhysicalScreen> screens() const override
    {
        return m_screens;
    }

    PhosphorScreens::PhysicalScreen primaryScreen() const override
    {
        return m_screens.isEmpty() ? PhosphorScreens::PhysicalScreen{} : m_screens.first();
    }

private:
    QVector<PhosphorScreens::PhysicalScreen> m_screens;
};

struct AutotileFixture
{
    TestPhysicalScreenSource screenSource;
    PhosphorScreens::ScreenManager screenManager;
    AlgorithmRegistry registry;
    AutotileEngine engine;

    explicit AutotileFixture(const QRect& screenRect = QRect(0, 0, 1200, 800))
        : screenSource(QStringLiteral("S1"), screenRect)
        , screenManager(PhosphorScreens::ScreenManager::Config{
              .physicalScreenSource = &screenSource,
              .useGeometrySensors = false,
          })
        , engine(nullptr, nullptr, &screenManager, &registry)
    {
        screenManager.start();
        screenManager.setCompositorAvailableGeometry(QStringLiteral("S1"), screenRect);
        registry.registerAlgorithm(QStringLiteral("test-tree"), new TestSplitTreeAlgorithm(&registry));
        engine.setAlgorithm(QStringLiteral("test-tree"));
        engine.setAutotileScreens({QStringLiteral("S1")});
    }
};

} // namespace

class TestInteractiveResize : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-interactive-resize"));
    }

    /// Two desktops of one screen run different algorithms. The overrides follow the desktop that shows, and each
    /// desktop keeps what the user did there.
    void eachDesktopKeepsTheTuningOfItsOwnAlgorithm()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        QHash<int, QVariantMap> assigned{{1, {{QStringLiteral("Algorithm"), tree}}},
                                         {2, {{QStringLiteral("Algorithm"), own}}}};
        const auto show = [&engine, &s1, &assigned](int desktop) {
            engine.setCurrentDesktop(desktop);
            // The runtime applies the overrides only when they changed.
            if (engine.perScreenOverrides(s1) != assigned.value(desktop)) {
                engine.applyPerScreenConfig(s1, assigned.value(desktop));
            }
            engine.setAutotileScreens({s1});
            const QString window = QStringLiteral("on%1").arg(desktop);
            engine.windowOpened(window, s1);
            engine.windowFocused(window, s1);
            QCoreApplication::processEvents();
            return static_cast<TilingState*>(engine.stateForScreen(s1));
        };
        TilingState* const first = show(1);
        QVERIFY(first != nullptr);
        QCOMPARE(first->splitRatio(), 0.5);
        const int masters = first->masterCount();
        engine.increaseMasterRatio(0.2);
        engine.increaseMasterCount();
        const QJsonObject bag{{QStringLiteral("columns"), 3}};
        first->setScriptState(bag);

        TilingState* const second = show(2);
        QVERIFY(second != nullptr && second != first);
        QCOMPARE(second->splitRatio(), 0.6);
        QCOMPARE(second->masterCount(), masters);
        engine.increaseMasterRatio(0.2);
        const auto firstIsAsLeft = [&] {
            return qFuzzyCompare(first->splitRatio(), 0.7) && first->masterCount() == masters + 1
                && first->scriptState() == bag;
        };
        QVERIFY(firstIsAsLeft());

        QCOMPARE(show(1), first);
        QVERIFY(firstIsAsLeft());
        QCOMPARE(show(2), second);
        QCOMPARE(second->splitRatio(), 0.8);

        // The first desktop gets the algorithm of the second one while that shows, so the overrides stay the same.
        // The first desktop starts again with the values of its new algorithm.
        assigned[1] = assigned.value(2);
        QCOMPARE(show(1), first);
        QCOMPARE(first->splitRatio(), 0.6);
        QCOMPARE(first->masterCount(), masters);
        QVERIFY(first->scriptState().isEmpty());
        QCOMPARE(second->splitRatio(), 0.8);

        // A new global algorithm is only for the desktops that follow it.
        engine.setAlgorithm(own);
        QCOMPARE(second->splitRatio(), 0.8);
    }

    /// A toggle-off keeps the script state and the tuning for the toggle-on. Each ends when the source of the screen
    /// changes in between, also when the first source comes back. A new global algorithm ends them only while it stays.
    void aToggleKeepsTheTuningUntilItsSourceChanges_data()
    {
        QTest::addColumn<QVariantMap>("overrides");
        QTest::addColumn<QVariantMap>("between");
        QTest::addColumn<bool>("newGlobalValues");
        QTest::addColumn<QStringList>("globalAlgorithms");
        QTest::addColumn<bool>("keepsRatio");
        QTest::addColumn<bool>("keepsCount");
        QTest::addColumn<bool>("keepsBag");
        const QString algorithm = QStringLiteral("Algorithm");
        const QString ratio = QStringLiteral("SplitRatio");
        const QString count = QStringLiteral("MasterCount");
        const QVariantMap own{{algorithm, QStringLiteral("test-own-ratio")}};
        const QVariantMap tree{{algorithm, QStringLiteral("test-tree")}};
        const QVariantMap rule{{ratio, 0.3}, {count, 2}};
        const QStringList none;
        QTest::newRow("global algorithm") << QVariantMap{} << QVariantMap{} << false << none << true << true << true;
        QTest::newRow("own algorithm") << own << QVariantMap{} << false << none << true << true << true;
        QTest::newRow("values from a rule") << rule << QVariantMap{} << false << none << true << true << true;
        QTest::newRow("another algorithm in between") << own << tree << false << none << false << false << false;
        QTest::newRow("a ratio rule in between")
            << QVariantMap{} << QVariantMap{{ratio, 0.3}} << false << none << false << true << true;
        QTest::newRow("a count rule in between")
            << QVariantMap{} << QVariantMap{{count, 2}} << false << none << true << false << true;
        QTest::newRow("new global values in between")
            << QVariantMap{} << QVariantMap{} << true << none << false << false << true;
        QTest::newRow("another global algorithm in between")
            << QVariantMap{} << QVariantMap{} << false
            << QStringList{QStringLiteral("test-own-ratio"), QStringLiteral("test-tree")} << true << true << true;
        QTest::newRow("another global algorithm")
            << QVariantMap{} << QVariantMap{} << false << QStringList{QStringLiteral("test-own-ratio")} << false
            << false << false;
    }

    void aToggleKeepsTheTuningUntilItsSourceChanges()
    {
        QFETCH(QVariantMap, overrides);
        QFETCH(QVariantMap, between);
        QFETCH(bool, newGlobalValues);
        QFETCH(QStringList, globalAlgorithms);
        QFETCH(bool, keepsRatio);
        QFETCH(bool, keepsCount);
        QFETCH(bool, keepsBag);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        fx.registry.registerAlgorithm(QStringLiteral("test-own-ratio"), new TestOwnRatioAlgorithm(&fx.registry));
        engine.applyPerScreenConfig(s1, overrides);
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowFocused(QStringLiteral("w1"), s1);
        engine.increaseMasterRatio(0.15);
        engine.increaseMasterCount();
        const QJsonObject bag{{QStringLiteral("columns"), 3}};
        engine.tilingStateForScreen(s1)->setScriptState(bag);
        const qreal ratio = engine.tilingStateForScreen(s1)->splitRatio();
        const int count = engine.tilingStateForScreen(s1)->masterCount();

        engine.setAutotileScreens({});
        if (!between.isEmpty()) {
            engine.applyPerScreenConfig(s1, between);
        }
        if (newGlobalValues) {
            engine.setGlobalSplitRatio(0.25);
            engine.setGlobalMasterCount(4);
        }
        for (const QString& algorithm : globalAlgorithms) {
            engine.setAlgorithm(algorithm);
        }
        engine.applyPerScreenConfig(s1, overrides);
        engine.setAutotileScreens({s1});
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(qFuzzyCompare(state->splitRatio(), ratio), keepsRatio);
        QCOMPARE(state->masterCount() == count, keepsCount);
        QCOMPARE(state->scriptState() == bag, keepsBag);
    }

    /// The screen loses its own algorithm while it is toggled off. The runtime then has no override to clear, so the
    /// toggle-on ends what the toggle-off kept. It does not come back with the algorithm.
    void aToggleOnWithoutTheOwnAlgorithmEndsTheKeptTuning()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        fx.registry.registerAlgorithm(QStringLiteral("test-own-ratio"), new TestOwnRatioAlgorithm(&fx.registry));
        const QVariantMap own{{QStringLiteral("Algorithm"), QStringLiteral("test-own-ratio")}};
        engine.setCurrentDesktop(1);
        engine.applyPerScreenConfig(s1, own);
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowFocused(QStringLiteral("w1"), s1);
        engine.increaseMasterRatio(0.1);
        QCOMPARE(engine.tilingStateForScreen(s1)->splitRatio(), 0.7);
        engine.setAutotileScreens({});
        engine.setAutotileScreens({s1});
        engine.applyPerScreenConfig(s1, own);
        QCOMPARE(engine.tilingStateForScreen(s1)->splitRatio(), 0.6);

        // A toggle on another desktop leaves the state of this one, and the toggle-on looks for a kept tuning.
        engine.setCurrentDesktop(2);
        engine.setAutotileScreens({});
        engine.setCurrentDesktop(1);
        engine.applyPerScreenConfig(s1, own);
        engine.setAutotileScreens({s1});
        QCOMPARE(engine.tilingStateForScreen(s1)->splitRatio(), 0.6);
    }

    /// The first desktop of a screen shows. The second desktop has an algorithm from the user, which is also the
    /// global one. Another global algorithm is not for this desktop, also when the screen is toggled off.
    void aNewGlobalAlgorithmKeepsADesktopThatHasItsOwn_data()
    {
        QTest::addColumn<bool>("toggledOff");
        QTest::newRow("tiling on") << false;
        QTest::newRow("tiling off") << true;
    }

    void aNewGlobalAlgorithmKeepsADesktopThatHasItsOwn()
    {
        QFETCH(bool, toggledOff);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString other = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(other, new TestOwnRatioAlgorithm(&fx.registry));
        const QVariantMap tree{{QStringLiteral("Algorithm"), QStringLiteral("test-tree")}};
        engine.setCurrentDesktop(3);
        engine.windowOpened(QStringLiteral("w3"), s1);
        const TilingState* const follower = engine.tilingStateForScreen(s1);
        engine.setCurrentDesktop(2);
        engine.applyPerScreenConfig(s1, tree);
        engine.windowOpened(QStringLiteral("w2"), s1);
        engine.windowFocused(QStringLiteral("w2"), s1);
        engine.increaseMasterRatio(0.2);
        const TilingState* const second = engine.tilingStateForScreen(s1);
        QCOMPARE(second->splitRatio(), 0.7);
        engine.setCurrentDesktop(1);
        engine.applyPerScreenConfig(s1, {{QStringLiteral("SplitRatio"), 0.3}});
        if (toggledOff) {
            engine.setAutotileScreens({});
        }

        engine.setAlgorithm(other);
        QCOMPARE(second->splitRatio(), 0.7);
        // The desktop that follows the global algorithm gets its values, and not the rule of the desktop that showed.
        QCOMPARE(follower->splitRatio(), 0.6);
        engine.setCurrentDesktop(2);
        engine.applyPerScreenConfig(s1, tree);
        engine.setAutotileScreens({s1});
        QCOMPARE(engine.tilingStateForScreen(s1), second);
        QCOMPARE(second->splitRatio(), 0.7);
    }

    /// An output goes away and comes back. A desktop gets its tuning back, also when it was not in view and runs
    /// another algorithm than the one in view. A desktop whose source changed in this time gets the new values.
    void aReplugKeepsTheTuningOfEachDesktop()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        fx.registry.registerAlgorithm(QStringLiteral("test-own-ratio"), new TestOwnRatioAlgorithm(&fx.registry));
        QHash<int, QVariantMap> assigned{
            {1, {{QStringLiteral("Algorithm"), QStringLiteral("test-tree")}}},
            {2, {{QStringLiteral("Algorithm"), QStringLiteral("test-own-ratio")}}},
            {3, {{QStringLiteral("SplitRatio"), 0.3}}},
        };
        const auto show = [&](int desktop) {
            engine.setCurrentDesktop(desktop);
            engine.applyPerScreenConfig(s1, assigned.value(desktop));
            engine.setAutotileScreens({s1});
            return engine.tilingStateForScreen(s1);
        };
        const auto replug = [&] {
            const QStringList parked = engine.parkOutput(s1);
            QCOMPARE(parked.size(), 3);
            engine.setAutotileScreens({});
            engine.pruneStatesForRemovedScreen(s1);
            show(1);
            for (const QString& window : parked) {
                QVERIFY(engine.readoptParked(window, s1, s1));
            }
        };
        const QJsonObject bag{{QStringLiteral("columns"), 3}};
        QHash<int, qreal> tuned;
        for (const int desktop : {3, 2, 1}) {
            TilingState* const state = show(desktop);
            const QString window = QStringLiteral("on%1").arg(desktop);
            engine.windowOpened(window, s1);
            engine.windowFocused(window, s1);
            engine.increaseMasterRatio(0.1);
            engine.increaseMasterCount();
            state->setScriptState(bag);
            tuned.insert(desktop, state->splitRatio());
        }
        const int masters = engine.tilingStateForScreen(s1)->masterCount();
        QCOMPARE(tuned.value(2), 0.7);
        replug();
        if (QTest::currentTestFailed()) {
            return;
        }
        for (const int desktop : {1, 2, 3}) {
            const TilingState* const state = show(desktop);
            QCOMPARE(state->splitRatio(), tuned.value(desktop));
            QCOMPARE(state->masterCount(), masters);
            QCOMPARE(state->scriptState(), bag);
        }

        show(1);
        assigned[1].insert(QStringLiteral("SplitRatio"), 0.35);
        assigned[2] = {{QStringLiteral("Algorithm"), QStringLiteral("test-tree")}};
        replug();
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(show(1)->splitRatio(), 0.35);
        QCOMPARE(show(1)->masterCount(), masters);
        QCOMPARE(show(2)->splitRatio(), 0.5);
        QCOMPARE(show(2)->masterCount(), masters - 1);
        QVERIFY(show(2)->scriptState().isEmpty());
        QCOMPARE(show(3)->splitRatio(), tuned.value(3));

        // Another algorithm for the desktop that shows, with the same rule for the ratio.
        engine.windowFocused(QStringLiteral("on1"), s1);
        show(1);
        engine.increaseMasterRatio(0.1);
        QCOMPARE(show(1)->splitRatio(), 0.45);
        assigned[1].insert(QStringLiteral("Algorithm"), QStringLiteral("test-own-ratio"));
        replug();
        if (QTest::currentTestFailed()) {
            return;
        }
        QCOMPARE(show(1)->splitRatio(), 0.35);
        QCOMPARE(show(1)->masterCount(), masters - 1);
    }

    /// When the output comes back, the engine can use the wrong desktop for a moment. That makes an empty state, which
    /// must not take the place of the desktop that was there.
    void aReplugGivesADesktopItsTuningOverAnEmptyState()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString w1 = QStringLiteral("w1");
        fx.registry.registerAlgorithm(QStringLiteral("test-own-ratio"), new TestOwnRatioAlgorithm(&fx.registry));
        const QVariantMap own{{QStringLiteral("Algorithm"), QStringLiteral("test-own-ratio")}};
        engine.setCurrentDesktop(1);
        engine.windowOpened(w1, s1);
        engine.windowFocused(w1, s1);
        engine.increaseMasterRatio(0.2);
        engine.increaseMasterCount();
        const int count = engine.tilingStateForScreen(s1)->masterCount();
        QCOMPARE(engine.parkOutput(s1), QStringList{w1});
        engine.setAutotileScreens({});
        engine.pruneStatesForRemovedScreen(s1);

        engine.applyPerScreenConfig(s1, own);
        engine.setAutotileScreens({s1});
        engine.setCurrentDesktop(2);
        QVERIFY(engine.readoptParked(w1, s1, s1));
        engine.setCurrentDesktop(1);
        engine.clearPerScreenConfig(s1);
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QVERIFY(state->containsWindow(w1));
        QCOMPARE(state->splitRatio(), 0.7);
        QCOMPARE(state->masterCount(), count);
    }

    /// The output is back and shows its first desktop. Another window goes to the second desktop before the windows
    /// that were there. The second desktop still runs its own algorithm and gets its tuning back.
    void aReplugGivesADesktopItsTuningAfterAnotherWindow()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString w2 = QStringLiteral("w2");
        fx.registry.registerAlgorithm(QStringLiteral("test-own-ratio"), new TestOwnRatioAlgorithm(&fx.registry));
        const QVariantMap own{{QStringLiteral("Algorithm"), QStringLiteral("test-own-ratio")}};
        engine.setCurrentDesktop(2);
        engine.applyPerScreenConfig(s1, own);
        engine.windowOpened(w2, s1);
        engine.windowFocused(w2, s1);
        engine.increaseMasterRatio(0.1);
        QCOMPARE(engine.parkOutput(s1), QStringList{w2});
        engine.setAutotileScreens({});
        engine.pruneStatesForRemovedScreen(s1);

        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({s1});
        PhosphorEngine::IPlacementEngine::HandoffContext handoff;
        handoff.windowId = QStringLiteral("other");
        handoff.toScreenId = s1;
        handoff.toDesktop = 2;
        engine.handoffReceive(handoff);
        QVERIFY(engine.readoptParked(w2, s1, s1));
        engine.setCurrentDesktop(2);
        engine.applyPerScreenConfig(s1, own);
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QVERIFY(state->containsWindow(handoff.windowId));
        QVERIFY(state->containsWindow(w2));
        QCOMPARE(state->splitRatio(), 0.7);
    }

    /// A bundled layout with memory makes its split tree with the second window. The ratio of a rule holds from the
    /// first window on. The tree and the ratio both come back with an output.
    void aLayoutWithMemoryKeepsItsRatio()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString memory = QStringLiteral("dwindle-memory");
        auto* const script = new LuauTileAlgorithm(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR)
                                                       + QStringLiteral("/algorithms/dwindle-memory.luau"),
                                                   nullptr, &fx.registry);
        QVERIFY(script->isValid());
        fx.registry.registerAlgorithm(memory, script);
        const QVariantMap rule{{QStringLiteral("Algorithm"), memory}, {QStringLiteral("SplitRatio"), 0.3}};
        engine.applyPerScreenConfig(s1, rule);
        engine.windowOpened(QStringLiteral("w1"), s1);
        QCoreApplication::processEvents();
        const TilingState* state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.3);
        engine.windowOpened(QStringLiteral("w2"), s1);
        QCoreApplication::processEvents();
        QVERIFY(state->splitTree());
        QCOMPARE(state->splitTree()->root()->splitRatio, 0.3);

        engine.windowFocused(QStringLiteral("w2"), s1);
        engine.increaseMasterRatio(0.4);
        QCOMPARE(state->splitRatio(), 0.7);
        const QStringList parked = engine.parkOutput(s1);
        engine.setAutotileScreens({});
        engine.pruneStatesForRemovedScreen(s1);
        engine.applyPerScreenConfig(s1, rule);
        engine.setAutotileScreens({s1});
        for (const QString& window : parked) {
            QVERIFY(engine.readoptParked(window, s1, s1));
            QCoreApplication::processEvents();
        }
        state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.7);
        QCOMPARE(state->splitTree()->root()->splitRatio, 0.3);
    }

    /// The user resizes a split of a layout with memory. The split stays when the layout goes away and comes back.
    void aLayoutWithMemoryKeepsTheSplitsOfTheUser_data()
    {
        QTest::addColumn<QString>("away");
        for (const char* const away : {"toggle", "toggle to another layout with memory", "another desktop", "output",
                                       "another layout without memory", "another layout with memory"}) {
            QTest::newRow(away) << QString::fromLatin1(away);
        }
    }

    void aLayoutWithMemoryKeepsTheSplitsOfTheUser()
    {
        QFETCH(QString, away);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString stack = QStringLiteral("master-stack");
        auto* const script = new LuauTileAlgorithm(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR)
                                                       + QStringLiteral("/algorithms/master-stack.luau"),
                                                   nullptr, &fx.registry);
        QVERIFY(script->isValid());
        fx.registry.registerAlgorithm(stack, script);
        fx.registry.registerAlgorithm(QStringLiteral("test-own-ratio"), new TestOwnRatioAlgorithm(&fx.registry));
        const QVariantMap tree{{QStringLiteral("Algorithm"), QStringLiteral("test-tree")}};
        const QVariantMap flat{{QStringLiteral("Algorithm"), stack}};
        engine.setCurrentDesktop(1);
        engine.applyPerScreenConfig(s1, tree);
        for (const QString& window : {QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}) {
            engine.windowOpened(window, s1);
            QCoreApplication::processEvents();
        }
        engine.tilingStateForScreen(s1)->splitTree()->resizeSplit(QStringLiteral("w1"), 0.8);
        QVariantMap back = tree;
        double expected = 0.8;
        if (away == QLatin1String("toggle")) {
            engine.setAutotileScreens({});
        } else if (away == QLatin1String("another desktop")) {
            engine.setCurrentDesktop(2);
            engine.applyPerScreenConfig(s1, flat);
            engine.windowOpened(QStringLiteral("other"), s1);
            QCoreApplication::processEvents();
            engine.setCurrentDesktop(1);
        } else if (away == QLatin1String("output")) {
            const QStringList parked = engine.parkOutput(s1);
            QCOMPARE(parked.size(), 3);
            engine.setAutotileScreens({});
            engine.pruneStatesForRemovedScreen(s1);
            engine.applyPerScreenConfig(s1, tree);
            engine.setAutotileScreens({s1});
            for (const QString& window : parked) {
                QVERIFY(engine.readoptParked(window, s1, s1));
                QCoreApplication::processEvents();
            }
        } else if (away == QLatin1String("another layout without memory")) {
            engine.applyPerScreenConfig(s1, flat);
            expected = 0.5;
        } else {
            if (away.startsWith(QLatin1String("toggle"))) {
                engine.setAutotileScreens({});
            }
            back = {{QStringLiteral("Algorithm"), QStringLiteral("test-own-ratio")}};
        }
        engine.applyPerScreenConfig(s1, back);
        engine.setAutotileScreens({s1});
        for (const QString& window : {QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}) {
            engine.windowOpened(window, s1);
        }
        engine.retile(s1);
        QCoreApplication::processEvents();
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->tiledWindowCount(), 3);
        QVERIFY(state->splitTree());
        QCOMPARE(state->splitTree()->root()->splitRatio, expected);
    }

    /// The output is back and shows another desktop. Two windows go to the desktop with memory first and make its split
    /// tree. The ratio of the user comes back with the first window that was there, also for this tree.
    void aRatioThatComesBackReachesANewSplitTree()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString w1 = QStringLiteral("w1");
        const QString memory = QStringLiteral("dwindle-memory");
        auto* const script = new LuauTileAlgorithm(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR)
                                                       + QStringLiteral("/algorithms/dwindle-memory.luau"),
                                                   nullptr, &fx.registry);
        QVERIFY(script->isValid());
        fx.registry.registerAlgorithm(memory, script);
        engine.setAlgorithm(memory);
        engine.setCurrentDesktop(2);
        engine.windowOpened(w1, s1);
        engine.windowFocused(w1, s1);
        engine.increaseMasterRatio(0.2);
        QCOMPARE(engine.parkOutput(s1), QStringList{w1});
        engine.setAutotileScreens({});
        engine.pruneStatesForRemovedScreen(s1);
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({s1});
        for (const QString& window : {QStringLiteral("other1"), QStringLiteral("other2")}) {
            PhosphorEngine::IPlacementEngine::HandoffContext handoff;
            handoff.windowId = window;
            handoff.toScreenId = s1;
            handoff.toDesktop = 2;
            engine.handoffReceive(handoff);
        }
        QVERIFY(engine.readoptParked(w1, s1, s1));
        engine.setCurrentDesktop(2);
        engine.retile(s1);
        QCoreApplication::processEvents();
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->tiledWindowCount(), 3);
        QCOMPARE(state->splitRatio(), 0.7);
        QVERIFY(state->splitTree());
        QCOMPARE(state->splitTree()->root()->splitRatio, 0.7);
    }

    /// Two windows go to a desktop out of view and make its split tree. The rule of the desktop that shows is only a
    /// guess for it. The tree gets the ratio of its own desktop when that one shows.
    void aLayoutWithMemoryTakesNoRatioOfAnotherDesktop_data()
    {
        QTest::addColumn<int>("ruleDesktop");
        QTest::addColumn<double>("expected");
        QTest::newRow("the rule is for the desktop that shows") << 1 << 0.5;
        QTest::newRow("the rule is for the desktop out of view") << 2 << 0.3;
    }

    void aLayoutWithMemoryTakesNoRatioOfAnotherDesktop()
    {
        QFETCH(int, ruleDesktop);
        QFETCH(double, expected);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QVariantMap rule{{QStringLiteral("SplitRatio"), 0.3}};
        engine.setCurrentDesktop(1);
        engine.applyPerScreenConfig(s1, ruleDesktop == 1 ? rule : QVariantMap{});
        for (const QString& window : {QStringLiteral("w1"), QStringLiteral("w2")}) {
            PhosphorEngine::IPlacementEngine::HandoffContext handoff;
            handoff.windowId = window;
            handoff.toScreenId = s1;
            handoff.toDesktop = 2;
            engine.handoffReceive(handoff);
        }
        engine.setCurrentDesktop(2);
        engine.applyPerScreenConfig(s1, ruleDesktop == 2 ? rule : QVariantMap{});
        engine.setAutotileScreens({s1});
        engine.retile(s1);
        QCoreApplication::processEvents();
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->tiledWindowCount(), 2);
        QCOMPARE(state->splitRatio(), expected);
        QVERIFY(state->splitTree());
        QCOMPARE(state->splitTree()->root()->splitRatio, expected);
    }

    /// Each state makes a split tree, also for a layout without memory. A switch to a layout with memory does not take
    /// the ratio of that tree.
    void aLayoutWithMemoryTakesNoTreeOfAnotherLayout_data()
    {
        QTest::addColumn<bool>("toggledOff");
        QTest::newRow("tiling on") << false;
        QTest::newRow("tiling off") << true;
    }

    void aLayoutWithMemoryTakesNoTreeOfAnotherLayout()
    {
        QFETCH(bool, toggledOff);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString stack = QStringLiteral("master-stack");
        auto* const script = new LuauTileAlgorithm(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR)
                                                       + QStringLiteral("/algorithms/master-stack.luau"),
                                                   nullptr, &fx.registry);
        QVERIFY(script->isValid());
        fx.registry.registerAlgorithm(stack, script);
        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), stack}, {QStringLiteral("SplitRatio"), 0.7}});
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowOpened(QStringLiteral("w2"), s1);
        QCoreApplication::processEvents();
        QCOMPARE(engine.tilingStateForScreen(s1)->splitRatio(), 0.7);
        if (toggledOff) {
            engine.setAutotileScreens({});
        }
        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), QStringLiteral("test-tree")}});
        if (toggledOff) {
            engine.setAutotileScreens({s1});
            engine.windowOpened(QStringLiteral("w1"), s1);
            engine.windowOpened(QStringLiteral("w2"), s1);
        }
        QCoreApplication::processEvents();
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.5);
        QVERIFY(state->splitTree());
        QCOMPARE(state->splitTree()->root()->splitRatio, 0.5);
    }

    /// A value for all screens reaches each desktop without a rule and no desktop with one. The rule of the desktop
    /// that shows says nothing about the others.
    void aValueForAllScreensKeepsTheRuleOfEachDesktop()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QVariantMap rule{{QStringLiteral("SplitRatio"), 0.3}, {QStringLiteral("MasterCount"), 2}};
        const auto show = [&](int desktop) {
            engine.setCurrentDesktop(desktop);
            engine.applyPerScreenConfig(s1, desktop == 2 ? rule : QVariantMap{});
            engine.setAutotileScreens({s1});
            return engine.tilingStateForScreen(s1);
        };
        const TilingState* const first = show(1);
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowFocused(QStringLiteral("w1"), s1);
        engine.increaseMasterRatio(0.2);
        engine.increaseMasterCount();
        const TilingState* const second = show(2);
        engine.setGlobalSplitRatio(0.6);
        engine.setGlobalMasterCount(4);
        QCOMPARE(first->splitRatio(), 0.6);
        QCOMPARE(first->masterCount(), 4);
        QCOMPARE(second->splitRatio(), 0.3);
        show(1);
        engine.setGlobalSplitRatio(0.65);
        engine.setGlobalMasterCount(5);
        QCOMPARE(show(2), second);
        QCOMPARE(second->splitRatio(), 0.3);
        QCOMPARE(second->masterCount(), 2);

        // The user tunes the desktop with the rule. The value for all screens is not for it, so a toggle keeps this.
        engine.windowOpened(QStringLiteral("w2"), s1);
        engine.windowFocused(QStringLiteral("w2"), s1);
        engine.increaseMasterRatio(0.1);
        engine.increaseMasterCount();
        engine.setGlobalSplitRatio(0.7);
        engine.setGlobalMasterCount(6);
        engine.setAutotileScreens({});
        QCOMPARE(show(2)->splitRatio(), 0.4);
        QCOMPARE(show(2)->masterCount(), 3);
    }

    /// The screen is toggled off on its second desktop and on again while the first one shows. A window that goes to
    /// the second desktop makes the state of that one, which gets back what the toggle-off kept.
    void aDesktopThatIsMadeOutOfViewGetsItsTuningBack()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        fx.registry.registerAlgorithm(QStringLiteral("test-own-ratio"), new TestOwnRatioAlgorithm(&fx.registry));
        const QVariantMap own{{QStringLiteral("Algorithm"), QStringLiteral("test-own-ratio")}};
        const QJsonObject bag{{QStringLiteral("columns"), 3}};
        engine.setCurrentDesktop(2);
        engine.applyPerScreenConfig(s1, own);
        engine.windowOpened(QStringLiteral("w2"), s1);
        engine.windowFocused(QStringLiteral("w2"), s1);
        engine.increaseMasterRatio(0.1);
        engine.tilingStateForScreen(s1)->setScriptState(bag);
        engine.setAutotileScreens({});
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens({s1});
        engine.windowOpened(QStringLiteral("w1"), s1);
        PhosphorEngine::IPlacementEngine::HandoffContext handoff;
        handoff.windowId = QStringLiteral("w1");
        handoff.toScreenId = s1;
        handoff.toDesktop = 2;
        engine.handoffRelease(handoff.windowId);
        engine.handoffReceive(handoff);
        engine.setCurrentDesktop(2);
        engine.applyPerScreenConfig(s1, own);
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QVERIFY(state->containsWindow(QStringLiteral("w1")));
        QCOMPARE(state->splitRatio(), 0.7);
        QCOMPARE(state->scriptState(), bag);
    }

    /// A split ratio from a rule is for the desktop of the rule. The user tuned the other desktop, which keeps
    /// that.
    void aRatioOverrideOfOneDesktopIsNotForTheOthers()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const auto show = [&engine, &s1](int desktop, const QVariantMap& overrides) {
            engine.setCurrentDesktop(desktop);
            if (overrides.isEmpty()) {
                engine.clearPerScreenConfig(s1);
            } else {
                engine.applyPerScreenConfig(s1, overrides);
            }
            engine.setAutotileScreens({s1});
            const QString window = QStringLiteral("on%1").arg(desktop);
            engine.windowOpened(window, s1);
            engine.windowFocused(window, s1);
            QCoreApplication::processEvents();
            return static_cast<TilingState*>(engine.stateForScreen(s1));
        };
        const QVariantMap rule{{QStringLiteral("SplitRatio"), 0.3}, {QStringLiteral("MasterCount"), 2}};
        TilingState* const first = show(1, {});
        QVERIFY(first != nullptr);
        const int masters = first->masterCount();
        engine.increaseMasterRatio(0.2);
        const TilingState* const second = show(2, rule);
        QVERIFY(second != nullptr && second != first);
        QCOMPARE(second->splitRatio(), 0.3);
        QCOMPARE(second->masterCount(), 2);
        QCOMPARE(show(1, {}), first);
        QCOMPARE(first->splitRatio(), 0.7);
        QCOMPARE(first->masterCount(), masters);

        // Without the rule, the desktop has the values of its algorithm.
        QCOMPARE(show(2, {}), second);
        QCOMPARE(second->splitRatio(), 0.5);
        QCOMPARE(second->masterCount(), masters);
    }

    void flatSplitTreePureMathAndClamping()
    {
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("w1"), 0.5);
        tree.insertAtEnd(QStringLiteral("w2"), 0.5);
        tree.insertAtEnd(QStringLiteral("w3"), 0.5);

        const QRect area(0, 0, 1200, 800);
        const int gap = 10;
        const QVector<QRect> expected = tree.applyGeometry(area, gap);

        const FlatSplitTree flat = FlatSplitTree::fromTree(tree);
        QCOMPARE(flat.leafCount(), 3);
        QCOMPARE(flat.leafWindowIds, tree.leafOrder());
        QCOMPARE(applyFlatGeometry(flat, area, gap), expected);

        // Moving w1's right edge owns root split (node 0).
        const int32_t splitIdx = flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Right);
        QCOMPARE(splitIdx, 0);
        // Screen boundary edges return -1.
        QCOMPARE(flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Left), -1);
        QCOMPARE(flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Top), -1);
        QCOMPARE(flat.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Bottom), -1);

        // Temporary ratio override changes proposed geometry without mutating tree.
        const qreal ratioBefore = tree.root()->splitRatio;
        const QRect splitRect = flat.subtreeBoundingRect(splitIdx, expected);
        const auto rawRatio = computeSplitRatioForEdgePosition(splitRect, gap, SplitTree::Edge::Right, 800);
        QVERIFY(rawRatio.has_value());

        const QVector<QSize> minSizes{QSize(300, 200), QSize(500, 200), QSize(500, 200)};
        const qreal clamped = clampSplitRatioToMinSizes(flat, splitIdx, splitRect, gap, *rawRatio, minSizes);
        const QVector<QRect> proposed = applyFlatGeometry(flat, area, gap, {{splitIdx, clamped}});
        QCOMPARE(proposed.size(), 3);
        QVERIFY(proposed[0].width() >= 300);
        QVERIFY(proposed[1].width() >= 500);
        QVERIFY(proposed[2].width() >= 500);
        // Live SplitTree was never mutated.
        QCOMPARE(tree.root()->splitRatio, ratioBefore);

        // Applying flat ratios updates the live tree cleanly.
        QVERIFY(applyFlatRatiosToTree(tree, {{splitIdx, clamped}}));
        QCOMPARE(tree.applyGeometry(area, gap), proposed);
    }

    void autotileSessionIncrementalMatchesSingleStepAndNoSideEffects()
    {
        AutotileFixture fx;
        const QString s1 = QStringLiteral("S1");
        const QString w1 = QStringLiteral("w1");
        const QString w2 = QStringLiteral("w2");

        fx.engine.windowOpened(w1, s1);
        fx.engine.windowOpened(w2, s1);
        QCoreApplication::processEvents();

        auto* state = static_cast<TilingState*>(fx.engine.stateForScreen(s1));
        QVERIFY(state != nullptr);
        QVERIFY(state->splitTree() != nullptr);
        const qreal initialRatio = state->splitTree()->root()->splitRatio;
        const QVector<QRect> initialZones = state->calculatedZones();
        QCOMPARE(initialZones.size(), 2);

        // Screen-boundary edges return nullopt.
        QVERIFY(!fx.engine.beginInteractiveResize(w1, ResizeEdge::Left, s1).has_value());
        QVERIFY(!fx.engine.beginInteractiveResize(w1, ResizeEdge::Top, s1).has_value());
        QVERIFY(!fx.engine.beginInteractiveResize(w2, ResizeEdge::Right, s1).has_value());

        QSignalSpy tiledSpy(&fx.engine, &AutotileEngine::windowsTiled);

        // Session 1: sequence of incremental updates ending at +180px.
        auto h1 = fx.engine.beginInteractiveResize(w1, ResizeEdge::Right, s1);
        QVERIFY(h1.has_value());
        LayoutProposal pStep;
        for (int dx : {20, 65, 120, 180}) {
            pStep = fx.engine.updateInteractiveResize(*h1, QPoint(dx, 0));
            QVERIFY(pStep.valid);
        }

        // Zero side effects during updateInteractiveResize.
        QCOMPARE(tiledSpy.count(), 0);
        QCOMPARE(state->splitTree()->root()->splitRatio, initialRatio);
        QCOMPARE(state->calculatedZones(), initialZones);

        // Session 2: single update with total +180px produces identical proposal.
        auto h2 = fx.engine.beginInteractiveResize(w1, ResizeEdge::Right, s1);
        QVERIFY(h2.has_value());
        const LayoutProposal pDirect = fx.engine.updateInteractiveResize(*h2, QPoint(180, 0));
        QVERIFY(pDirect.valid);
        QCOMPARE(pStep.frames, pDirect.frames);

        // w1 widened and w2 narrowed to keep gap-free layout.
        QVERIFY(pDirect.frameFor(w1).width() > initialZones[0].width());
        QVERIFY(pDirect.frameFor(w2).width() < initialZones[1].width());

        // Cancel session 2 restores ratio and invalidates h2.
        fx.engine.cancelInteractiveResize(*h2);
        QCOMPARE(state->splitTree()->root()->splitRatio, initialRatio);
        QVERIFY(!fx.engine.updateInteractiveResize(*h2, QPoint(50, 0)).valid);
        QVERIFY(!fx.engine.commitInteractiveResize(*h2));

        // Commit session 1 writes the new split ratio and retiles.
        QVERIFY(fx.engine.commitInteractiveResize(*h1));
        QCoreApplication::processEvents();
        QVERIFY(state->splitTree()->root()->splitRatio > initialRatio);
        QCOMPARE(state->calculatedZones()[0].width(), pDirect.frameFor(w1).width());
        QCOMPARE(state->calculatedZones()[1].width(), pDirect.frameFor(w2).width());

        // Stale handle h1 rejected after commit.
        QVERIFY(!fx.engine.updateInteractiveResize(*h1, QPoint(200, 0)).valid);
        QVERIFY(!fx.engine.commitInteractiveResize(*h1));
    }

    void autotileSessionFloatingRejectedAndMinSizesRespected()
    {
        AutotileFixture fx;
        const QString s1 = QStringLiteral("S1");
        const QString w1 = QStringLiteral("w1");
        const QString w2 = QStringLiteral("w2");
        const QString wFloat = QStringLiteral("wFloat");

        fx.engine.windowOpened(w1, s1, 400, 300);
        fx.engine.windowOpened(w2, s1, 500, 300);
        fx.engine.windowOpened(wFloat, s1);
        fx.engine.setWindowFloat(wFloat, true, s1);
        QCoreApplication::processEvents();

        // Floating window rejected.
        QVERIFY(!fx.engine.beginInteractiveResize(wFloat, ResizeEdge::Right, s1).has_value());

        auto handle = fx.engine.beginInteractiveResize(w1, ResizeEdge::Right, s1);
        QVERIFY(handle.has_value());

        // Push far right: w2 must never shrink below 500px.
        const LayoutProposal pushRight = fx.engine.updateInteractiveResize(*handle, QPoint(1000, 0));
        QVERIFY(pushRight.valid);
        QVERIFY2(pushRight.frameFor(w1).width() >= 400, "w1 below minimum width");
        QVERIFY2(pushRight.frameFor(w2).width() >= 500, "w2 below minimum width");

        // Push far left: w1 must never shrink below 400px.
        const LayoutProposal pushLeft = fx.engine.updateInteractiveResize(*handle, QPoint(-1000, 0));
        QVERIFY(pushLeft.valid);
        QVERIFY2(pushLeft.frameFor(w1).width() >= 400, "w1 below minimum width");
        QVERIFY2(pushLeft.frameFor(w2).width() >= 500, "w2 below minimum width");

        fx.engine.cancelInteractiveResize(*handle);
    }

    void windowTrackerRoutesSessionsAndKeyboardStep()
    {
        AutotileFixture tileFx(QRect(0, 0, 1200, 800));
        ScrollEngine scrollEngine(nullptr, nullptr);
        auto screenGeom = [](const QString&) {
            return QRect(0, 0, 1200, 800);
        };
        scrollEngine.setScreenGeometryProviders(screenGeom, screenGeom);
        scrollEngine.setActiveScreens({QStringLiteral("S2")});

        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry layoutRegistry(&ruleStore, QStringLiteral("layouts"));
        PhosphorZones::ZoneDetector zoneDetector;
        PhosphorEngineRuntime::Settings settings;

        PhosphorEngineRuntime::WindowTracker tracker(&layoutRegistry, &zoneDetector, &tileFx.screenManager, &settings,
                                                     nullptr, nullptr);
        tracker.setEngines(nullptr, &tileFx.engine, &scrollEngine);

        // Populate autotile screen S1.
        tileFx.engine.windowOpened(QStringLiteral("t1"), QStringLiteral("S1"));
        tileFx.engine.windowOpened(QStringLiteral("t2"), QStringLiteral("S1"));
        // Populate scroll screen S2.
        scrollEngine.windowOpened(QStringLiteral("sc1"), QStringLiteral("S2"));
        scrollEngine.windowOpened(QStringLiteral("sc2"), QStringLiteral("S2"));
        QCoreApplication::processEvents();

        // Route autotile session through WindowTracker.
        auto th = tracker.beginInteractiveResize(QStringLiteral("t1"), ResizeEdge::Right);
        QVERIFY(th.has_value());
        QCOMPARE(th->tag(), ResizeEngineTag::Autotile);
        const LayoutProposal tp = tracker.updateInteractiveResize(*th, QPoint(100, 0));
        QVERIFY(tp.valid);
        QVERIFY(tp.frameFor(QStringLiteral("t1")).width() > 600);
        tracker.cancelInteractiveResize(*th);

        // Route scroll session through WindowTracker.
        auto sh = tracker.beginInteractiveResize(QStringLiteral("sc1"), ResizeEdge::Right);
        QVERIFY(sh.has_value());
        QCOMPARE(sh->tag(), ResizeEngineTag::Scroll);
        const LayoutProposal sp = tracker.updateInteractiveResize(*sh, QPoint(120, 0));
        QVERIFY(sp.valid);
        QVERIFY(sp.frameFor(QStringLiteral("sc1")).width() > 600);
        tracker.cancelInteractiveResize(*sh);

        // Keyboard single-step helper runs begin -> update -> commit on both engines.
        auto* tState = static_cast<TilingState*>(tileFx.engine.stateForScreen(QStringLiteral("S1")));
        QVERIFY(tState != nullptr);
        const qreal ratioBefore = tState->splitTree()->root()->splitRatio;
        QVERIFY(tracker.resizeWindowInteractiveStep(QStringLiteral("t1"), ResizeEdge::Right, QPoint(80, 0)));
        QCoreApplication::processEvents();
        QVERIFY(tState->splitTree()->root()->splitRatio > ratioBefore);

        QVERIFY(tracker.resizeWindowInteractiveStep(QStringLiteral("sc1"), ResizeEdge::Right, QPoint(80, 0)));
        QCoreApplication::processEvents();
        auto* scState = static_cast<ScrollState*>(scrollEngine.stateForScreen(QStringLiteral("S2")));
        QVERIFY(scState != nullptr);
        QCOMPARE(scState->strip().columns().at(0).width.kind, ColumnWidth::Fixed);
    }

    void scriptedTierBLiveNeighborReflowAndBspSplits()
    {
        const bool hadDataDirs = qEnvironmentVariableIsSet("XDG_DATA_DIRS");
        const QByteArray prevDataDirs = qgetenv("XDG_DATA_DIRS");
        const bool hadDataHome = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        const QByteArray prevDataHome = qgetenv("XDG_DATA_HOME");
        const auto restoreEnv = qScopeGuard([&]() {
            if (hadDataDirs) {
                qputenv("XDG_DATA_DIRS", prevDataDirs);
            } else {
                qunsetenv("XDG_DATA_DIRS");
            }
            if (hadDataHome) {
                qputenv("XDG_DATA_HOME", prevDataHome);
            } else {
                qunsetenv("XDG_DATA_HOME");
            }
        });

        QTemporaryDir xdgRoot;
        QVERIFY(xdgRoot.isValid());
        QVERIFY(QDir().mkpath(xdgRoot.filePath(QStringLiteral("phosphor-works"))));
        const QString algoDir = QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR) + QStringLiteral("/algorithms");
        QVERIFY(QFile::link(algoDir, xdgRoot.filePath(QStringLiteral("phosphor-works/algorithms"))));
        qputenv("XDG_DATA_DIRS", xdgRoot.path().toUtf8());
        qputenv("XDG_DATA_HOME", xdgRoot.filePath(QStringLiteral("home")).toUtf8());

        // 1. master-stack: Tier-B live neighbor reflow during updateInteractiveResize
        {
            AutotileFixture fx(QRect(0, 0, 1200, 800));
            ScriptedAlgorithmLoader loader(QStringLiteral("phosphor-works/algorithms"), &fx.registry);
            loader.scanAndRegister(PhosphorFsLoader::LiveReload::Off);
            QVERIFY(fx.registry.algorithm(QStringLiteral("master-stack")) != nullptr);

            const QString s1 = QStringLiteral("S1");
            fx.engine.setAlgorithm(QStringLiteral("master-stack"));
            fx.engine.windowOpened(QStringLiteral("m1"), s1, 300, 200);
            fx.engine.windowOpened(QStringLiteral("s1"), s1, 350, 200);
            fx.engine.windowOpened(QStringLiteral("s2"), s1, 350, 200);
            QCoreApplication::processEvents();

            auto* state = static_cast<TilingState*>(fx.engine.stateForScreen(s1));
            QVERIFY(state != nullptr);
            const qreal initialRatio = state->splitRatio();
            const QVector<QRect> initialZones = state->calculatedZones();
            QCOMPARE(initialZones.size(), 3);

            QSignalSpy tiledSpy(&fx.engine, &AutotileEngine::windowsTiled);

            auto h1 = fx.engine.beginInteractiveResize(QStringLiteral("m1"), ResizeEdge::Right, s1);
            QVERIFY(h1.has_value());

            LayoutProposal pInc;
            for (int dx : {30, 75, 140}) {
                pInc = fx.engine.updateInteractiveResize(*h1, QPoint(dx, 0));
                QVERIFY(pInc.valid);
            }
            // Zero side effects on live TilingState during drag.
            QCOMPARE(tiledSpy.count(), 0);
            QCOMPARE(state->splitRatio(), initialRatio);
            QCOMPARE(state->calculatedZones(), initialZones);

            // Both stack neighbors must reflow live in the same proposal.
            QVERIFY(pInc.frameFor(QStringLiteral("m1")).width() > initialZones[0].width());
            QVERIFY(pInc.frameFor(QStringLiteral("s1")).width() < initialZones[1].width());
            QVERIFY(pInc.frameFor(QStringLiteral("s2")).width() < initialZones[2].width());
            QCOMPARE(pInc.frameFor(QStringLiteral("s1")).x(), pInc.frameFor(QStringLiteral("s2")).x());

            // Single-step update matches incremental sequence exactly.
            auto h2 = fx.engine.beginInteractiveResize(QStringLiteral("m1"), ResizeEdge::Right, s1);
            QVERIFY(h2.has_value());
            const LayoutProposal pDirect = fx.engine.updateInteractiveResize(*h2, QPoint(140, 0));
            QCOMPARE(pInc.frames, pDirect.frames);

            // Min-size clamping prevents shrinking stack neighbors below 350px.
            const LayoutProposal pExtreme = fx.engine.updateInteractiveResize(*h2, QPoint(900, 0));
            QVERIFY(pExtreme.valid);
            QVERIFY(pExtreme.frameFor(QStringLiteral("s1")).width() >= 350);
            QVERIFY(pExtreme.frameFor(QStringLiteral("s2")).width() >= 350);

            fx.engine.cancelInteractiveResize(*h2);
            QCOMPARE(state->splitRatio(), initialRatio);

            QHash<QString, QRect> finalFrames;
            for (const auto& entry : pDirect.frames) {
                finalFrames.insert(entry.windowId, entry.geometry);
            }
            QVERIFY(fx.engine.commitInteractiveResize(*h1, finalFrames));
            QCoreApplication::processEvents();
            QVERIFY(state->splitRatio() > initialRatio);
            QCOMPARE(state->calculatedZones().size(), 3);
            QCOMPARE(state->calculatedZones()[0].width(), pDirect.frameFor(QStringLiteral("m1")).width());
            QCOMPARE(state->calculatedZones()[1].width(), pDirect.frameFor(QStringLiteral("s1")).width());
        }

        // 2. bsp (default algorithm): 4-window corner drag adjusts H and V splits
        // independently without disturbing the right column's own horizontal split.
        {
            AutotileFixture fx(QRect(0, 0, 1600, 900));
            ScriptedAlgorithmLoader loader(QStringLiteral("phosphor-works/algorithms"), &fx.registry);
            loader.scanAndRegister(PhosphorFsLoader::LiveReload::Off);
            QVERIFY(fx.registry.algorithm(QStringLiteral("bsp")) != nullptr);
            QVERIFY(fx.registry.algorithm(QStringLiteral("bsp"))->supportsResizeHook());

            const QString s1 = QStringLiteral("S1");
            fx.engine.setAlgorithm(QStringLiteral("bsp"));
            fx.engine.windowOpened(QStringLiteral("b0"), s1);
            fx.engine.windowOpened(QStringLiteral("b1"), s1);
            fx.engine.windowOpened(QStringLiteral("b2"), s1);
            fx.engine.windowOpened(QStringLiteral("b3"), s1);
            QCoreApplication::processEvents();

            auto* state = static_cast<TilingState*>(fx.engine.stateForScreen(s1));
            QVERIFY(state != nullptr);
            const QVector<QRect> initZones = state->calculatedZones();
            QCOMPARE(initZones.size(), 4);

            auto h = fx.engine.beginInteractiveResize(QStringLiteral("b0"), ResizeEdge::Right | ResizeEdge::Bottom, s1);
            QVERIFY(h.has_value());
            const LayoutProposal p = fx.engine.updateInteractiveResize(*h, QPoint(150, 100));
            QVERIFY(p.valid);
            QVERIFY(state->scriptState().isEmpty()); // no side effect during drag

            // b0 grows in width and height. b1 grows in width and shrinks in height.
            QVERIFY(p.frameFor(QStringLiteral("b0")).width() > initZones[0].width());
            QVERIFY(p.frameFor(QStringLiteral("b0")).height() > initZones[0].height());
            QCOMPARE(p.frameFor(QStringLiteral("b1")).width(), p.frameFor(QStringLiteral("b0")).width());
            QVERIFY(p.frameFor(QStringLiteral("b1")).height() < initZones[1].height());
            // Right column (b2, b3) narrows in width, and keeps its own split height unchanged.
            QVERIFY(p.frameFor(QStringLiteral("b2")).width() < initZones[2].width());
            QCOMPARE(p.frameFor(QStringLiteral("b2")).height(), initZones[2].height());
            QCOMPARE(p.frameFor(QStringLiteral("b3")).height(), initZones[3].height());

            QHash<QString, QRect> finalFrames;
            for (const auto& entry : p.frames) {
                finalFrames.insert(entry.windowId, entry.geometry);
            }
            QVERIFY(fx.engine.commitInteractiveResize(*h, finalFrames));
            QCoreApplication::processEvents();
            QVERIFY(!state->scriptState().isEmpty());
            QCOMPARE(state->calculatedZones().size(), 4);
            QCOMPARE(state->calculatedZones()[0], p.frameFor(QStringLiteral("b0")));
            QCOMPARE(state->calculatedZones()[1], p.frameFor(QStringLiteral("b1")));
            QCOMPARE(state->calculatedZones()[2], p.frameFor(QStringLiteral("b2")));
            QCOMPARE(state->calculatedZones()[3], p.frameFor(QStringLiteral("b3")));
        }
    }

    void scriptedAlgorithmLiveResize_data()
    {
        QTest::addColumn<QString>("algoId");
        QTest::addColumn<bool>("vertical");
        QTest::newRow("columns") << QStringLiteral("columns") << false;
        QTest::newRow("rows") << QStringLiteral("rows") << true;
        QTest::newRow("three-column") << QStringLiteral("three-column") << false;
        QTest::newRow("centered-master") << QStringLiteral("centered-master") << false;
    }

    void scriptedAlgorithmLiveResize()
    {
        QFETCH(QString, algoId);
        QFETCH(bool, vertical);

        const bool hadDataDirs = qEnvironmentVariableIsSet("XDG_DATA_DIRS");
        const QByteArray prevDataDirs = qgetenv("XDG_DATA_DIRS");
        const bool hadDataHome = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        const QByteArray prevDataHome = qgetenv("XDG_DATA_HOME");
        const auto restoreEnv = qScopeGuard([&]() {
            if (hadDataDirs) {
                qputenv("XDG_DATA_DIRS", prevDataDirs);
            } else {
                qunsetenv("XDG_DATA_DIRS");
            }
            if (hadDataHome) {
                qputenv("XDG_DATA_HOME", prevDataHome);
            } else {
                qunsetenv("XDG_DATA_HOME");
            }
        });

        QTemporaryDir xdgRoot;
        QVERIFY(xdgRoot.isValid());
        QVERIFY(QDir().mkpath(xdgRoot.filePath(QStringLiteral("phosphor-works"))));
        const QString algoDir = QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR) + QStringLiteral("/algorithms");
        QVERIFY(QFile::link(algoDir, xdgRoot.filePath(QStringLiteral("phosphor-works/algorithms"))));
        qputenv("XDG_DATA_DIRS", xdgRoot.path().toUtf8());
        qputenv("XDG_DATA_HOME", xdgRoot.filePath(QStringLiteral("home")).toUtf8());

        AutotileFixture fx(QRect(0, 0, 1500, 900));
        ScriptedAlgorithmLoader loader(QStringLiteral("phosphor-works/algorithms"), &fx.registry);
        loader.scanAndRegister(PhosphorFsLoader::LiveReload::Off);
        QVERIFY(fx.registry.algorithm(algoId) != nullptr);
        QVERIFY(fx.registry.algorithm(algoId)->supportsResizeHook());

        const QString s1 = QStringLiteral("S1");
        fx.engine.setAlgorithm(algoId);
        fx.engine.windowOpened(QStringLiteral("w0"), s1);
        fx.engine.windowOpened(QStringLiteral("w1"), s1);
        fx.engine.windowOpened(QStringLiteral("w2"), s1);
        QCoreApplication::processEvents();

        auto* state = static_cast<TilingState*>(fx.engine.stateForScreen(s1));
        QVERIFY(state != nullptr);
        const QVector<QRect> initZones = state->calculatedZones();
        QCOMPARE(initZones.size(), 3);

        const ResizeEdge edge = vertical ? ResizeEdge::Bottom : ResizeEdge::Right;
        const QPoint delta = vertical ? QPoint(0, 90) : QPoint(90, 0);

        auto h = fx.engine.beginInteractiveResize(QStringLiteral("w0"), edge, s1);
        QVERIFY(h.has_value());
        const LayoutProposal p = fx.engine.updateInteractiveResize(*h, delta);
        QVERIFY(p.valid);
        if (vertical) {
            QVERIFY(p.frameFor(QStringLiteral("w0")).height() > initZones[0].height());
            QVERIFY(p.frameFor(QStringLiteral("w1")).height() < initZones[1].height());
        } else {
            QVERIFY(p.frameFor(QStringLiteral("w0")).width() > initZones[0].width());
            QVERIFY(p.frameFor(QStringLiteral("w1")).width() < initZones[1].width());
        }

        // Pass finalFrames directly from proposal.frames to verify commit does not
        // double-apply deltas on symmetric algorithms (three-column, centered-master).
        QHash<QString, QRect> finalFrames;
        for (const auto& entry : p.frames) {
            finalFrames.insert(entry.windowId, entry.geometry);
        }
        QVERIFY(fx.engine.commitInteractiveResize(*h, finalFrames));
        QCoreApplication::processEvents();
        QCOMPARE(state->calculatedZones().size(), 3);
        QCOMPARE(state->calculatedZones()[0], p.frameFor(QStringLiteral("w0")));
        QCOMPARE(state->calculatedZones()[1], p.frameFor(QStringLiteral("w1")));
        QCOMPARE(state->calculatedZones()[2], p.frameFor(QStringLiteral("w2")));
    }
};

QTEST_MAIN(TestInteractiveResize)
#include "test_interactive_resize.moc"
