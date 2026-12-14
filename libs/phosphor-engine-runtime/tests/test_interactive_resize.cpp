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
class TestSplitTreeAlgorithm final : public TilingAlgorithm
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
