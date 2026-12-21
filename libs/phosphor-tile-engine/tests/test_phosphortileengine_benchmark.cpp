// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>

#include <QLoggingCategory>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QVector>

#include <algorithm>
#include <memory>

using namespace PhosphorEngine;
using namespace PhosphorTiles;
using namespace PhosphorTileEngine;

namespace {

class BenchSplitTreeAlgorithm final : public TilingAlgorithm
{
    Q_OBJECT

public:
    explicit BenchSplitTreeAlgorithm(QObject* parent = nullptr)
        : TilingAlgorithm(parent)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Bench Tree");
    }

    QString description() const override
    {
        return QStringLiteral("Headless SplitTree benchmark algorithm");
    }

    int defaultMaxWindows() const override
    {
        return 32;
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

class BenchResizeHookAlgorithm final : public TilingAlgorithm
{
    Q_OBJECT

public:
    explicit BenchResizeHookAlgorithm(QObject* parent = nullptr)
        : TilingAlgorithm(parent)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Bench Master Stack");
    }

    QString description() const override
    {
        return QStringLiteral("Headless master-stack resize-hook benchmark algorithm");
    }

    int defaultMaxWindows() const override
    {
        return 32;
    }

    bool supportsSplitRatio() const noexcept override
    {
        return true;
    }

    bool supportsResizeHook() const noexcept override
    {
        return true;
    }

    void onWindowResized(TilingState* state, const ResizeEvent& ev) override
    {
        if (!state || ev.oldRect.width() <= 0) {
            return;
        }
        const qreal delta = static_cast<qreal>(ev.newRect.width() - ev.oldRect.width()) / 3840.0;
        const qreal next = std::clamp(state->splitRatio() + delta, 0.2, 0.8);
        state->setSplitRatio(next);
    }

    QVector<QRect> calculateZones(const TilingParams& params) const override
    {
        QVector<QRect> zones;
        if (params.windowCount <= 0) {
            return zones;
        }
        zones.reserve(params.windowCount);
        const QRect area(params.screenGeometry.x() + params.outerGaps.left,
                         params.screenGeometry.y() + params.outerGaps.top,
                         params.screenGeometry.width() - params.outerGaps.left - params.outerGaps.right,
                         params.screenGeometry.height() - params.outerGaps.top - params.outerGaps.bottom);
        if (params.windowCount == 1) {
            zones.append(area);
            return zones;
        }
        const qreal ratio = params.state ? params.state->splitRatio() : 0.5;
        const int inner = params.innerGap;
        const int masterW = std::max(1, static_cast<int>((area.width() - inner) * ratio));
        const int stackW = std::max(1, area.width() - inner - masterW);
        zones.append(QRect(area.x(), area.y(), masterW, area.height()));

        const int stackCount = params.windowCount - 1;
        const int totalGaps = inner * (stackCount - 1);
        const int cellH = std::max(1, (area.height() - totalGaps) / stackCount);
        int y = area.y();
        for (int i = 0; i < stackCount; ++i) {
            const int h = (i == stackCount - 1) ? std::max(1, area.y() + area.height() - y) : cellH;
            zones.append(QRect(area.x() + masterW + inner, y, stackW, h));
            y += h + inner;
        }
        return zones;
    }
};

class BenchPhysicalScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT

public:
    explicit BenchPhysicalScreenSource(const QString& screenId, const QRect& geometry, QObject* parent = nullptr)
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

struct EngineFixture
{
    BenchPhysicalScreenSource screenSource;
    PhosphorScreens::ScreenManager screenManager;
    AlgorithmRegistry registry;
    AutotileEngine engine;

    explicit EngineFixture(const QString& algoId, const QRect& screenRect = QRect(0, 0, 3840, 2160))
        : screenSource(QStringLiteral("S1"), screenRect)
        , screenManager(PhosphorScreens::ScreenManager::Config{
              .physicalScreenSource = &screenSource,
              .useGeometrySensors = false,
          })
        , engine(nullptr, nullptr, &screenManager, &registry)
    {
        screenManager.start();
        registry.registerAlgorithm(QStringLiteral("bench-tree"), new BenchSplitTreeAlgorithm(&registry));
        registry.registerAlgorithm(QStringLiteral("bench-hook"), new BenchResizeHookAlgorithm(&registry));

        AutotileConfig cfg;
        cfg.algorithmId = algoId;
        cfg.innerGap = 8;
        cfg.outerGap = 8;
        cfg.maxWindows = 32;
        engine.setAlgorithm(algoId);
        *engine.config() = cfg;
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens(QSet<QString>{QStringLiteral("S1")});
    }

    void populateWindows(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QString wid = QStringLiteral("org.example.app|win-%1").arg(i);
            engine.windowOpened(wid, QStringLiteral("S1"), 120, 80);
        }
        engine.retile(QStringLiteral("S1"));
        const TilingState* state = engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        QCOMPARE(state->tiledWindowCount(), count);
        QCOMPARE(state->calculatedZones().size(), count);
    }
};

} // namespace

class TestPhosphorTileEngineBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(
            QStringLiteral("org.phosphor.tile-engine=false\norg.phosphor.tiles=false\nphosphor.screens=false"));
    }

    void tierAInteractiveResize64Frames()
    {
        EngineFixture fx(QStringLiteral("bench-tree"));
        fx.populateWindows(16);

        const QString target = QStringLiteral("org.example.app|win-0");
        const auto handle = fx.engine.beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        int sink = 0;
        QBENCHMARK {
            for (int frame = 0; frame < 64; ++frame) {
                const int dx = (frame - 32) * 4;
                const LayoutProposal prop = fx.engine.updateInteractiveResize(*handle, QPoint(dx, 0));
                if (prop.valid && !prop.frames.isEmpty()) {
                    sink += prop.frames[0].geometry.width();
                }
            }
        }
        fx.engine.cancelInteractiveResize(*handle);
        QVERIFY(sink > 0);
    }

    void tierBInteractiveResizeHook64Frames()
    {
        EngineFixture fx(QStringLiteral("bench-hook"));
        fx.populateWindows(12);

        const QString target = QStringLiteral("org.example.app|win-0");
        const auto handle = fx.engine.beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        int sink = 0;
        QBENCHMARK {
            for (int frame = 0; frame < 64; ++frame) {
                const int dx = (frame - 32) * 4;
                const LayoutProposal prop = fx.engine.updateInteractiveResize(*handle, QPoint(dx, 0));
                if (prop.valid && !prop.frames.isEmpty()) {
                    sink += prop.frames[0].geometry.width();
                }
            }
        }
        fx.engine.cancelInteractiveResize(*handle);
        QVERIFY(sink > 0);
    }

    void treeResizeReflowOnWindowResized()
    {
        EngineFixture fx(QStringLiteral("bench-tree"));
        fx.populateWindows(16);

        const QString target = QStringLiteral("org.example.app|win-0");
        const TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        QVERIFY(!state->calculatedZones().isEmpty());
        const QRect baseRect = state->calculatedZones().first();

        int step = 0;
        QBENCHMARK {
            step = (step + 1) & 1;
            const QRect nextRect(baseRect.x(), baseRect.y(), baseRect.width() + (step ? 40 : -40), baseRect.height());
            fx.engine.onWindowResized(target, baseRect, nextRect, QStringLiteral("S1"));
        }
    }

    void retile16Windows()
    {
        EngineFixture fx(QStringLiteral("bench-hook"));
        fx.populateWindows(16);

        QBENCHMARK {
            fx.engine.retile(QStringLiteral("S1"));
        }
    }

    /// A retile while the minimum sizes hold windows out of the tiles: 16
    /// windows whose minimum heights let only 7 tile (the master and 6 stack
    /// cells of 300 px, with the gaps, on 2160 px).
    void retile16WindowsOverflowedByMinimums()
    {
        EngineFixture fx(QStringLiteral("bench-hook"));
        fx.engine.config()->respectMinimumSize = true;
        for (int i = 0; i < 16; ++i) {
            fx.engine.windowOpened(QStringLiteral("org.example.app|win-%1").arg(i), QStringLiteral("S1"), 200, 300);
        }
        fx.engine.retile(QStringLiteral("S1"));
        const TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        QCOMPARE(state->calculatedZones().size(), 7);

        QBENCHMARK {
            fx.engine.retile(QStringLiteral("S1"));
        }
        QCOMPARE(state->calculatedZones().size(), 7);
    }

    void dragInsertHitTest64Ticks()
    {
        EngineFixture fx(QStringLiteral("bench-tree"));
        fx.populateWindows(16);

        const QString target = QStringLiteral("org.example.app|win-0");
        QVERIFY(fx.engine.beginDragInsertPreview(target, QStringLiteral("S1")));

        int sink = 0;
        QBENCHMARK {
            for (int tick = 0; tick < 64; ++tick) {
                const QPoint pt((tick * 59) % 3800 + 20, (tick * 37) % 2100 + 20);
                sink += fx.engine.computeDragInsertIndexAtPoint(QStringLiteral("S1"), pt);
            }
        }
        fx.engine.cancelDragInsertPreview();
        QVERIFY(sink >= 0);
    }
};

QTEST_GUILESS_MAIN(TestPhosphorTileEngineBenchmark)
#include "test_phosphortileengine_benchmark.moc"
