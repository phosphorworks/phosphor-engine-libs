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
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/LuauTileAlgorithm.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/SplitTreeResize.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorZones/AssignmentEntry.h>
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
    explicit TestOwnRatioAlgorithm(QObject* parent = nullptr, qreal ratio = 0.6)
        : TestSplitTreeAlgorithm(parent)
        , m_ratio(ratio)
    {
    }

    qreal defaultSplitRatio() const noexcept override
    {
        return m_ratio;
    }

private:
    qreal m_ratio;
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

    /// Each test has settings of its own. The settings write their file, and the next run would read it.
    void init()
    {
        m_home = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid());
        for (const char* variable : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString root = m_home->filePath(QString::fromLatin1(variable));
            QVERIFY(QDir().mkpath(root));
            qputenv(variable, QFile::encodeName(root));
        }
    }

    void cleanup()
    {
        m_home.reset();
    }

    /// Every settings change refreshes the engine, also a new color. The refresh brings the values of the global
    /// algorithm, and a screen that runs another algorithm keeps its own.
    void settingsRefreshKeepsTheRatioOfAScreenWithItsOwnAlgorithm()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        // The engine reads the global values again when its own write of an algorithm change is over.
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowOpened(QStringLiteral("w2"), s1);
        QCoreApplication::processEvents();
        auto* state = static_cast<TilingState*>(engine.stateForScreen(s1));
        QVERIFY(state != nullptr);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.5);

        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), own}});
        QCOMPARE(state->splitRatio(), 0.6);
        const int masters = state->masterCount();
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.6);

        // A new tuning of the global algorithm is not one of the algorithm on this screen.
        const auto tuneGlobalAlgorithm = [&settings](double ratio, int count) {
            settings.setAutotilePerAlgorithmSettings(
                {{QStringLiteral("test-tree"),
                  QVariantMap{{QStringLiteral("splitRatio"), ratio}, {QStringLiteral("masterCount"), count}}}});
        };
        tuneGlobalAlgorithm(0.4, masters + 1);
        // The second refresh finds the live values of the global algorithm unequal to the global settings.
        for (int refresh = 0; refresh < 2; ++refresh) {
            engine.refreshConfigFromSettings();
            QCOMPARE(engine.config()->splitRatio, 0.4);
            QCOMPARE(engine.config()->masterCount, masters + 1);
            QCOMPARE(state->splitRatio(), 0.6);
            QCOMPARE(state->masterCount(), masters);
        }

        // Another desktop of the screen starts with the same values.
        const auto openDesktop = [&engine, &s1](int desktop) {
            engine.setCurrentDesktop(desktop);
            engine.windowOpened(QStringLiteral("on%1").arg(desktop), s1);
            QCoreApplication::processEvents();
            return static_cast<TilingState*>(engine.stateForScreen(s1));
        };
        const TilingState* second = openDesktop(2);
        QVERIFY(second != nullptr && second != state);
        QCOMPARE(second->splitRatio(), 0.6);
        QCOMPARE(second->masterCount(), masters);

        // A new global value is for the global algorithm, also when this one has a saved value.
        settings.setAutotileSplitRatio(0.7);
        settings.setAutotileMasterCount(masters + 2);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.7);
        QCOMPARE(engine.config()->masterCount, masters + 2);
        for (const TilingState* each : {const_cast<const TilingState*>(state), second}) {
            QCOMPARE(each->splitRatio(), 0.6);
            QCOMPARE(each->masterCount(), masters);
        }

        // The user tunes the screen, and its algorithm becomes the global one. Nothing is new for this screen.
        engine.windowFocused(QStringLiteral("on2"), s1);
        engine.increaseMasterRatio(0.1);
        QCOMPARE(second->splitRatio(), 0.7);
        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.algorithm(), own);
        QCOMPARE(second->splitRatio(), 0.7);
        QCOMPARE(state->splitRatio(), 0.6);
        // The switch wrote the values of the new algorithm to the settings. That is no change by the user, also when
        // it is on disk.
        engine.refreshConfigFromSettings();
        QVERIFY(writeBackOver.wait());
        engine.refreshConfigFromSettings();
        QCOMPARE(second->splitRatio(), 0.7);
        QCOMPARE(state->splitRatio(), 0.6);
    }

    /// The user tunes one desktop. A refresh with no new value keeps that, and a new tuning of the algorithm reaches
    /// every desktop.
    void settingsRefreshKeepsATunedRatioUntilTheAlgorithmHasANewOne()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        const auto tune = [&engine, &settings](double ratio) {
            settings.setAutotilePerAlgorithmSettings(
                {{QStringLiteral("test-tree"), QVariantMap{{QStringLiteral("splitRatio"), ratio}}}});
            engine.refreshConfigFromSettings();
        };
        const auto openDesktop = [&engine, &s1](int desktop) {
            engine.setCurrentDesktop(desktop);
            engine.windowOpened(QStringLiteral("on%1").arg(desktop), s1);
            engine.windowFocused(QStringLiteral("on%1").arg(desktop), s1);
            QCoreApplication::processEvents();
            return static_cast<TilingState*>(engine.stateForScreen(s1));
        };
        tune(0.4);
        const TilingState* second = openDesktop(2);
        const TilingState* first = openDesktop(1);
        QVERIFY(first != nullptr && second != nullptr && first != second);
        QCOMPARE(first->splitRatio(), 0.4);
        QCOMPARE(second->splitRatio(), 0.4);

        engine.increaseMasterRatio(0.1);
        engine.increaseMasterCount();
        const int masters = second->masterCount();
        QCOMPARE(first->splitRatio(), 0.5);
        QCOMPARE(first->masterCount(), masters + 1);
        engine.refreshConfigFromSettings();
        QCOMPARE(first->splitRatio(), 0.5);
        QCOMPARE(first->masterCount(), masters + 1);

        tune(0.45);
        QCOMPARE(first->masterCount(), masters + 1);
        QCOMPARE(first->splitRatio(), 0.45);
        QCOMPARE(second->splitRatio(), 0.45);
    }

    /// A global setter changes the live values and not the settings. A later refresh for another reason keeps them,
    /// and what the user tuned after it.
    void settingsRefreshKeepsTheValuesOfTheGlobalSetters()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowFocused(QStringLiteral("w1"), s1);
        QCoreApplication::processEvents();
        const auto* const state = static_cast<TilingState*>(engine.stateForScreen(s1));
        QVERIFY(state != nullptr);
        engine.setGlobalSplitRatio(0.65);
        engine.setGlobalMasterCount(3);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.65);
        QCOMPARE(state->masterCount(), 3);
        engine.increaseMasterRatio(0.1);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.75);
        QCOMPARE(engine.config()->splitRatio, 0.65);
    }

    /// The runtime gives each screen the default algorithm as an override. The user takes a new default with its
    /// own tuning: the engine reads the settings first and gets the new override after that.
    void aNewDefaultAlgorithmBringsItsTuningToTheScreens()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        settings.setAutotilePerAlgorithmSettings(
            {{own, QVariantMap{{QStringLiteral("splitRatio"), 0.35}, {QStringLiteral("masterCount"), 3}}}});
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), tree}});
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowFocused(QStringLiteral("w1"), s1);
        QCoreApplication::processEvents();
        const auto* const state = static_cast<TilingState*>(engine.stateForScreen(s1));
        QVERIFY(state != nullptr);
        QCOMPARE(state->splitRatio(), 0.5);
        const double keyBefore = settings.autotileSplitRatio();
        const int countBefore = settings.autotileMasterCount();

        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), own}});
        QCOMPARE(state->splitRatio(), 0.35);
        QCOMPARE(state->masterCount(), 3);

        // A reload brings the settings back that the engine has not saved yet. The user changed nothing, so the
        // screen keeps its tuning.
        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), tree}});
        engine.increaseMasterRatio(0.1);
        const qreal tuned = state->splitRatio();
        settings.setAutotileSplitRatio(keyBefore);
        settings.setAutotileMasterCount(countBefore);
        engine.refreshConfigFromSettings();
        QVERIFY(writeBackOver.wait());
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), tuned);

        // A value that the user sets after that reaches the global algorithm.
        settings.setAutotileSplitRatio(0.25);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), tuned);
        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), own}});
        QCOMPARE(state->splitRatio(), 0.25);
    }

    /// The user sets a new value for an algorithm that is not the global one. It reaches the screens that run this
    /// algorithm, also one that is toggled off, and ends what the user tuned there.
    void aNewValueOfAnAlgorithmReachesTheScreensThatRunIt()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        const QVariantMap pinned{{QStringLiteral("Algorithm"), own}};
        const auto save = [&](double ratio, int count) {
            settings.setAutotilePerAlgorithmSettings(
                {{own, QVariantMap{{QStringLiteral("splitRatio"), ratio}, {QStringLiteral("masterCount"), count}}}});
            engine.refreshConfigFromSettings();
        };
        const auto tune = [&] {
            engine.windowOpened(QStringLiteral("w1"), s1);
            engine.windowFocused(QStringLiteral("w1"), s1);
            engine.increaseMasterRatio(0.1);
            engine.increaseMasterCount();
        };
        engine.applyPerScreenConfig(s1, pinned);
        tune();
        const TilingState* state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.7);
        const qreal global = engine.config()->splitRatio;
        save(0.35, 3);
        QCOMPARE(state->splitRatio(), 0.35);
        QCOMPARE(state->masterCount(), 3);
        QCOMPARE(engine.config()->splitRatio, global);

        tune();
        QCOMPARE(state->splitRatio(), 0.45);
        QCOMPARE(state->masterCount(), 4);
        engine.setAutotileScreens({});
        save(0.4, 2);
        engine.applyPerScreenConfig(s1, pinned);
        engine.setAutotileScreens({s1});
        state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.4);
        QCOMPARE(state->masterCount(), 2);
    }

    /// The user sets new global values, and maybe a new default algorithm at the same time. The values go to the
    /// algorithm that is global after that, unless it is new and has saved ones. They are saved for it, so they also
    /// stay when another one becomes global.
    void newGlobalValuesAreSavedForTheGlobalAlgorithm_data()
    {
        QTest::addColumn<bool>("switches");
        QTest::addColumn<bool>("isSaved");
        QTest::newRow("same default") << false << false;
        QTest::newRow("same default with saved values") << false << true;
        QTest::newRow("new default") << true << false;
        QTest::newRow("new default with saved values") << true << true;
    }

    void newGlobalValuesAreSavedForTheGlobalAlgorithm()
    {
        QFETCH(bool, switches);
        QFETCH(bool, isSaved);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(switches ? tree : own);
        if (isSaved) {
            settings.setAutotilePerAlgorithmSettings(
                {{own, QVariantMap{{QStringLiteral("splitRatio"), 0.35}, {QStringLiteral("masterCount"), 2}}}});
        }
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        const auto openDesktop = [&engine, &s1](int desktop, const QString& algorithm) {
            engine.setCurrentDesktop(desktop);
            engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), algorithm}});
            return const_cast<const TilingState*>(engine.tilingStateForScreen(s1));
        };
        const TilingState* const onTree = openDesktop(2, tree);
        const TilingState* const onOwn = openDesktop(1, own);
        QVERIFY(onTree != nullptr && onOwn != nullptr && onTree != onOwn);
        QCOMPARE(onTree->splitRatio(), 0.5);
        QCOMPARE(onOwn->splitRatio(), isSaved ? 0.35 : 0.6);

        // A profile brings a new default with its saved values, and maybe an old global value. The saved ones win.
        const bool savedWins = switches && isSaved;
        const double ratio = savedWins ? 0.35 : 0.7;
        const int count = savedWins ? 2 : 3;
        settings.setAutotileSplitRatio(0.7);
        settings.setAutotileMasterCount(3);
        settings.setDefaultAutotileAlgorithm(own);
        // The write of the engine must not look like a change by the user.
        for (int refresh = 0; refresh < 2; ++refresh) {
            engine.refreshConfigFromSettings();
            QCOMPARE(engine.algorithm(), own);
            QCOMPARE(engine.config()->splitRatio, ratio);
            QCOMPARE(engine.config()->masterCount, count);
            QCOMPARE(onOwn->splitRatio(), ratio);
            QCOMPARE(onOwn->masterCount(), count);
            QCOMPARE(onTree->splitRatio(), 0.5);
            QCOMPARE(onTree->masterCount(), 1);
        }
        const QVariantMap saved = settings.autotilePerAlgorithmSettings().value(own).toMap();
        QCOMPARE(saved.value(QStringLiteral("splitRatio")).toDouble(), ratio);
        QCOMPARE(saved.value(QStringLiteral("masterCount")).toInt(), count);
        QVERIFY(writeBackOver.wait());

        settings.setDefaultAutotileAlgorithm(tree);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.5);
        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, ratio);
        QCOMPARE(engine.config()->masterCount, count);
        // The next session.
        AutotileFixture later;
        later.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&later.registry));
        later.engine.setEngineSettings(&settings);
        later.engine.refreshConfigFromSettings();
        QCOMPARE(later.engine.config()->splitRatio, ratio);
        QCOMPARE(later.engine.config()->masterCount, count);
    }

    /// One global value is new. The other one keeps what is saved for the algorithm.
    void aNewGlobalRatioKeepsTheSavedMasterCount()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        settings.setAutotilePerAlgorithmSettings({{tree,
                                                   QVariantMap{{QStringLiteral("splitRatio"), 0.4},
                                                               {QStringLiteral("masterCount"), 2},
                                                               {QStringLiteral("maxWindows"), 7}}}});
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        settings.setAutotileSplitRatio(0.7);
        engine.refreshConfigFromSettings();
        const QVariantMap saved = settings.autotilePerAlgorithmSettings().value(tree).toMap();
        QCOMPARE(saved.value(QStringLiteral("splitRatio")).toDouble(), 0.7);
        QCOMPARE(saved.value(QStringLiteral("masterCount")).toInt(), 2);
        QCOMPARE(saved.value(QStringLiteral("maxWindows")).toInt(), 7);
        QCOMPARE(engine.config()->masterCount, 2);

        // The user saves values for the algorithm and global ones at the same time.
        settings.setAutotileSplitRatio(0.3);
        settings.setAutotileMasterCount(4);
        settings.setAutotileMaxWindows(6);
        settings.setAutotilePerAlgorithmSettings({{tree,
                                                   QVariantMap{{QStringLiteral("splitRatio"), 0.45},
                                                               {QStringLiteral("masterCount"), 3},
                                                               {QStringLiteral("maxWindows"), 8}}}});
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.45);
        QCOMPARE(engine.config()->masterCount, 3);
        QCOMPARE(engine.config()->maxWindows, 8);
    }

    /// The default of the global ratio is no choice of the user. The global algorithm goes back to its own default.
    void theDefaultGlobalRatioGivesTheAlgorithmItsOwn()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        const double byDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(own);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        const TilingState* const state = engine.tilingStateForScreen(s1);
        settings.setAutotileSplitRatio(0.7);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.7);
        settings.setAutotileSplitRatio(byDefault);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.6);
        QCOMPARE(engine.config()->splitRatio, 0.6);
    }

    /// The settings page removes the saved values of an algorithm when the user sets its defaults again. An older
    /// engine has written the values to the global settings too, and these do not come back, also not in the next
    /// session.
    void theDefaultsOfTheGlobalAlgorithmReachItsScreens_data()
    {
        QTest::addColumn<QString>("algorithm");
        QTest::newRow("another algorithm than an engine starts with") << QStringLiteral("test-own-ratio");
        QTest::newRow("the algorithm that an engine starts with") << AlgorithmRegistry::staticDefaultAlgorithmId();
    }

    void theDefaultsOfTheGlobalAlgorithmReachItsScreens()
    {
        QFETCH(QString, algorithm);
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(algorithm);
        settings.setAutotileSplitRatio(0.35);
        settings.setAutotileMasterCount(3);
        settings.setAutotilePerAlgorithmSettings(
            {{algorithm, QVariantMap{{QStringLiteral("splitRatio"), 0.35}, {QStringLiteral("masterCount"), 3}}}});
        for (int session = 0; session < 2; ++session) {
            AutotileFixture fx;
            AutotileEngine& engine = fx.engine;
            fx.registry.registerAlgorithm(algorithm, new TestOwnRatioAlgorithm(&fx.registry));
            QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
            engine.setEngineSettings(&settings);
            engine.refreshConfigFromSettings();
            const TilingState* const state = engine.tilingStateForScreen(QStringLiteral("S1"));
            if (session == 0) {
                QCOMPARE(state->splitRatio(), 0.35);
                QCOMPARE(state->masterCount(), 3);
                writeBackOver.wait(700);
                settings.setAutotilePerAlgorithmSettings({});
                engine.refreshConfigFromSettings();
            }
            QCOMPARE(state->splitRatio(), 0.6);
            QCOMPARE(state->masterCount(), 1);
            QCOMPARE(engine.config()->splitRatio, 0.6);
            QCOMPARE(engine.config()->masterCount, 1);
            QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
            QCOMPARE(settings.autotileMasterCount(), 1);
        }
    }

    /// An older engine kept the values of the global algorithm only in the global settings. They become the saved
    /// values of the algorithm, so a new ratio does not end the master count.
    void globalValuesOfAnOlderEngineStay()
    {
        PhosphorEngineRuntime::Settings settings;
        const QString own = QStringLiteral("test-own-ratio");
        settings.setDefaultAutotileAlgorithm(own);
        settings.setAutotileSplitRatio(0.7);
        settings.setAutotileMasterCount(3);
        for (const double ratio : {0.7, 0.4}) {
            AutotileFixture fx;
            AutotileEngine& engine = fx.engine;
            fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
            engine.setEngineSettings(&settings);
            engine.refreshConfigFromSettings();
            settings.setAutotileSplitRatio(ratio);
            engine.refreshConfigFromSettings();
            QCOMPARE(engine.config()->splitRatio, ratio);
            QCOMPARE(engine.config()->masterCount, 3);
            const QVariantMap saved = settings.autotilePerAlgorithmSettings().value(own).toMap();
            QCOMPARE(saved.value(QStringLiteral("splitRatio")).toDouble(), ratio);
            QCOMPARE(saved.value(QStringLiteral("masterCount")).toInt(), 3);
        }
    }

    /// The global values can be from another algorithm than the default one. An older engine wrote those of the
    /// algorithm that ran last. Or the user changes the default algorithm while no engine runs. The default algorithm
    /// takes none of them.
    void globalValuesOfAnotherAlgorithmStayAway_data()
    {
        QTest::addColumn<double>("ratio");
        QTest::addColumn<int>("masterCount");
        QTest::addColumn<bool>("isSaved");
        QTest::newRow("the default ratio of another algorithm") << 0.75 << 1 << false;
        QTest::newRow("the saved ratio of another algorithm") << 0.7 << 1 << true;
        QTest::newRow("the saved master count of another algorithm") << 0.35 << 3 << true;
    }

    void globalValuesOfAnotherAlgorithmStayAway()
    {
        QFETCH(double, ratio);
        QFETCH(int, masterCount);
        QFETCH(bool, isSaved);
        const QString own = QStringLiteral("test-own-ratio");
        const QString other = QStringLiteral("test-other-ratio");
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(own);
        settings.setAutotileSplitRatio(ratio);
        settings.setAutotileMasterCount(masterCount);
        if (isSaved) {
            settings.setAutotilePerAlgorithmSettings(
                {{other,
                  QVariantMap{{QStringLiteral("splitRatio"), ratio}, {QStringLiteral("masterCount"), masterCount}}}});
        }
        AutotileFixture fx;
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        fx.registry.registerAlgorithm(other, new TestOwnRatioAlgorithm(&fx.registry, 0.75));
        fx.engine.setEngineSettings(&settings);
        fx.engine.refreshConfigFromSettings();
        QCOMPARE(fx.engine.config()->splitRatio, 0.6);
        QCOMPARE(fx.engine.config()->masterCount, 1);
        QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
        QCOMPARE(settings.autotileMasterCount(), 1);
        QVERIFY(!settings.autotilePerAlgorithmSettings().contains(own));
    }

    /// The start algorithm runs from the first moment, so a global value that equals the default ratio of another
    /// algorithm can be a choice of the user. A value that is saved for another algorithm is none.
    void theStartAlgorithmTakesOnlyItsGlobalValues()
    {
        const QString start = AlgorithmRegistry::staticDefaultAlgorithmId();
        const QString other = QStringLiteral("test-other-ratio");
        for (const bool isSavedForAnother : {false, true}) {
            AlgorithmRegistry registry;
            registry.registerAlgorithm(start, new TestOwnRatioAlgorithm(&registry));
            registry.registerAlgorithm(other, new TestOwnRatioAlgorithm(&registry, 0.75));
            PhosphorEngineRuntime::Settings settings;
            const double keyByDefault = PhosphorTiles::AutotileDefaults::DefaultSplitRatio;
            settings.setDefaultAutotileAlgorithm(start);
            settings.setAutotileSplitRatio(0.75);
            settings.setAutotilePerAlgorithmSettings(
                isSavedForAnother ? QVariantMap{{other,
                                                 QVariantMap{{QStringLiteral("splitRatio"), 0.75},
                                                             {QStringLiteral("masterCount"), 2}}}}
                                  : QVariantMap{});
            AutotileEngine engine(nullptr, nullptr, nullptr, &registry);
            engine.setEngineSettings(&settings);
            engine.refreshConfigFromSettings();
            QCOMPARE(engine.config()->splitRatio, isSavedForAnother ? 0.6 : 0.75);
            QCOMPARE(settings.autotileSplitRatio(), isSavedForAnother ? keyByDefault : 0.75);
        }
    }

    /// The user picks another algorithm for now, and the default one stays the same. A new global value then goes to
    /// the default algorithm, also over its saved values.
    void aNewGlobalValueReachesTheDefaultAlgorithmFromAnotherOne()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        settings.setAutotilePerAlgorithmSettings({{tree, QVariantMap{{QStringLiteral("splitRatio"), 0.65}}}});
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.setAlgorithm(own);
        settings.setAutotileSplitRatio(0.7);
        settings.setAutotileMasterCount(3);
        settings.setAutotileMaxWindows(8);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.algorithm(), tree);
        QCOMPARE(engine.config()->splitRatio, 0.7);
        QCOMPARE(engine.config()->masterCount, 3);
        QCOMPARE(engine.config()->maxWindows, 8);
        const QVariantMap saved = settings.autotilePerAlgorithmSettings().value(tree).toMap();
        QCOMPARE(saved.value(QStringLiteral("splitRatio")).toDouble(), 0.7);

        // The user makes the other one the default. An engine write before the refresh does not hide that, so the
        // saved values of this one win.
        settings.setAutotilePerAlgorithmSettings(
            {{tree, saved}, {own, QVariantMap{{QStringLiteral("splitRatio"), 0.35}}}});
        engine.refreshConfigFromSettings();
        settings.setDefaultAutotileAlgorithm(own);
        engine.writeBackTuning();
        settings.setAutotileSplitRatio(0.3);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.35);
    }

    /// The user turns the default algorithm off and sets a new global value at the same time. The engine keeps its
    /// algorithm for the screens that name one, and the value is for this algorithm.
    void aNewGlobalValueStaysWithoutADefaultAlgorithm()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        settings.setAutotilePerAlgorithmSettings({{tree, QVariantMap{{QStringLiteral("splitRatio"), 0.65}}}});
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        settings.setDefaultAutotileAlgorithm(PhosphorZones::NoTilingAlgorithm);
        settings.setAutotileSplitRatio(0.7);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.algorithm(), tree);
        QCOMPARE(engine.config()->splitRatio, 0.7);
        QCOMPARE(settings.autotileSplitRatio(), 0.7);
    }

    /// The user changes the saved values of the global algorithm. A global value from before goes, because the next
    /// session could give it to another default algorithm. An unchanged one stays.
    void aNewSavedValueEndsTheOldGlobalOne()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(tree);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        settings.setAutotileSplitRatio(0.7);
        settings.setAutotileMasterCount(3);
        engine.refreshConfigFromSettings();
        QCOMPARE(settings.autotileSplitRatio(), 0.7);
        QCOMPARE(settings.autotileMasterCount(), 3);
        const auto save = [&](double ratio, int count) {
            settings.setAutotilePerAlgorithmSettings(
                {{tree, QVariantMap{{QStringLiteral("splitRatio"), ratio}, {QStringLiteral("masterCount"), count}}}});
            engine.refreshConfigFromSettings();
        };
        save(0.65, 3);
        QCOMPARE(engine.config()->splitRatio, 0.65);
        QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
        QCOMPARE(settings.autotileMasterCount(), 3);
        save(0.65, 2);
        QCOMPARE(engine.config()->masterCount, 2);
        QCOMPARE(settings.autotileMasterCount(), 1);
    }

    /// The engine saves a new global ratio for the algorithm. The global window limit still works after that, and a
    /// live value of a program does not get into the settings.
    void aSavedGlobalRatioLeavesTheOtherValues()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(own);
        settings.setAutotileMaxWindows(9);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.setGlobalMasterCount(3);
        const auto saved = [&settings, &own](const QString& key) {
            return settings.autotilePerAlgorithmSettings().value(own).toMap().value(key).toInt();
        };
        settings.setAutotileSplitRatio(0.7);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->masterCount, 3);
        QCOMPARE(saved(QStringLiteral("masterCount")), 1);
        QCOMPARE(settings.autotileMasterCount(), 1);
        QCOMPARE(saved(QStringLiteral("maxWindows")), 9);

        settings.setAutotileMaxWindows(8);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->maxWindows, 8);
        QCOMPARE(saved(QStringLiteral("maxWindows")), 8);
        QCOMPARE(engine.config()->splitRatio, 0.7);
    }

    /// The engine saves a new global ratio for the algorithm. A reload before that is on disk does not lose it.
    void aReloadKeepsWhatTheEngineSaves()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        settings.setAutotileSplitRatio(0.7);
        engine.refreshConfigFromSettings();
        const QVariantMap saved = settings.autotilePerAlgorithmSettings();
        QVERIFY(saved.contains(tree));
        settings.setAutotilePerAlgorithmSettings({});
        engine.refreshConfigFromSettings();
        QCOMPARE(settings.autotilePerAlgorithmSettings(), saved);
        QCOMPARE(engine.config()->splitRatio, 0.7);

        // The same with a new default algorithm. The global value is not for this one, also not in the next session.
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        settings.setAutotilePerAlgorithmSettings({});
        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        QCOMPARE(settings.autotilePerAlgorithmSettings(), saved);
        AutotileFixture later;
        later.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&later.registry));
        later.engine.setEngineSettings(&settings);
        later.engine.refreshConfigFromSettings();
        QCOMPARE(later.engine.config()->splitRatio, 0.6);
    }

    /// The global values go back to their defaults when another algorithm becomes the global one. A reload before that
    /// is on disk brings the old values, and they do not go to the new algorithm.
    void aReloadBringsNoOldGlobalValueToANewAlgorithm()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        settings.setAutotileSplitRatio(0.7);
        settings.setAutotileMasterCount(3);
        engine.refreshConfigFromSettings();
        QVERIFY(QSignalSpy(&engine, &AutotileEngine::settingsPersistRequested).wait());
        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
        settings.setAutotileSplitRatio(0.7);
        settings.setAutotileMasterCount(3);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.6);
        QCOMPARE(engine.config()->masterCount, 1);
        QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
        QCOMPARE(settings.autotileMasterCount(), 1);
        QVERIFY(!settings.autotilePerAlgorithmSettings().contains(own));
    }

    /// A reload loses a write of the engine and brings a new default algorithm with saved values. These win over a
    /// new global value, which does not stay in the settings then.
    void aLostWriteLeavesNoGlobalValueForANewAlgorithm()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(tree);
        const QVariantMap onDisk{{own, QVariantMap{{QStringLiteral("splitRatio"), 0.35}}}};
        settings.setAutotilePerAlgorithmSettings(onDisk);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        settings.setAutotileSplitRatio(0.7);
        engine.refreshConfigFromSettings();
        settings.setAutotilePerAlgorithmSettings(onDisk);
        settings.setAutotileSplitRatio(0.3);
        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.35);
        QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
        QVERIFY(settings.autotilePerAlgorithmSettings().contains(tree));
    }

    /// The user changes another setting before the write of the engine is on disk. A reload after that still does not
    /// lose the write.
    void aReloadAfterAnotherChangeKeepsWhatTheEngineSaves()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        const QVariantMap onDisk{{tree, QVariantMap{{QStringLiteral("splitRatio"), 0.35}}}};
        settings.setAutotilePerAlgorithmSettings(onDisk);
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.setGlobalSplitRatio(0.65);
        engine.setAlgorithm(own);
        engine.setAlgorithm(tree);
        settings.setAutotileMaxWindows(8);
        engine.refreshConfigFromSettings();
        settings.setAutotilePerAlgorithmSettings(onDisk);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.65);
        QCOMPARE(engine.config()->maxWindows, 8);
        const QVariantMap saved = settings.autotilePerAlgorithmSettings().value(tree).toMap();
        QCOMPARE(saved.value(QStringLiteral("splitRatio")).toDouble(), 0.65);
        QCOMPARE(writeBackOver.count(), 1);
    }

    /// A refresh brings a new default algorithm and one new global value. The other global value was for the old
    /// algorithm, so it goes back to its default, and the user can set it again.
    void anOldGlobalValueDoesNotGoToANewAlgorithm_data()
    {
        QTest::addColumn<bool>("newRatio");
        QTest::newRow("a new ratio") << true;
        QTest::newRow("a new master count") << false;
    }

    void anOldGlobalValueDoesNotGoToANewAlgorithm()
    {
        QFETCH(bool, newRatio);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        const auto setRatio = [&settings]() {
            settings.setAutotileSplitRatio(0.7);
        };
        const auto setCount = [&settings]() {
            settings.setAutotileMasterCount(3);
        };
        newRatio ? setCount() : setRatio();
        engine.refreshConfigFromSettings();
        newRatio ? setRatio() : setCount();
        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, newRatio ? 0.7 : 0.6);
        QCOMPARE(engine.config()->masterCount, newRatio ? 1 : 3);
        QCOMPARE(settings.autotileSplitRatio(), newRatio ? 0.7 : keyByDefault);
        QCOMPARE(settings.autotileMasterCount(), newRatio ? 1 : 3);
        // Until the write is on disk, an old value is what a reload brings back, and not a choice of the user.
        QVERIFY(QSignalSpy(&engine, &AutotileEngine::settingsPersistRequested).wait());
        newRatio ? setCount() : setRatio();
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.7);
        QCOMPARE(engine.config()->masterCount, 3);
    }

    /// The engine starts with an algorithm of its own, before a script gives this one another default ratio.
    void theFirstRefreshGivesTheStartAlgorithmItsRatio()
    {
        AlgorithmRegistry registry;
        const QString start = AlgorithmRegistry::staticDefaultAlgorithmId();
        registry.registerAlgorithm(start, new TestOwnRatioAlgorithm(&registry));
        AutotileEngine engine(nullptr, nullptr, nullptr, &registry);
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(start);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.algorithm(), start);
        QCOMPARE(engine.config()->splitRatio, 0.6);
    }

    /// The same algorithm runs from the start, so no switch clears the global values of an older engine. They go when
    /// the user sets the defaults of the algorithm again, and the next session does not find them.
    void theDefaultsOfTheStartAlgorithmClearTheGlobalValues()
    {
        const QString start = AlgorithmRegistry::staticDefaultAlgorithmId();
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(start);
        settings.setAutotileSplitRatio(0.35);
        settings.setAutotileMasterCount(3);
        settings.setAutotilePerAlgorithmSettings(
            {{start, QVariantMap{{QStringLiteral("splitRatio"), 0.35}, {QStringLiteral("masterCount"), 3}}}});
        for (int session = 0; session < 2; ++session) {
            AlgorithmRegistry registry;
            registry.registerAlgorithm(start, new TestOwnRatioAlgorithm(&registry));
            AutotileEngine engine(nullptr, nullptr, nullptr, &registry);
            engine.setEngineSettings(&settings);
            engine.refreshConfigFromSettings();
            if (session == 0) {
                QCOMPARE(engine.config()->splitRatio, 0.35);
                settings.setAutotilePerAlgorithmSettings({});
                engine.refreshConfigFromSettings();
            }
            QCOMPARE(engine.config()->splitRatio, 0.6);
            QCOMPARE(engine.config()->masterCount, 1);
            QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
            QCOMPARE(settings.autotileMasterCount(), 1);
        }
    }

    /// Another process writes a new ratio to the file. The engine saves its own values before the reload comes, and
    /// that brings the new ratio into the settings. The refresh after the reload still takes it.
    void aRatioFromAnotherProcessArrivesWithAWriteOfTheEngine()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        settings.save();
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        {
            PhosphorEngineRuntime::Settings other;
            other.setAutotileSplitRatio(0.7);
            other.save();
        }
        engine.writeBackTuning();
        QCOMPARE(settings.autotileSplitRatio(), 0.7);
        settings.load();
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.7);
    }

    /// A screen runs an algorithm beside the global one. The window limit that is saved for it stays, also when the
    /// global limit is the same.
    void aSavedWindowLimitStaysBesideTheSameGlobalOne()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        settings.setAutotileMaxWindows(9);
        settings.setAutotilePerAlgorithmSettings({{own,
                                                   QVariantMap{{QStringLiteral("splitRatio"), 0.6},
                                                               {QStringLiteral("masterCount"), 1},
                                                               {QStringLiteral("maxWindows"), 9}}}});
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.writeBackTuning();
        const QVariantMap saved = settings.autotilePerAlgorithmSettings().value(own).toMap();
        QCOMPARE(saved.value(QStringLiteral("maxWindows")).toInt(), 9);
    }

    /// The user edits a script, and its algorithm has another default ratio after that.
    void aNewDefaultOfAScriptReachesItsScreens()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(own);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.6);
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry, 0.65));
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.65);
        QCOMPARE(engine.config()->splitRatio, 0.65);

        // The user tuned the screen. The script is no new choice of the user.
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowFocused(QStringLiteral("w1"), s1);
        engine.increaseMasterRatio(0.1);
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry, 0.55));
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.75);
        QCOMPARE(engine.config()->splitRatio, 0.55);
    }

    /// The user removes a script while a screen runs it. The settings bring no new ratio, so the screen keeps its own.
    void aRemovedScriptBringsNoRatio()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(QStringLiteral("test-tree"));
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), own}});
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.6);
        QVERIFY(fx.registry.unregisterAlgorithm(own));
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.6);
    }

    /// The engine writes the tuning of an algorithm on a switch. Until that is on disk, a reload can bring the saved
    /// value back. The user changed nothing. A value that the user sets in this time counts at once.
    void aReloadBeforeTheWriteIsNoNewValue()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        const auto save = [&](double ratio) {
            settings.setAutotilePerAlgorithmSettings({{tree, QVariantMap{{QStringLiteral("splitRatio"), ratio}}}});
        };
        save(0.35);
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.windowOpened(QStringLiteral("w1"), s1);
        engine.windowFocused(QStringLiteral("w1"), s1);
        const TilingState* const state = engine.tilingStateForScreen(s1);
        QCOMPARE(state->splitRatio(), 0.35);
        engine.setGlobalSplitRatio(0.65);
        engine.setAlgorithm(own);
        engine.setAlgorithm(tree);
        QCOMPARE(state->splitRatio(), 0.65);
        engine.increaseMasterRatio(0.1);
        save(0.35);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.75);
        QCOMPARE(writeBackOver.count(), 1);
        // The value from before the write counts too, when the user goes back to it from another one.
        for (const double chosen : {0.25, 0.35, 0.25}) {
            save(chosen);
            engine.refreshConfigFromSettings();
            QCOMPARE(state->splitRatio(), chosen);
        }
        QCOMPARE(writeBackOver.count(), 1);

        // The write is on disk. The first value now comes from the user.
        QVERIFY(writeBackOver.wait());
        save(0.35);
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.35);
    }

    /// The global window limit that the user set counts for each algorithm without a saved limit. It counts from the
    /// switch on, and a later refresh changes nothing.
    void theGlobalWindowLimitCountsFromTheSwitchOn()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        settings.setAutotileMaxWindows(9);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->maxWindows, 9);
        engine.setAlgorithm(own);
        QCOMPARE(engine.config()->maxWindows, 9);
        settings.setDefaultAutotileAlgorithm(own);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->maxWindows, 9);
        QVERIFY(!settings.autotilePerAlgorithmSettings().contains(tree));

        // The user sets another limit. A switch before the refresh saves the old one for no algorithm.
        settings.setAutotileMaxWindows(7);
        engine.setAlgorithm(tree);
        QVERIFY(!settings.autotilePerAlgorithmSettings().contains(own));
        settings.setDefaultAutotileAlgorithm(tree);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->maxWindows, 7);
    }

    /// The settings page saves the defaults of the global algorithm, and an old global value is still there. The write
    /// of the engine leaves neither of them, so the next session starts with the defaults.
    void savedDefaultsLeaveNoOldGlobalValue()
    {
        const QString start = AlgorithmRegistry::staticDefaultAlgorithmId();
        PhosphorEngineRuntime::Settings settings;
        const double keyByDefault = settings.autotileSplitRatio();
        settings.setDefaultAutotileAlgorithm(start);
        settings.setAutotileSplitRatio(0.35);
        for (int session = 0; session < 2; ++session) {
            AlgorithmRegistry registry;
            auto* const algorithm = new TestOwnRatioAlgorithm(&registry);
            registry.registerAlgorithm(start, algorithm);
            if (session == 0) {
                settings.setAutotilePerAlgorithmSettings(
                    {{start,
                      QVariantMap{{QStringLiteral("splitRatio"), 0.6},
                                  {QStringLiteral("masterCount"), 1},
                                  {QStringLiteral("maxWindows"), algorithm->defaultMaxWindows()}}}});
            }
            AutotileEngine engine(nullptr, nullptr, nullptr, &registry);
            engine.setEngineSettings(&settings);
            engine.refreshConfigFromSettings();
            QCOMPARE(engine.config()->splitRatio, 0.6);
            if (session == 0) {
                // A new count makes the engine write, and the default count drops the entry.
                settings.setAutotileMasterCount(3);
                engine.refreshConfigFromSettings();
                settings.setAutotileMasterCount(1);
                engine.refreshConfigFromSettings();
                QVERIFY(!settings.autotilePerAlgorithmSettings().contains(start));
            }
            QCOMPARE(settings.autotileSplitRatio(), keyByDefault);
        }
    }

    /// The user saves a window limit for the global algorithm and a new global one at the same time. The first saved
    /// limit of an algorithm wins too.
    void theFirstSavedWindowLimitWins()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        settings.setAutotileMaxWindows(9);
        settings.setAutotilePerAlgorithmSettings({{tree, QVariantMap{{QStringLiteral("maxWindows"), 8}}}});
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->maxWindows, 8);
    }

    /// A script has a new default ratio, and the engine writes before the next refresh. The refresh still brings the
    /// ratio to the screens. A script that is new since the last refresh takes the values that the user saves.
    void aWriteHidesNoNewDefaultOfAScript()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString own = QStringLiteral("test-own-ratio");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(own);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        const TilingState* const state = engine.tilingStateForScreen(QStringLiteral("S1"));
        QCOMPARE(state->splitRatio(), 0.6);
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry, 0.65));
        engine.writeBackTuning();
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.65);

        const QString added = QStringLiteral("test-added");
        fx.registry.registerAlgorithm(added, new TestOwnRatioAlgorithm(&fx.registry, 0.55));
        engine.setAlgorithm(added);
        QCOMPARE(state->splitRatio(), 0.55);
        settings.setDefaultAutotileAlgorithm(added);
        settings.setAutotilePerAlgorithmSettings({{added, QVariantMap{{QStringLiteral("splitRatio"), 0.3}}}});
        engine.refreshConfigFromSettings();
        QCOMPARE(state->splitRatio(), 0.3);
    }

    /// A reload loses a write of the engine and brings one new value of the same algorithm. The other values of the
    /// algorithm stay as the engine wrote them, also when a second reload follows.
    void aLostWriteKeepsTheOtherValuesOfTheAlgorithm()
    {
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString tree = QStringLiteral("test-tree");
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        const auto save = [&](int count, int limit, int param) {
            settings.setAutotilePerAlgorithmSettings(
                {{tree,
                  QVariantMap{{QStringLiteral("splitRatio"), 0.35},
                              {QStringLiteral("masterCount"), count},
                              {QStringLiteral("maxWindows"), limit},
                              {QStringLiteral("customParams"), QVariantMap{{QStringLiteral("p"), param}}}}}});
        };
        const auto saved = [&](const QString& key) {
            return settings.autotilePerAlgorithmSettings().value(tree).toMap().value(key);
        };
        save(1, 7, 1);
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        QVERIFY(QSignalSpy(&engine, &AutotileEngine::settingsPersistRequested).wait());
        settings.setAutotileSplitRatio(0.7);
        engine.refreshConfigFromSettings();
        QCOMPARE(saved(QStringLiteral("splitRatio")).toDouble(), 0.7);
        for (const int count : {3, 2}) {
            save(count, 7, 1);
            engine.refreshConfigFromSettings();
            QCOMPARE(engine.config()->masterCount, count);
            QCOMPARE(engine.config()->splitRatio, 0.7);
            QCOMPARE(saved(QStringLiteral("splitRatio")).toDouble(), 0.7);
            QCOMPARE(saved(QStringLiteral("masterCount")).toInt(), count);
        }
        save(2, 8, 5);
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->splitRatio, 0.7);
        QCOMPARE(engine.config()->maxWindows, 8);
        QCOMPARE(saved(QStringLiteral("customParams")).toMap().value(QStringLiteral("p")).toInt(), 5);
    }

    /// The saved values of an algorithm can be equal to the global ones. They stay saved, because a screen that runs
    /// this algorithm beside another global one does not start with the global values.
    void savedValuesThatEqualTheGlobalOnesStaySaved_data()
    {
        QTest::addColumn<double>("ratio");
        QTest::addColumn<int>("count");
        QTest::newRow("another count than the default") << 0.6 << 3;
        QTest::newRow("another ratio than the default") << 0.7 << 1;
    }

    void savedValuesThatEqualTheGlobalOnesStaySaved()
    {
        QFETCH(double, ratio);
        QFETCH(int, count);
        AutotileFixture fx;
        AutotileEngine& engine = fx.engine;
        const QString s1 = QStringLiteral("S1");
        const QString tree = QStringLiteral("test-tree");
        const QString own = QStringLiteral("test-own-ratio");
        const QString other = QStringLiteral("test-other");
        fx.registry.registerAlgorithm(own, new TestOwnRatioAlgorithm(&fx.registry));
        fx.registry.registerAlgorithm(other, new TestSplitTreeAlgorithm(&fx.registry));
        PhosphorEngineRuntime::Settings settings;
        settings.setDefaultAutotileAlgorithm(tree);
        settings.setAutotilePerAlgorithmSettings(
            {{own, QVariantMap{{QStringLiteral("splitRatio"), ratio}, {QStringLiteral("masterCount"), count}}},
             {tree, QVariantMap{{QStringLiteral("splitRatio"), ratio}, {QStringLiteral("masterCount"), count}}}});
        QSignalSpy writeBackOver(&engine, &AutotileEngine::settingsPersistRequested);
        QVERIFY(writeBackOver.wait());
        engine.setEngineSettings(&settings);
        engine.refreshConfigFromSettings();
        engine.setAlgorithm(other);
        engine.setAlgorithm(tree);
        QVERIFY(writeBackOver.wait());
        engine.refreshConfigFromSettings();
        QCOMPARE(engine.config()->masterCount, count);

        engine.applyPerScreenConfig(s1, {{QStringLiteral("Algorithm"), own}});
        engine.windowOpened(QStringLiteral("w1"), s1);
        QCoreApplication::processEvents();
        const auto* const state = static_cast<TilingState*>(engine.stateForScreen(s1));
        QVERIFY(state != nullptr);
        QCOMPARE(state->splitRatio(), ratio);
        QCOMPARE(state->masterCount(), count);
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

        // A global setter keeps the rule of the desktop that is not in view.
        engine.setGlobalSplitRatio(0.45);
        QCOMPARE(first->splitRatio(), 0.45);
        QCOMPARE(second->splitRatio(), 0.3);

        // Without the rule, the desktop has the values of its algorithm.
        QCOMPARE(show(2, {}), second);
        QCOMPARE(second->splitRatio(), 0.45);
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

private:
    std::unique_ptr<QTemporaryDir> m_home;
};

QTEST_MAIN(TestInteractiveResize)
#include "test_interactive_resize.moc"
