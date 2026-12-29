// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Minimum sizes of tiled windows: a minimum that changes after the window
// opens, and minimums that cannot all fit on the screen.

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QRect>
#include <QSet>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QVector>

#include <memory>

using namespace PhosphorTileEngine;
using PhosphorEngine::ResizeEdge;
using PhosphorTiles::AlgorithmRegistry;
using PhosphorTiles::SplitTree;
using PhosphorTiles::TilingAlgorithm;
using PhosphorTiles::TilingParams;
using PhosphorTiles::TilingState;

namespace {

const QString kScreen = QStringLiteral("S1");
const QString kScreen2 = QStringLiteral("S2");

/// Equal columns of @p count windows, left to right, with the gaps.
QVector<QRect> equalColumns(const TilingParams& params, int count)
{
    QVector<QRect> zones;
    if (count <= 0) {
        return zones;
    }
    const QRect area = params.screenGeometry.adjusted(params.outerGaps.left, params.outerGaps.top,
                                                      -params.outerGaps.right, -params.outerGaps.bottom);
    const int width = (area.width() - params.innerGap * (count - 1)) / count;
    for (int i = 0; i < count; ++i) {
        const int x = area.x() + i * (width + params.innerGap);
        const int w = (i == count - 1) ? area.right() + 1 - x : width;
        zones.append(QRect(x, area.y(), w, area.height()));
    }
    return zones;
}

/// Gives each window the whole screen. It has no layout for less than minimumCount windows.
class TestStackAlgorithm final : public TilingAlgorithm
{
    Q_OBJECT

public:
    explicit TestStackAlgorithm(int minimumCount, QObject* parent = nullptr)
        : TilingAlgorithm(parent)
        , m_minimumCount(minimumCount)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Test Stack");
    }

    QString description() const override
    {
        return QStringLiteral("Headless monocle test algorithm");
    }

    int defaultMaxWindows() const override
    {
        return 32;
    }

    QVector<QRect> calculateZones(const TilingParams& params) const override
    {
        return params.windowCount < m_minimumCount ? QVector<QRect>()
                                                   : QVector<QRect>(params.windowCount, params.screenGeometry);
    }

private:
    int m_minimumCount = 0;
};

/// Equal columns, left to right, with the gaps. It leaves the minimum sizes to the engine.
/// With followsWindowCount false it lays out every tiled window of the state whatever
/// windowCount asks, as an algorithm that cannot lay out fewer windows would.
class TestColumnsAlgorithm final : public TilingAlgorithm
{
    Q_OBJECT

public:
    explicit TestColumnsAlgorithm(bool followsWindowCount, QObject* parent = nullptr)
        : TilingAlgorithm(parent)
        , m_followsWindowCount(followsWindowCount)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Test Columns");
    }

    QString description() const override
    {
        return QStringLiteral("Headless equal-columns test algorithm");
    }

    int defaultMaxWindows() const override
    {
        return 32;
    }

    QVector<QRect> calculateZones(const TilingParams& params) const override
    {
        const int count =
            m_followsWindowCount ? params.windowCount : (params.state ? params.state->tiledWindowCount() : 0);
        return equalColumns(params, count);
    }

private:
    bool m_followsWindowCount = true;
};

/// A split tree with memory, as the bundled dwindle-memory: the tree lays out
/// the windows when it holds exactly windowCount leaves, and equal columns
/// lay out any other count.
class TestMemoryAlgorithm final : public TilingAlgorithm
{
    Q_OBJECT

public:
    explicit TestMemoryAlgorithm(QObject* parent = nullptr)
        : TilingAlgorithm(parent)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Test Memory");
    }

    QString description() const override
    {
        return QStringLiteral("Headless split-tree test algorithm with a columns fallback");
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
        const QStringList tiled = state->tiledWindows();
        if (tree && tree->leafOrder() != tiled) {
            tree->rebuildFromOrder(tiled, state->splitRatio());
        }
    }

    QVector<QRect> calculateZones(const TilingParams& params) const override
    {
        SplitTree* tree = params.state ? params.state->splitTree() : nullptr;
        if (tree && params.windowCount > 0 && tree->leafCount() == params.windowCount) {
            const QRect area = params.screenGeometry.adjusted(params.outerGaps.left, params.outerGaps.top,
                                                              -params.outerGaps.right, -params.outerGaps.bottom);
            return tree->applyGeometry(area, params.innerGap);
        }
        return equalColumns(params, params.windowCount);
    }
};

/// A main column and a stack beside it, as the bundled focus-sidebar. It
/// leaves the minimum sizes to the engine, and the main column spans every
/// stack row, so the engine's pairwise fallback solves the stack.
class TestSidebarAlgorithm final : public TilingAlgorithm
{
    Q_OBJECT

public:
    explicit TestSidebarAlgorithm(QObject* parent = nullptr)
        : TilingAlgorithm(parent)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Test Sidebar");
    }

    QString description() const override
    {
        return QStringLiteral("Headless main-and-stack test algorithm");
    }

    int defaultMaxWindows() const override
    {
        return 32;
    }

    QVector<QRect> calculateZones(const TilingParams& params) const override
    {
        QVector<QRect> zones;
        const int count = params.windowCount;
        if (count <= 0) {
            return zones;
        }
        const QRect area = params.screenGeometry;
        if (count == 1) {
            zones.append(area);
            return zones;
        }
        const int mainWidth = area.width() * 7 / 10;
        zones.append(QRect(area.x(), area.y(), mainWidth, area.height()));
        const int stack = count - 1;
        const int rowHeight = area.height() / stack;
        for (int i = 0; i < stack; ++i) {
            const int y = area.y() + i * rowHeight;
            const int h = (i == stack - 1) ? area.bottom() + 1 - y : rowHeight;
            zones.append(QRect(area.x() + mainWidth, y, area.width() - mainWidth, h));
        }
        return zones;
    }
};

class TestPhysicalScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT

public:
    explicit TestPhysicalScreenSource(const QRect& geometry, QObject* parent = nullptr)
        : PhosphorScreens::IPhysicalScreenSource(parent)
    {
        PhosphorScreens::PhysicalScreen s;
        s.name = kScreen;
        s.identifier = kScreen;
        s.geometry = geometry;
        s.qscreen = nullptr;
        m_screens.append(s);
    }

    /// Adds a second screen at @p geometry.
    void addSecondScreen(const QRect& geometry)
    {
        PhosphorScreens::PhysicalScreen s;
        s.name = kScreen2;
        s.identifier = kScreen2;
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
    TestPhysicalScreenSource screenSource;
    PhosphorScreens::ScreenManager screenManager;
    AlgorithmRegistry registry;
    AutotileEngine engine;

    explicit EngineFixture(const QRect& screenRect = QRect(0, 0, 2000, 1200), bool twoScreens = false)
        : screenSource(screenRect)
        , screenManager(PhosphorScreens::ScreenManager::Config{
              .physicalScreenSource = &screenSource,
              .useGeometrySensors = false,
          })
        , engine(nullptr, nullptr, &screenManager, &registry)
    {
        if (twoScreens) {
            screenSource.addSecondScreen(screenRect.translated(screenRect.width(), 0));
        }
        screenManager.start();
        registry.registerAlgorithm(QStringLiteral("test-columns"), new TestColumnsAlgorithm(true, &registry));
        registry.registerAlgorithm(QStringLiteral("test-all-columns"), new TestColumnsAlgorithm(false, &registry));
        registry.registerAlgorithm(QStringLiteral("test-stack"), new TestStackAlgorithm(0, &registry));
        registry.registerAlgorithm(QStringLiteral("test-stack-of-three"), new TestStackAlgorithm(3, &registry));
        registry.registerAlgorithm(QStringLiteral("test-memory"), new TestMemoryAlgorithm(&registry));
        registry.registerAlgorithm(QStringLiteral("test-sidebar"), new TestSidebarAlgorithm(&registry));

        AutotileConfig cfg;
        cfg.algorithmId = QStringLiteral("test-columns");
        cfg.innerGap = 0;
        cfg.outerGap = 0;
        cfg.maxWindows = 32;
        cfg.respectMinimumSize = true;
        engine.setAlgorithm(cfg.algorithmId);
        *engine.config() = cfg;
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens(twoScreens ? QSet<QString>{kScreen, kScreen2} : QSet<QString>{kScreen});
    }

    static QString windowId(int index)
    {
        return QStringLiteral("org.example.app|win-%1").arg(index);
    }

    void openWindows(const QVector<int>& minWidths)
    {
        for (int i = 0; i < minWidths.size(); ++i) {
            engine.windowOpened(windowId(i), kScreen, minWidths[i], 0);
        }
        engine.retile(kScreen);
        QCoreApplication::processEvents();
    }

    void openWindowsWithMins(const QVector<QSize>& minSizes)
    {
        for (int i = 0; i < minSizes.size(); ++i) {
            engine.windowOpened(windowId(i), kScreen, minSizes[i].width(), minSizes[i].height());
        }
        engine.retile(kScreen);
        QCoreApplication::processEvents();
    }

    /// Show @p desktop. The first three windows are on desktop 1 and on this one, and get a place here.
    void showOnBoth(int desktop)
    {
        engine.setCurrentDesktop(desktop);
        for (int i = 0; i < 3; ++i) {
            engine.reconcileWindowMemberships(windowId(i), [desktop](const QString&) {
                PhosphorEngine::DesktopSpan span;
                span.known = true;
                // On desktop 1 the span has the second desktop of the tests.
                span.desktops = desktop == 1 ? QSet<int>{1, 2} : QSet<int>{1, desktop};
                return span;
            });
        }
        engine.retile(kScreen);
        QCoreApplication::processEvents();
    }

    bool isTileOn(int desktop, const QString& id) const
    {
        const PhosphorEngine::IPlacementState* const state = engine.stateForContext(kScreen, desktop, QString());
        return state && state->containsWindow(id) && !state->isFloating(id);
    }

    void useAlgorithm(const QString& algorithmId)
    {
        engine.setAlgorithm(algorithmId);
        engine.config()->algorithmId = algorithmId;
    }

    TilingState* state()
    {
        return engine.tilingStateForScreen(kScreen);
    }

    QVector<QRect> zones()
    {
        return state() ? state()->calculatedZones() : QVector<QRect>{};
    }
};

bool zonesOverlap(const QVector<QRect>& zones)
{
    for (int i = 0; i < zones.size(); ++i) {
        for (int j = i + 1; j < zones.size(); ++j) {
            if (zones[i].intersects(zones[j])) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

class TestAutotileMinSize : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(
            QStringLiteral("org.phosphor.tile-engine=false\norg.phosphor.tiles=false\nphosphor.screens=false"));
    }

    /// A minimum that a tiled window raises after it opens reaches the layout.
    void raisedMinimumAfterOpenRelayouts()
    {
        EngineFixture fx;
        fx.openWindows({0, 0});
        QCOMPARE(fx.zones().size(), 2);
        QCOMPARE(fx.zones().at(0).width(), 1000);

        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 1400, 0);
        QCoreApplication::processEvents();

        const QVector<QRect> zones = fx.zones();
        QCOMPARE(zones.size(), 2);
        QVERIFY2(zones.at(0).width() >= 1400, qPrintable(QStringLiteral("width %1").arg(zones.at(0).width())));
        QVERIFY(!zonesOverlap(zones));
        QVERIFY(QRect(0, 0, 2000, 1200).contains(zones.at(1)));
    }

    /// Minimums that cannot all fit: the min-aware split keeps every tile at
    /// or above its minimum, and the windows that do not fit overflow (float)
    /// instead of a squeeze below the minimum that overlaps the tiles.
    void minimumsThatCannotFitOverflow()
    {
        EngineFixture fx;
        QSignalSpy batchFloated(&fx.engine, &AutotileEngine::windowsBatchFloated);
        fx.openWindows({900, 900, 900});

        const QVector<QRect> zones = fx.zones();
        QCOMPARE(zones.size(), 2);
        for (const QRect& zone : zones) {
            QVERIFY2(zone.width() >= 900, qPrintable(QStringLiteral("width %1").arg(zone.width())));
            QVERIFY(QRect(0, 0, 2000, 1200).contains(zone));
        }
        QVERIFY(!zonesOverlap(zones));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(0)));
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(1)));
        QCOMPARE(batchFloated.count(), 1);
        QCOMPARE(batchFloated.at(0).at(0).toStringList(), QStringList{EngineFixture::windowId(2)});
    }

    /// A tiled window that raises its minimum past what fits pushes the last
    /// window out, and the window returns when the minimum drops again.
    void raisedMinimumOverflowsAndReturns()
    {
        EngineFixture fx;
        fx.openWindows({300, 300, 300});
        QCOMPARE(fx.zones().size(), 3);

        QSignalSpy batchFloated(&fx.engine, &AutotileEngine::windowsBatchFloated);
        QSignalSpy synced(&fx.engine, &AutotileEngine::windowFloatingStateSynced);
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 1500, 0);
        QCoreApplication::processEvents();

        QCOMPARE(fx.zones().size(), 2);
        QVERIFY(fx.zones().at(0).width() >= 1500);
        QVERIFY(fx.zones().at(1).width() >= 300);
        QVERIFY(!zonesOverlap(fx.zones()));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(batchFloated.count(), 1);

        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 300, 0);
        QCoreApplication::processEvents();

        QCOMPARE(fx.zones().size(), 3);
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(synced.count(), 1);
        QCOMPARE(synced.at(0).at(0).toString(), EngineFixture::windowId(2));
        QCOMPARE(synced.at(0).at(1).toBool(), false);
    }

    /// A retile that frees no room announces no float change for a window
    /// that overflowed because of the minimums: the tentative return and the
    /// second overflow in the same pass cancel out.
    void retileWithoutRoomStaysQuiet()
    {
        EngineFixture fx;
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));

        QSignalSpy batchFloated(&fx.engine, &AutotileEngine::windowsBatchFloated);
        QSignalSpy synced(&fx.engine, &AutotileEngine::windowFloatingStateSynced);
        QSignalSpy tiled(&fx.engine, &AutotileEngine::windowsTiled);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();

        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(fx.zones().size(), 2);
        QCOMPARE(batchFloated.count(), 0);
        QCOMPARE(synced.count(), 0);
        QVERIFY(!tiled.isEmpty());
        QVERIFY(!tiled.last().at(0).toString().contains(EngineFixture::windowId(2)));
    }

    /// Smart gaps follow the window count the minimums leave: a lone window that
    /// remains after the overflow fills the screen with no gaps.
    void smartGapsFollowTheOverflowCount()
    {
        EngineFixture fx;
        fx.engine.config()->innerGap = 8;
        fx.engine.config()->outerGap = 8;
        fx.engine.config()->smartGaps = true;
        fx.openWindows({1300, 1300});

        QCOMPARE(fx.zones().size(), 1);
        QCOMPARE(fx.zones().at(0), QRect(0, 0, 2000, 1200));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(1)));
    }

    /// An algorithm that cannot lay out fewer windows than the state tiles keeps
    /// its full layout: nothing overflows, and the layout does not fail.
    void algorithmWithoutFewerWindowsKeepsItsLayout()
    {
        EngineFixture fx;
        fx.engine.setAlgorithm(QStringLiteral("test-all-columns"));
        fx.engine.config()->algorithmId = QStringLiteral("test-all-columns");
        fx.openWindows({900, 900, 900});

        QCOMPARE(fx.zones().size(), 3);
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(2)));
    }

    /// The windows that overflow are the tail of the window order, as for
    /// maxWindows: the minimums of the windows ahead decide how many tile. A
    /// wide window at the front can push out two windows that would fit
    /// together.
    void overflowFloatsTheTailOfTheOrder()
    {
        EngineFixture fx;
        fx.openWindows({1500, 900, 900});
        QCOMPARE(fx.zones().size(), 1);
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(0)));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(1)));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
    }

    /// A closed window frees room, and the window that overflowed returns.
    void closeFreesRoomForTheOverflowedWindow()
    {
        EngineFixture fx;
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));

        QSignalSpy synced(&fx.engine, &AutotileEngine::windowFloatingStateSynced);
        fx.engine.windowClosed(EngineFixture::windowId(0));
        QCoreApplication::processEvents();

        QCOMPARE(fx.zones().size(), 2);
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(synced.count(), 1);
        QCOMPARE(synced.at(0).at(0).toString(), EngineFixture::windowId(2));
        QCOMPARE(synced.at(0).at(1).toBool(), false);
    }

    /// The overflowed window that lowers its own minimum returns.
    void loweredMinimumOfTheOverflowedWindowReturnsIt()
    {
        EngineFixture fx;
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));

        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(2), 100, 0);
        QCoreApplication::processEvents();

        QCOMPARE(fx.zones().size(), 3);
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(2)));
    }

    /// While a window stays out because of the minimums, a retile and an
    /// interactive resize keep the split ratios of a memory layout and the
    /// last tiled focus. The overflowed window does not return and leave
    /// again on each retile, which rebuilt the split tree.
    void memoryRatiosAndFocusHoldWhileOverflowed()
    {
        EngineFixture fx;
        fx.useAlgorithm(QStringLiteral("test-memory"));
        fx.openWindowsWithMins({QSize(1100, 700), QSize(0, 0), QSize(1100, 700)});
        TilingState* state = fx.state();
        QVERIFY(state);
        QCOMPARE(fx.zones().size(), 2);
        QVERIFY(state->isFloating(EngineFixture::windowId(2)));
        QVERIFY(state->splitTree());
        QCOMPARE(state->splitTree()->leafCount(), 2);

        state->setFocusedWindow(EngineFixture::windowId(1));
        state->setFocusedWindow(EngineFixture::windowId(2));
        QCOMPARE(state->lastTiledFocus(), EngineFixture::windowId(1));

        const qreal before = state->splitTree()->splitRatio(state->splitTree()->rootHandle());
        const auto handle = fx.engine.beginInteractiveResize(EngineFixture::windowId(0), ResizeEdge::Right, kScreen);
        QVERIFY(handle.has_value());
        QVERIFY(fx.engine.updateInteractiveResize(*handle, QPoint(300, 0)).valid);
        QVERIFY(fx.engine.commitInteractiveResize(*handle, {}));
        QCoreApplication::processEvents();

        QVERIFY(state->splitTree());
        const qreal tuned = state->splitTree()->splitRatio(state->splitTree()->rootHandle());
        QVERIFY2(tuned > before, qPrintable(QStringLiteral("ratio %1 -> %2").arg(before).arg(tuned)));
        const int tunedWidth = fx.zones().at(0).width();

        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();

        QCOMPARE(state->splitTree()->splitRatio(state->splitTree()->rootHandle()), tuned);
        QCOMPARE(fx.zones().size(), 2);
        QCOMPARE(fx.zones().at(0).width(), tunedWidth);
        QVERIFY(state->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(state->lastTiledFocus(), EngineFixture::windowId(1));
    }

    /// A drag-insert preview into a screen that the minimums fill does not
    /// float the dragged window: the window ahead of it in the order gives way.
    void dragPreviewKeepsTheDraggedWindowTiled()
    {
        EngineFixture fx;
        fx.openWindowsWithMins({QSize(1100, 0), QSize(800, 0), QSize(900, 0)});
        const QString dragged = EngineFixture::windowId(2);
        QVERIFY(fx.state()->isFloating(dragged));

        QSignalSpy batchFloated(&fx.engine, &AutotileEngine::windowsBatchFloated);
        QVERIFY(fx.engine.beginDragInsertPreview(dragged, kScreen));
        QCoreApplication::processEvents();

        QVERIFY(!fx.state()->isFloating(dragged));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(1)));
        for (const QList<QVariant>& args : std::as_const(batchFloated)) {
            QVERIFY(!args.at(0).toStringList().contains(dragged));
        }

        fx.engine.updateDragInsertPreview(0);
        QCOMPARE(fx.state()->tiledWindowIndex(dragged), 0);

        QSignalSpy synced(&fx.engine, &AutotileEngine::windowFloatingStateSynced);
        fx.engine.commitDragInsertPreview();
        QCoreApplication::processEvents();

        QVERIFY(!fx.state()->isFloating(dragged));
        QCOMPARE(fx.state()->tiledWindowIndex(dragged), 0);
        QCOMPARE(fx.zones().size(), 2);
        QVERIFY(fx.zones().at(0).width() >= 900);
        for (const QList<QVariant>& args : std::as_const(synced)) {
            if (args.at(0).toString() == dragged) {
                QCOMPARE(args.at(1).toBool(), fx.state()->isFloating(dragged));
            }
        }
        for (const QList<QVariant>& args : std::as_const(batchFloated)) {
            QVERIFY(!args.at(0).toStringList().contains(dragged));
        }
    }

    /// Minimums that fit in a stack beside a main column tile every window:
    /// the short stack window takes room from the window past its neighbor.
    /// A min-size pass that could not pass room along the stack read the
    /// layout as full and floated a window that fits.
    void stackMinimumsThatFitDoNotOverflow()
    {
        EngineFixture fx;
        fx.useAlgorithm(QStringLiteral("test-sidebar"));
        fx.openWindowsWithMins({QSize(0, 0), QSize(0, 600), QSize(0, 300), QSize(0, 0)});

        const QVector<QRect> zones = fx.zones();
        QCOMPARE(zones.size(), 4);
        for (int i = 0; i < 4; ++i) {
            QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(i)));
        }
        QVERIFY2(zones.at(1).height() >= 600, qPrintable(QString::number(zones.at(1).height())));
        QVERIFY2(zones.at(2).height() >= 300, qPrintable(QString::number(zones.at(2).height())));
        QVERIFY(!zonesOverlap(zones));
    }

    /// Turning "respect minimum size" off returns the windows that the
    /// minimums pushed out, on the next retile.
    void respectMinimumOffReturnsTheOverflowedWindows()
    {
        EngineFixture fx;
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));

        fx.engine.config()->respectMinimumSize = false;
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();

        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(fx.zones().size(), 3);
    }

    /// A screen keeps one tiling state per desktop, and each keeps what the
    /// minimums allow. A switch to a desktop that overflows too and back
    /// keeps the tuned split ratio of the first desktop: its overflowed window
    /// does not return and leave again, which rebuilds the split tree.
    void desktopSwitchKeepsTheRatiosWhileOverflowed()
    {
        EngineFixture fx;
        fx.useAlgorithm(QStringLiteral("test-memory"));
        fx.openWindowsWithMins({QSize(1100, 700), QSize(0, 0), QSize(1100, 700)});
        TilingState* first = fx.state();
        QVERIFY(first && first->splitTree());
        QVERIFY(first->isFloating(EngineFixture::windowId(2)));
        const auto handle = fx.engine.beginInteractiveResize(EngineFixture::windowId(0), ResizeEdge::Right, kScreen);
        QVERIFY(handle.has_value());
        QVERIFY(fx.engine.updateInteractiveResize(*handle, QPoint(300, 0)).valid);
        QVERIFY(fx.engine.commitInteractiveResize(*handle, {}));
        QCoreApplication::processEvents();
        const qreal tuned = first->splitTree()->splitRatio(first->splitTree()->rootHandle());

        fx.engine.setCurrentDesktop(2);
        for (int i = 10; i < 13; ++i) {
            const QSize min = (i == 11) ? QSize(0, 0) : QSize(1100, 700);
            fx.engine.windowOpened(EngineFixture::windowId(i), kScreen, min.width(), min.height());
        }
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state() != first);
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(12)));

        fx.engine.setCurrentDesktop(1);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(fx.state(), first);
        QVERIFY(first->isFloating(EngineFixture::windowId(2)));
        QVERIFY(first->splitTree());
        QCOMPARE(first->splitTree()->splitRatio(first->splitTree()->rootHandle()), tuned);
    }

    /// A desktop renumber moves the overflow cap with the state, so the
    /// overflowed window stays floating and the tuned ratio stays.
    void desktopRenumberKeepsTheRatiosWhileOverflowed()
    {
        EngineFixture fx;
        fx.useAlgorithm(QStringLiteral("test-memory"));
        fx.engine.setCurrentDesktop(3);
        fx.openWindowsWithMins({QSize(1100, 700), QSize(0, 0), QSize(1100, 700)});
        TilingState* moved = fx.state();
        QVERIFY(moved && moved->splitTree());
        QVERIFY(moved->isFloating(EngineFixture::windowId(2)));
        const auto handle = fx.engine.beginInteractiveResize(EngineFixture::windowId(0), ResizeEdge::Right, kScreen);
        QVERIFY(handle.has_value());
        QVERIFY(fx.engine.updateInteractiveResize(*handle, QPoint(300, 0)).valid);
        QVERIFY(fx.engine.commitInteractiveResize(*handle, {}));
        QCoreApplication::processEvents();
        const qreal tuned = moved->splitTree()->splitRatio(moved->splitTree()->rootHandle());

        fx.engine.pruneStatesForDesktop(2);
        fx.engine.renumberDesktopsAfterRemoval(2);
        fx.engine.setCurrentDesktop(2);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(fx.state(), moved);
        QVERIFY(moved->isFloating(EngineFixture::windowId(2)));
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(EngineFixture::windowId(2),
                                                       PhosphorEngine::TilingStateKey{kScreen, 2, QString()}));
        QVERIFY(!fx.engine.overflowMarks().isOverflowIn(EngineFixture::windowId(2),
                                                        PhosphorEngine::TilingStateKey{kScreen, 3, QString()}));
        QVERIFY(moved->splitTree());
        QCOMPARE(moved->splitTree()->splitRatio(moved->splitTree()->rootHandle()), tuned);
    }

    /// A removed desktop takes its overflow marks with it, through the prune
    /// of its states and through the renumber of the desktops. The window
    /// stays tiled on the desktop it still has.
    void desktopPruneDropsTheOverflowMark_data()
    {
        QTest::addColumn<bool>("renumber");
        QTest::newRow("prune") << false;
        QTest::newRow("renumber") << true;
    }

    void desktopPruneDropsTheOverflowMark()
    {
        QFETCH(bool, renumber);
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({100, 100, 900});
        QVERIFY(!fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(4);
        fx.engine.windowOpened(EngineFixture::windowId(10), kScreen, 900, 0);
        fx.engine.windowOpened(EngineFixture::windowId(11), kScreen, 900, 0);
        fx.engine.reconcileWindowMemberships(wid, [&wid](const QString& w) {
            PhosphorEngine::DesktopSpan s;
            s.known = true;
            s.desktops = w == wid ? QSet<int>{1, 4} : QSet<int>{4};
            return s;
        });
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(wid, PhosphorEngine::TilingStateKey{kScreen, 4, QString()}));

        fx.engine.setCurrentDesktop(1);
        if (renumber) {
            fx.engine.renumberDesktopsAfterRemoval(4);
        } else {
            fx.engine.pruneStatesForDesktop(4);
        }
        QVERIFY(!fx.engine.overflowMarks().isOverflow(wid));
        QVERIFY(!fx.state()->isFloating(wid));
    }

    /// The overflow cap of a removed activity goes with its states.
    void activityPruneDropsTheOverflowCap()
    {
        EngineFixture fx;
        fx.engine.setCurrentActivity(QStringLiteral("gone"));
        fx.engine.setCurrentDesktop(4);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
        QVERIFY(fx.engine.desktopsWithActiveState().contains(4));

        fx.engine.setCurrentActivity(QStringLiteral("kept"));
        fx.engine.setCurrentDesktop(1);
        fx.engine.pruneStatesForActivities({QStringLiteral("kept")});
        QVERIFY(!fx.engine.desktopsWithActiveState().contains(4));
        QVERIFY(!fx.engine.overflowMarks().isOverflow(EngineFixture::windowId(2)));
    }

    /// A maximize ends with the last tile of the window, in each order in
    /// which the engine visits its desktops. That order is not fixed, so the
    /// rows change the two desktops. Window 0 is a tile on the desktop in view
    /// and floats on the other one. Window 1 is the reverse. Both are
    /// maximized.
    void activityPruneEndsTheMaximize_data()
    {
        QTest::addColumn<int>("desktopInView");
        QTest::addRow("desktop 1") << 1;
        QTest::addRow("desktop 2") << 2;
    }

    void activityPruneEndsTheMaximize()
    {
        QFETCH(int, desktopInView);
        EngineFixture fx;
        const QString first = EngineFixture::windowId(0);
        const QString second = EngineFixture::windowId(1);
        fx.engine.setCurrentActivity(QStringLiteral("gone"));
        fx.engine.setCurrentDesktop(desktopInView);
        fx.openWindows({0, 0, 0});
        fx.showOnBoth(3 - desktopInView);
        fx.engine.setWindowFloat(first, true, kScreen);
        QVERIFY(fx.state()->isFloating(first));
        QVERIFY(fx.engine.toggleMaximizeToEdges(kScreen, second));
        QVERIFY(fx.engine.isMaximizedToEdges(second));
        fx.showOnBoth(desktopInView);
        fx.engine.setWindowFloat(second, true, kScreen);
        QVERIFY(fx.state()->isFloating(second));
        QVERIFY(!fx.state()->isFloating(first));
        QVERIFY(fx.engine.toggleMaximizeToEdges(kScreen, first));
        QCoreApplication::processEvents();
        QVERIFY(fx.engine.isMaximizedToEdges(first));

        fx.engine.setCurrentActivity(QStringLiteral("kept"));
        fx.engine.pruneStatesForActivities({QStringLiteral("kept")});
        QVERIFY(!fx.engine.isMaximizedToEdges(first));
        fx.openWindows({0, 0, 0});
        QVERIFY(!fx.state()->isFloating(second));
        QVERIFY(!fx.engine.isMaximizedToEdges(first));
        QVERIFY(!fx.engine.isMaximizedToEdges(second));
    }

    /// A maximized window floats on desktop 2. Its maximize comes back with
    /// the end of the float, also when desktop 1 left tiling before.
    void maximizeWaitsForTheEndOfAFloatOnAnotherDesktop()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        fx.openWindows({0, 0, 0});
        QVERIFY(fx.engine.toggleMaximizeToEdges(kScreen, wid));
        fx.showOnBoth(2);
        QVERIFY(fx.engine.isMaximizedToEdges(wid));
        fx.engine.setWindowFloat(wid, true, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.engine.isMaximizedToEdges(wid));
        fx.engine.releaseHiddenContext({kScreen, 1, QString()});
        fx.engine.setWindowFloat(wid, false, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
        QVERIFY(fx.engine.isMaximizedToEdges(wid));
    }

    /// The user floats a window on desktop 3, and then desktop 3 leaves
    /// tiling. The float follows the desktop to its new number.
    void desktopRenumberMovesTheFloatOfTheUser()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        fx.openWindows({0, 0, 0});
        fx.showOnBoth(3);
        fx.engine.setWindowFloat(wid, true, kScreen);
        QVERIFY(fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(1);
        // The runtime sets the marker when it hears of the float.
        fx.engine.markModeSpecificFloated(wid);
        fx.engine.releaseHiddenContext({kScreen, 3, QString()});
        QVERIFY(!fx.engine.stateForContext(kScreen, 3, QString()));
        // The window floats on no desktop of the engine now.
        QVERIFY(!fx.engine.isModeSpecificFloated(wid));

        fx.engine.pruneStatesForDesktop(2);
        fx.engine.renumberDesktopsAfterRemoval(2);
        fx.showOnBoth(2);
        QVERIFY(fx.state()->isFloating(wid));
        const PhosphorEngine::IPlacementState* const first = fx.engine.stateForContext(kScreen, 1, QString());
        QVERIFY(first && !first->isFloating(wid));
    }

    /// Desktop 2 leaves tiling while the user floats a window there. All
    /// windows are sticky, but desktop 1 does not stand for desktop 2.
    void floatOfTheUserKeepsTheScreenUnpinned()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        fx.openWindows({0, 0, 0});
        fx.showOnBoth(2);
        fx.engine.setWindowFloat(wid, true, kScreen);
        QVERIFY(fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(1);
        fx.engine.releaseHiddenContext({kScreen, 2, QString()});
        const PhosphorEngine::StickyPredicate allSticky = [](const QString&) {
            return true;
        };
        fx.engine.updateStickyScreenPins(allSticky, PhosphorEngine::StickyPinPhase::Acquire);
        fx.engine.setCurrentDesktop(2);
        fx.engine.updateStickyScreenPins(allSticky, PhosphorEngine::StickyPinPhase::Release);
        fx.showOnBoth(2);
        const PhosphorEngine::IPlacementState* const second = fx.engine.stateForContext(kScreen, 2, QString());
        QVERIFY(second && second->isFloating(wid));
        const PhosphorEngine::IPlacementState* const first = fx.engine.stateForContext(kScreen, 1, QString());
        QVERIFY(first && !first->isFloating(wid));
    }

    /// Desktop 2 leaves tiling while the user floats a window there. A window
    /// that then goes to another screen and comes back is a new arrival. A
    /// drag that the user cancels changes nothing.
    void floatOfTheUserEndsWithAMoveToAnotherScreen_data()
    {
        QTest::addColumn<QString>("move");
        QTest::addColumn<bool>("isKept");
        QTest::addRow("drag") << QStringLiteral("drag") << false;
        QTest::addRow("cancelled drag") << QStringLiteral("cancel") << true;
        QTest::addRow("focus report") << QStringLiteral("focus") << false;
    }

    void floatOfTheUserEndsWithAMoveToAnotherScreen()
    {
        QFETCH(QString, move);
        QFETCH(bool, isKept);
        EngineFixture fx(QRect(0, 0, 2000, 1200), true);
        const QString wid = EngineFixture::windowId(0);
        fx.openWindows({0, 0, 0});
        fx.showOnBoth(2);
        fx.engine.setWindowFloat(wid, true, kScreen);
        QVERIFY(fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(1);
        fx.engine.releaseHiddenContext({kScreen, 2, QString()});
        for (const QString& screenId : {kScreen2, kScreen}) {
            if (move == QLatin1String("focus")) {
                fx.engine.windowFocused(wid, screenId);
            } else if (move == QLatin1String("drag")) {
                QVERIFY(fx.engine.beginDragInsertPreview(wid, screenId));
                fx.engine.commitDragInsertPreview();
            } else if (screenId == kScreen2) {
                QVERIFY(fx.engine.beginDragInsertPreview(wid, screenId));
                fx.engine.cancelDragInsertPreview(false);
            }
            QCoreApplication::processEvents();
        }
        const PhosphorEngine::IPlacementState* const first = fx.engine.stateForContext(kScreen, 1, QString());
        QVERIFY(first && first->containsWindow(wid));
        fx.showOnBoth(2);
        QVERIFY(fx.state()->containsWindow(wid));
        QCOMPARE(fx.state()->isFloating(wid), isKept);
    }

    /// The float of the user on desktop 2 is kept. The user then drops the
    /// window into the tiles of desktop 2. That ends the float, so the window
    /// is a tile when desktop 2 leaves tiling and comes back.
    void dropEndsTheKeptFloatOfItsDesktop()
    {
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        fx.openWindows({0, 0, 0});
        fx.showOnBoth(2);
        fx.engine.setWindowFloat(wid, true, kScreen);
        QVERIFY(fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(1);
        fx.engine.releaseHiddenContext({kScreen, 2, QString()});
        PhosphorEngine::WindowMetadata metadata;
        metadata.virtualDesktop = 1;
        metadata.virtualDesktops = {1, 2};
        windows.upsert(QStringLiteral("win-0"), metadata);
        fx.engine.setWindowRegistry(&windows);
        fx.engine.setCurrentDesktop(2);
        const PhosphorEngine::IPlacementState* const second = fx.engine.stateForContext(kScreen, 2, QString());
        QVERIFY(!second || !second->containsWindow(wid));
        QVERIFY(fx.isTileOn(1, wid));
        // The float shortcut does not reach the hidden place either.
        fx.engine.toggleWindowFloat(wid, kScreen);
        QVERIFY(fx.isTileOn(1, wid));
        QVERIFY(fx.engine.beginDragInsertPreview(wid, kScreen));
        fx.engine.commitDragInsertPreview();
        QCoreApplication::processEvents();
        QVERIFY(fx.isTileOn(1, wid));
        QVERIFY(fx.isTileOn(2, wid));
        fx.engine.setCurrentDesktop(1);
        fx.engine.releaseHiddenContext({kScreen, 2, QString()});
        fx.showOnBoth(2);
        QVERIFY(fx.state()->containsWindow(wid));
        QVERIFY(!fx.state()->isFloating(wid));
    }

    /// The window has a place on desktop 1 only. A drop on desktop 2 floats it there. The float has the focus and is
    /// saved. A minimize gives it no place on desktop 2.
    void floatOnADesktopWithoutAPlace_data()
    {
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("isFocused");
        QTest::addRow("drop") << false << true;
        QTest::addRow("another window has the focus") << false << false;
        QTest::addRow("minimize") << true << true;
    }
    void floatOnADesktopWithoutAPlace()
    {
        QFETCH(bool, isMinimized);
        QFETCH(bool, isFocused);
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        const QString tile = EngineFixture::windowId(5);
        fx.openWindows({0});
        PhosphorEngine::WindowMetadata metadata;
        metadata.virtualDesktop = 1;
        metadata.virtualDesktops = {1, 2};
        metadata.isMinimized = isMinimized;
        windows.upsert(QStringLiteral("win-0"), metadata);
        fx.engine.setWindowRegistry(&windows);
        fx.engine.setCurrentDesktop(2);
        fx.engine.windowOpened(tile, kScreen, 0, 0);
        QCoreApplication::processEvents();
        // Without a sticky setting, the next pass of the event loop gives the window a tile here.
        fx.engine.windowFocused(wid, kScreen);
        if (!isFocused) {
            fx.engine.windowFocused(tile, kScreen);
        }
        QVERIFY(!fx.state()->containsWindow(wid));
        QSignalSpy changed(&fx.engine, &AutotileEngine::placementChanged);
        fx.engine.setWindowFloat(wid, true, kScreen);
        QCoreApplication::processEvents();
        const PhosphorEngine::IPlacementState* const first = fx.engine.stateForContext(kScreen, 1, QString());
        QVERIFY(first && first->containsWindow(wid));
        QCOMPARE(first->isFloating(wid), isMinimized);
        QCOMPARE(fx.state()->containsWindow(wid), !isMinimized);
        if (isMinimized) {
            return;
        }
        QVERIFY(fx.state()->isFloating(wid));
        QVERIFY(!changed.isEmpty());
        QSignalSpy activated(&fx.engine, &AutotileEngine::activateWindowRequested);
        fx.engine.switchFocusBetweenFloatingAndTiling(kScreen);
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.constFirst().constFirst().toString(), isFocused ? tile : wid);
    }

    /// A window has a place on desktop 1, and it gets the focus on desktop 2.
    void focusOnAnotherDesktopKeepsTheFirstPlace_data()
    {
        QTest::addColumn<QList<int>>("desktops");
        QTest::addColumn<bool>("isMinimized");
        QTest::addColumn<bool>("isOnFirst");
        QTest::addColumn<bool>("isOnSecond");
        QTest::addRow("on both") << QList<int>{1, 2} << false << true << true;
        QTest::addRow("on both, minimized") << QList<int>{1, 2} << true << true << false;
        QTest::addRow("moved to desktop 2") << QList<int>{2} << false << false << true;
    }

    void focusOnAnotherDesktopKeepsTheFirstPlace()
    {
        QFETCH(QList<int>, desktops);
        QFETCH(bool, isMinimized);
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        fx.openWindows({0, 0, 0});
        PhosphorEngine::WindowMetadata metadata;
        metadata.virtualDesktop = desktops.first();
        if (desktops.size() > 1) {
            metadata.virtualDesktops = desktops;
        }
        metadata.isMinimized = isMinimized;
        windows.upsert(QStringLiteral("win-0"), metadata);
        fx.engine.setWindowRegistry(&windows);
        fx.engine.setCurrentDesktop(2);
        fx.engine.windowFocused(wid, kScreen);
        QCoreApplication::processEvents();
        const auto isOn = [&engine = fx.engine, &wid](int desktop) {
            const PhosphorEngine::IPlacementState* const state = engine.stateForContext(kScreen, desktop, QString());
            return state && state->containsWindow(wid);
        };
        QTEST(isOn(1), "isOnFirst");
        QTEST(isOn(2), "isOnSecond");
    }

    /// A window that overflowed on one desktop still returns when room opens
    /// there, after a retile on another desktop of the same screen.
    void overflowOnAnotherDesktopReturns()
    {
        EngineFixture fx;
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));

        fx.engine.setCurrentDesktop(2);
        fx.engine.windowOpened(EngineFixture::windowId(10), kScreen, 0, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();

        fx.engine.setCurrentDesktop(1);
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(2), 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(fx.zones().size(), 3);
    }

    /// A minimum larger than the area inside the outer gaps cannot fit in any
    /// layout. The window takes what the area gives, and it does not push the
    /// windows behind it out.
    void minimumPastTheGappedAreaDoesNotOverflowTheRest()
    {
        EngineFixture fx;
        fx.engine.config()->outerGap = 200;
        fx.engine.config()->smartGaps = false;
        fx.openWindowsWithMins({QSize(0, 900), QSize(0, 0), QSize(0, 0)});
        QCOMPARE(fx.zones().size(), 3);
        for (int i = 0; i < 3; ++i) {
            QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(i)));
        }
    }

    /// A window under a plain interactive move, with no drag-insert preview,
    /// keeps its place in the order: the minimums overflow the tail, as they
    /// do without a move.
    void plainMoveKeepsTheOrder()
    {
        EngineFixture fx;
        fx.openWindows({300, 300, 300});
        fx.engine.setInteractiveDragWindow(EngineFixture::windowId(2));
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 1500, 0);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(1)));

        fx.engine.setInteractiveDragWindow(QString());
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 300, 0);
        QCoreApplication::processEvents();
        QCOMPARE(fx.zones().size(), 3);
        QCOMPARE(fx.state()->tiledWindowIndex(EngineFixture::windowId(1)), 1);
        QCOMPARE(fx.state()->tiledWindowIndex(EngineFixture::windowId(2)), 2);
    }

    /// The layout leaves the window that the user holds out of its frames, but keeps a place for it. A picture of the
    /// layout can show that place until the drop.
    void aHeldWindowKeepsAPlace()
    {
        EngineFixture fx;
        fx.openWindows({300, 300, 300});
        const QString held = EngineFixture::windowId(0);
        QVERIFY(!fx.engine.heldTile(kScreen));

        fx.engine.setInteractiveDragWindow(held);
        QVERIFY(!fx.engine.heldTile(kScreen));
        QVERIFY(fx.engine.beginDragInsertPreview(held, kScreen));
        fx.engine.updateDragInsertPreview({.primary = 1});
        QCoreApplication::processEvents();
        const auto place = fx.engine.heldTile(kScreen);
        QVERIFY(place);
        QCOMPARE(place->windowId, held);
        QCOMPARE(place->index, 1);
        QCOMPARE(place->rect, fx.zones().at(1));
        QVERIFY(!place->maximizedToEdges);
        QVERIFY(fx.engine.toggleMaximizeToEdges(kScreen, held));
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        const auto maximized = fx.engine.heldTile(kScreen);
        QVERIFY(maximized && maximized->maximizedToEdges);
        QCOMPARE(maximized->rect, QRect(0, 0, 2000, 1200));
        QVERIFY(!maximized->monocle);

        // The window leaves the layout, and then the drag ends.
        fx.engine.cancelDragInsertPreview(true);
        fx.state()->setFloating(held, true);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.engine.heldTile(kScreen));
        fx.state()->setFloating(held, false);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.engine.heldTile(kScreen));
        // A canceled drag has no layout. The next one has the window again.
        fx.engine.setInteractiveDragWindow(QString());
        QVERIFY(fx.engine.heldTile(kScreen));
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.engine.heldTile(kScreen));
    }

    void aHeldWindowOfAStackIsMonocle()
    {
        EngineFixture fx;
        fx.engine.setAlgorithm(QStringLiteral("test-stack"));
        fx.openWindows({0, 0});
        QCOMPARE(fx.zones().size(), 2);
        fx.engine.setInteractiveDragWindow(EngineFixture::windowId(0));
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        const auto place = fx.engine.heldTile(kScreen);
        QVERIFY(place);
        QVERIFY(place->monocle);
        QCOMPARE(place->rect, fx.zones().first());
    }

    /// A layout that fails sends no batch, so the last place stays.
    void aHeldPlaceOutlivesAFailedLayout()
    {
        EngineFixture fx;
        fx.engine.setAlgorithm(QStringLiteral("test-stack-of-three"));
        fx.openWindows({0, 0, 0});
        const QString held = EngineFixture::windowId(0);
        fx.engine.setInteractiveDragWindow(held);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        const auto before = fx.engine.heldTile(kScreen);
        QVERIFY(before);
        fx.engine.windowClosed(EngineFixture::windowId(2));
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(fx.state()->tiledWindowCount(), 2);
        const auto after = fx.engine.heldTile(kScreen);
        QVERIFY(after);
        QCOMPARE(after->windowId, held);
        QCOMPARE(after->rect, before->rect);
    }

    /// The place is on the screen that the window goes to. The layout of the screen that it left does not end it.
    void aHeldWindowHasItsPlaceOnTheNextScreen()
    {
        EngineFixture fx(QRect(0, 0, 2000, 1200), /*twoScreens=*/true);
        fx.openWindows({300, 300});
        const QString held = EngineFixture::windowId(0);
        fx.engine.setInteractiveDragWindow(held);
        QVERIFY(fx.engine.beginDragInsertPreview(held, kScreen2));
        fx.engine.retile(kScreen2);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        const auto place = fx.engine.heldTile(kScreen2);
        QVERIFY(place);
        QVERIFY(!fx.engine.heldTile(kScreen));
        QCOMPARE(place->rect, QRect(2000, 0, 2000, 1200));
    }

    /// A canceled drag has no layout. The next drag, on another screen, does not end the place.
    void aHeldPlaceOutlivesADragOnTheNextScreen()
    {
        EngineFixture fx(QRect(0, 0, 2000, 1200), /*twoScreens=*/true);
        fx.openWindows({300, 300});
        fx.engine.windowOpened(EngineFixture::windowId(5), kScreen2, 300, 0);
        QCoreApplication::processEvents();
        for (const auto& [window, screen] :
             {std::pair(EngineFixture::windowId(0), kScreen), std::pair(EngineFixture::windowId(5), kScreen2)}) {
            fx.engine.setInteractiveDragWindow(window);
            QVERIFY(fx.engine.beginDragInsertPreview(window, screen));
            fx.engine.cancelDragInsertPreview(true);
            QCoreApplication::processEvents();
            fx.engine.setInteractiveDragWindow(QString());
        }
        QVERIFY(fx.engine.heldTile(kScreen));
        QCOMPARE(fx.engine.heldTile(kScreen)->windowId, EngineFixture::windowId(0));
        QVERIFY(fx.engine.heldTile(kScreen2));
        QCOMPARE(fx.engine.heldTile(kScreen2)->windowId, EngineFixture::windowId(5));
    }

    /// A host that reports minimums live keeps the minimum of a window that
    /// returns to the tiles, so the first layout after the return respects
    /// it. By default the return drops it, and the host reports it again.
    void liveMinSizeReportsKeepTheMinimumOnTheReturn_data()
    {
        QTest::addColumn<bool>("live");
        QTest::newRow("default") << false;
        QTest::newRow("live reports") << true;
    }

    void liveMinSizeReportsKeepTheMinimumOnTheReturn()
    {
        QFETCH(bool, live);
        EngineFixture fx;
        fx.engine.setLiveMinSizeReports(live);
        fx.openWindows({1400, 0});
        const QString wid = EngineFixture::windowId(0);
        fx.engine.toggleWindowFloat(wid, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        QCOMPARE(fx.engine.windowMinimumSize(wid), QSize(1400, 0));
        fx.engine.toggleWindowFloat(wid, kScreen);
        QVERIFY(!fx.state()->isFloating(wid));
        QCOMPARE(fx.engine.windowMinimumSize(wid), live ? QSize(1400, 0) : QSize(0, 0));
        if (live) {
            const int index = fx.state()->tiledWindowIndex(wid);
            QVERIFY(index >= 0 && index < fx.zones().size());
            QVERIFY2(fx.zones().at(index).width() >= 1400, qPrintable(QString::number(fx.zones().at(index).width())));
        }
    }

    /// A window with no minimum still needs a tile. When the minimums of the
    /// other windows take the whole screen, the min-size pass would squeeze
    /// its zone to nothing, so the window overflows instead.
    void unconstrainedWindowIsNotSqueezedToNothing()
    {
        EngineFixture fx;
        fx.openWindows({1000, 1000, 0});
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(fx.zones().size(), 2);
        for (const QRect& zone : fx.zones()) {
            QVERIFY2(zone.width() >= 1000, qPrintable(QString::number(zone.width())));
        }
    }

    /// An unfloat into a screen that the minimums fill floats the window
    /// again, and the overflow pass records the count the minimums allow. A
    /// caller that retries the unfloat is then refused at once, as the
    /// maxWindows cap refuses it: no unfloat, retile and float again.
    void unfloatRetryIntoFullMinimumsIsRefused()
    {
        EngineFixture fx;
        fx.openWindows({0, 0, 0});
        const QString wid = EngineFixture::windowId(2);
        fx.engine.setWindowFloat(wid, true, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 1000, 0);
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(1), 1000, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QCOMPARE(fx.zones().size(), 2);

        fx.engine.setWindowFloat(wid, false, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        QCOMPARE(fx.zones().size(), 2);

        QSignalSpy batchFloated(&fx.engine, &AutotileEngine::windowsBatchFloated);
        QSignalSpy synced(&fx.engine, &AutotileEngine::windowFloatingStateSynced);
        fx.engine.setWindowFloat(wid, false, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        QCOMPARE(batchFloated.count(), 0);
        QCOMPARE(synced.count(), 1);
        QCOMPARE(synced.at(0).at(0).toString(), wid);
        QCOMPARE(synced.at(0).at(1).toBool(), true);

        // Room opens: the minimums drop, and the window returns.
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(1), 0, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
        QCOMPARE(fx.zones().size(), 3);
    }

    /// The min-fit cap counts only the windows that tiled or overflowed. A
    /// window that floated for another reason (a minimize) is not in it, so
    /// its unfloat goes ahead where the minimums leave room for it.
    void unfloatOfAWindowTheCapDidNotCountTiles()
    {
        EngineFixture fx;
        fx.openWindows({900, 0, 1500});
        const QString wid = EngineFixture::windowId(1);
        QVERIFY(!fx.state()->isFloating(wid));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));

        fx.engine.setWindowFloat(wid, true, kScreen);
        QCoreApplication::processEvents();
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        QVERIFY(fx.state()->isFloating(EngineFixture::windowId(2)));
        QCOMPARE(fx.zones().size(), 1);

        QSignalSpy batchFloated(&fx.engine, &AutotileEngine::windowsBatchFloated);
        fx.engine.setWindowFloat(wid, false, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
        QCOMPARE(fx.zones().size(), 2);
        QCOMPARE(batchFloated.count(), 0);
    }

    /// A minimum reported for a window that only the park holds goes into
    /// the park, not into the engine's minimums: no screen caps it there,
    /// and no close of the window reaches this engine.
    void parkedOnlyMinimumIsNotStored()
    {
        EngineFixture fx;
        fx.engine.setLiveMinSizeReports(true);
        fx.openWindows({0});
        const QString wid = EngineFixture::windowId(0);
        QCOMPARE(fx.engine.parkOutput(kScreen).size(), 1);
        fx.engine.pruneStatesForRemovedScreen(kScreen);
        QVERIFY(!fx.engine.isWindowTracked(wid));
        QVERIFY(fx.engine.hasParked(wid, kScreen));

        fx.engine.windowMinSizeUpdated(wid, 5000, 0);
        QCOMPARE(fx.engine.windowMinimumSize(wid), QSize(0, 0));

        fx.engine.setAutotileScreens(QSet<QString>{kScreen});
        fx.engine.setCurrentDesktop(1);
        QVERIFY(fx.engine.readoptParked(wid, kScreen, kScreen));
        const int cap = static_cast<int>(2000 * PhosphorTiles::AutotileDefaults::MaxSplitRatio);
        QCOMPARE(fx.engine.windowMinimumSize(wid), QSize(cap, 0));
    }

    /// A window can hold places on two desktops of a screen. Its overflow
    /// mark stays while another desktop tiles it, and while a drag holds it on
    /// another screen, so it returns where it overflowed when room opens.
    void overflowMarkStaysWhileAnotherPlaceHoldsTheWindow_data()
    {
        QTest::addColumn<bool>("drag");
        QTest::newRow("tiled on another desktop") << false;
        QTest::newRow("dragged to another screen") << true;
    }

    void overflowMarkStaysWhileAnotherPlaceHoldsTheWindow()
    {
        QFETCH(bool, drag);
        EngineFixture fx(QRect(0, 0, 2000, 1200), true);
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));
        const auto span = [&wid](const QString& w) {
            PhosphorEngine::DesktopSpan s;
            s.known = true;
            s.desktops = w == wid ? QSet<int>{1, 2} : QSet<int>{1};
            return s;
        };
        fx.engine.setCurrentDesktop(2);
        fx.engine.reconcileWindowMemberships(wid, span);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();

        QVERIFY(!fx.state()->isFloating(wid));
        if (drag) {
            QVERIFY(fx.engine.beginDragInsertPreview(wid, kScreen2));
            fx.engine.retile(kScreen);
            QCoreApplication::processEvents();
            fx.engine.cancelDragInsertPreview();
            QCoreApplication::processEvents();
        }

        fx.engine.setCurrentDesktop(1);
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));

        // The window now tiles on both desktops, so its mark is gone. When the
        // room goes again, it overflows again: a mark left behind would keep
        // it out of the windows that the overflow floats.
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 900, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        QCOMPARE(fx.zones().size(), 2);
    }

    /// A window that overflowed on one desktop and arrives on another desktop
    /// at the tail of a full layout overflows there too. It does not keep a
    /// tile with no zone.
    void overflowedWindowOverflowsOnAnotherDesktopToo()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(2);
        fx.engine.windowOpened(EngineFixture::windowId(10), kScreen, 900, 0);
        fx.engine.windowOpened(EngineFixture::windowId(11), kScreen, 900, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        const auto span = [&wid](const QString& w) {
            PhosphorEngine::DesktopSpan s;
            s.known = true;
            s.desktops = w == wid
                ? QSet<int>{1, 2}
                : (w.endsWith(QLatin1String("-10")) || w.endsWith(QLatin1String("-11")) ? QSet<int>{2} : QSet<int>{1});
            return s;
        };
        fx.engine.reconcileWindowMemberships(wid, span);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->containsWindow(wid));
        QCOMPARE(fx.zones().size(), 2);
        QVERIFY(fx.state()->isFloating(wid));
        QCOMPARE(fx.state()->tiledWindowCount(), 2);
    }

    /// The user's own float on one desktop stays when the window overflows
    /// and returns on another desktop.
    void userFloatOnAnotherDesktopStays()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 0});
        QVERIFY(!fx.state()->isFloating(wid));
        const auto span = [&wid](const QString& w) {
            PhosphorEngine::DesktopSpan s;
            s.known = true;
            s.desktops = w == wid ? QSet<int>{1, 2} : QSet<int>{1};
            return s;
        };
        fx.engine.setCurrentDesktop(2);
        fx.engine.reconcileWindowMemberships(wid, span);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->containsWindow(wid));
        fx.engine.toggleWindowFloat(wid, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(1);
        fx.engine.windowMinSizeUpdated(wid, 900, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        // The overflow mark of desktop 1 does not return the user's float.
        fx.engine.setCurrentDesktop(2);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(1);
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(2);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
    }

    /// A window that overflowed on two desktops returns on each of them when
    /// it fits there. A return on one desktop keeps the mark of the other.
    void overflowOnTwoDesktopsReturnsOnBoth()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        const QString w10 = EngineFixture::windowId(10);
        const QString w11 = EngineFixture::windowId(11);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(2);
        fx.engine.windowOpened(w10, kScreen, 900, 0);
        fx.engine.windowOpened(w11, kScreen, 900, 0);
        const auto span = [&](const QString& w) {
            PhosphorEngine::DesktopSpan s;
            s.known = true;
            s.desktops = w == wid ? QSet<int>{1, 2} : (w == w10 || w == w11 ? QSet<int>{2} : QSet<int>{1});
            return s;
        };
        fx.engine.reconcileWindowMemberships(wid, span);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(1);
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(2);
        fx.engine.windowMinSizeUpdated(w10, 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
        QCOMPARE(fx.zones().size(), 3);
    }

    /// The user floats a window on one desktop after it returned there. The
    /// overflow mark of another desktop stays, so the window returns there
    /// when room opens: after a float toggle, and after a minimize.
    void userFloatOnOneDesktopKeepsTheOverflowOfAnother_data()
    {
        QTest::addColumn<bool>("minimize");
        QTest::newRow("float toggle") << false;
        QTest::newRow("minimize") << true;
    }

    void userFloatOnOneDesktopKeepsTheOverflowOfAnother()
    {
        QFETCH(bool, minimize);
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        const QString w10 = EngineFixture::windowId(10);
        const QString w11 = EngineFixture::windowId(11);
        fx.openWindows({900, 900, 900});
        fx.engine.setCurrentDesktop(2);
        fx.engine.windowOpened(w10, kScreen, 900, 0);
        fx.engine.windowOpened(w11, kScreen, 900, 0);
        const auto span = [&](const QString& w) {
            PhosphorEngine::DesktopSpan s;
            s.known = true;
            s.desktops = w == wid ? QSet<int>{1, 2} : (w == w10 || w == w11 ? QSet<int>{2} : QSet<int>{1});
            return s;
        };
        fx.engine.reconcileWindowMemberships(wid, span);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(1);
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
        if (minimize) {
            fx.engine.setWindowFloat(wid, true, kScreen);
        } else {
            fx.engine.toggleWindowFloat(wid, kScreen);
        }
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(2);
        fx.engine.windowMinSizeUpdated(w10, 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
        QCOMPARE(fx.zones().size(), 3);
    }

    /// A focus report on another desktop moves a window from the desktop it
    /// left. Its overflow mark on a third desktop stays, so the window still
    /// returns there when room opens.
    void focusMoveKeepsTheOverflowOfAnotherDesktop()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        const QString w10 = EngineFixture::windowId(10);
        const QString w11 = EngineFixture::windowId(11);
        fx.openWindows({100, 100, 900});
        QVERIFY(!fx.state()->isFloating(wid));
        fx.engine.setCurrentDesktop(3);
        fx.engine.windowOpened(w10, kScreen, 900, 0);
        fx.engine.windowOpened(w11, kScreen, 900, 0);
        fx.engine.reconcileWindowMemberships(wid, [&](const QString& w) {
            PhosphorEngine::DesktopSpan s;
            s.known = true;
            s.desktops = w == wid ? QSet<int>{1, 3} : (w == w10 || w == w11 ? QSet<int>{3} : QSet<int>{1});
            return s;
        });
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));
        const PhosphorEngine::TilingStateKey desktop3{kScreen, 3, QString()};
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(wid, desktop3));

        fx.engine.setCurrentDesktop(2);
        fx.engine.windowFocused(wid, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state() && fx.state()->containsWindow(wid));
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(wid, desktop3));

        fx.engine.setCurrentDesktop(3);
        fx.engine.windowMinSizeUpdated(w10, 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
        QCOMPARE(fx.zones().size(), 3);
    }

    /// A focus report on another desktop moves an overflowed window from the
    /// desktop it left. Its mark there goes with it.
    void focusMoveDropsTheMarkOfTheDesktopItLeft()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));
        const PhosphorEngine::TilingStateKey desktop1{kScreen, 1, QString()};
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(wid, desktop1));

        fx.engine.setCurrentDesktop(2);
        fx.engine.windowFocused(wid, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state() && fx.state()->containsWindow(wid));
        QVERIFY(!fx.engine.overflowMarks().isOverflowIn(wid, desktop1));
    }

    /// A drag to another screen that commits ends the place the window had on
    /// its old screen, and the overflow mark of that place goes at once.
    void crossScreenDragCommitDropsTheOldMark()
    {
        EngineFixture fx(QRect(0, 0, 2000, 1200), true);
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));
        QVERIFY(fx.engine.overflowMarks().isOverflow(wid));
        QVERIFY(fx.engine.beginDragInsertPreview(wid, kScreen2));
        fx.engine.commitDragInsertPreview();
        // At the commit, not at the next retile of the old screen, which
        // purges a mark of a window that its state no longer holds.
        QVERIFY(!fx.engine.overflowMarks().isOverflow(wid));
        QCoreApplication::processEvents();
        QVERIFY(!fx.engine.overflowMarks().isOverflow(wid));
    }

    /// A drag of an overflowed window to another screen that the user cancels
    /// puts the window back as overflow. It returns when room opens.
    void crossScreenDragCancelKeepsTheOverflow()
    {
        EngineFixture fx(QRect(0, 0, 2000, 1200), true);
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));
        QVERIFY(fx.engine.beginDragInsertPreview(wid, kScreen2));
        QCoreApplication::processEvents();
        fx.engine.cancelDragInsertPreview();
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->containsWindow(wid));
        QVERIFY(fx.state()->isFloating(wid));
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(wid, PhosphorEngine::TilingStateKey{kScreen, 1, QString()}));

        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));
    }

    /// A window that leaves a desktop takes its overflow mark there with it.
    /// When it comes back to that desktop as the user's float, room there
    /// does not tile it.
    void releasedDesktopDropsItsOverflowMark()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));
        const PhosphorEngine::TilingStateKey desktop1{kScreen, 1, QString()};
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(wid, desktop1));
        const auto spanOf = [&wid](QSet<int> desktops) {
            return [&wid, desktops](const QString& w) {
                PhosphorEngine::DesktopSpan s;
                s.known = true;
                s.desktops = w == wid ? desktops : QSet<int>{1};
                return s;
            };
        };
        fx.engine.setCurrentDesktop(2);
        fx.engine.reconcileWindowMemberships(wid, spanOf({1, 2}));
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(!fx.state()->isFloating(wid));

        fx.engine.reconcileWindowMemberships(wid, spanOf({2}));
        QVERIFY(!fx.engine.overflowMarks().isOverflow(wid));
        fx.engine.toggleWindowFloat(wid, kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->isFloating(wid));

        fx.engine.setCurrentDesktop(1);
        fx.engine.reconcileWindowMemberships(wid, spanOf({1, 2}));
        fx.engine.windowMinSizeUpdated(EngineFixture::windowId(0), 100, 0);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        QVERIFY(fx.state()->containsWindow(wid));
        QVERIFY(fx.state()->isFloating(wid));
    }

    /// A screen rename keeps the overflow mark, in the context of the new
    /// screen name.
    void screenRenameKeepsTheOverflowMark()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(2);
        fx.openWindows({900, 900, 900});
        QVERIFY(fx.state()->isFloating(wid));
        const QString renamed = QStringLiteral("S1-renamed");
        fx.engine.renameScreen(kScreen, renamed);
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(wid, PhosphorEngine::TilingStateKey{renamed, 1, QString()}));
        QVERIFY(!fx.engine.overflowMarks().isOverflowIn(wid, PhosphorEngine::TilingStateKey{kScreen, 1, QString()}));
        QVERIFY(!fx.engine.overflowMarks().isOverflowIn(wid, PhosphorEngine::TilingStateKey{renamed, 2, QString()}));
    }

    /// The new name is that of a screen with windows of its own. They go with
    /// their marks, and the windows that come keep theirs.
    void screenRenameDropsTheMarksOfTheDisplacedWindows()
    {
        EngineFixture fx(QRect(0, 0, 2000, 1200), /*twoScreens=*/true);
        const QString comes = EngineFixture::windowId(2);
        const QString goes = EngineFixture::windowId(12);
        fx.openWindows({900, 900, 900});
        for (const int index : {10, 11, 12}) {
            fx.engine.windowOpened(EngineFixture::windowId(index), kScreen2, 900, 0);
        }
        fx.engine.retile(kScreen2);
        QCoreApplication::processEvents();
        const PhosphorEngine::TilingStateKey target{kScreen2, 1, QString()};
        QVERIFY(fx.engine.overflowMarks().isOverflow(comes));
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(goes, target));
        fx.engine.renameScreen(kScreen, kScreen2);
        QVERIFY(fx.engine.overflowMarks().isOverflowIn(comes, target));
        QVERIFY(!fx.engine.overflowMarks().isOverflow(goes));
    }

    /// A minimum that changed while the window was parked keeps to the screen
    /// cap when the window is seated again on a desktop out of view.
    void parkedMinimumKeepsTheScreenCapOutOfView()
    {
        EngineFixture fx;
        fx.engine.setLiveMinSizeReports(true);
        fx.engine.setCurrentDesktop(2);
        fx.openWindows({0});
        const QString wid = EngineFixture::windowId(0);
        fx.engine.setCurrentDesktop(1);
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();

        QCOMPARE(fx.engine.parkOutput(kScreen).size(), 1);
        fx.engine.pruneStatesForRemovedScreen(kScreen);
        QVERIFY(!fx.engine.isWindowTracked(wid));
        fx.engine.windowMinSizeUpdated(wid, 5000, 0);

        fx.engine.setAutotileScreens(QSet<QString>{kScreen});
        fx.engine.setCurrentDesktop(1);
        QVERIFY(fx.engine.readoptParked(wid, kScreen, kScreen));
        const int cap = static_cast<int>(2000 * PhosphorTiles::AutotileDefaults::MaxSplitRatio);
        QCOMPARE(fx.engine.windowMinimumSize(wid), QSize(cap, 0));
    }

    /// The park keeps each window's minimum while its output is away, also a
    /// minimum that changes in that time. The re-seat lays the window out
    /// with it: a live host reports a minimum only when it changes.
    void parkedWindowComesBackWithItsMinimum_data()
    {
        QTest::addColumn<bool>("changeWhileAway");
        QTest::newRow("same minimum") << false;
        QTest::newRow("minimum changed while away") << true;
    }

    void parkedWindowComesBackWithItsMinimum()
    {
        QFETCH(bool, changeWhileAway);
        EngineFixture fx;
        fx.engine.setLiveMinSizeReports(true);
        fx.openWindows({1200, 0});
        const QString wid = EngineFixture::windowId(0);
        QCOMPARE(fx.engine.windowMinimumSize(wid), QSize(1200, 0));

        QCOMPARE(fx.engine.parkOutput(kScreen).size(), 2);
        fx.engine.pruneStatesForRemovedScreen(kScreen);
        QVERIFY(!fx.engine.isWindowTracked(wid));
        if (changeWhileAway) {
            fx.engine.windowMinSizeUpdated(wid, 1300, 0);
        }

        fx.engine.setAutotileScreens(QSet<QString>{kScreen});
        fx.engine.setCurrentDesktop(1);
        QVERIFY(fx.engine.readoptParked(wid, kScreen, kScreen));
        QVERIFY(fx.engine.readoptParked(EngineFixture::windowId(1), kScreen, kScreen));
        fx.engine.retile(kScreen);
        QCoreApplication::processEvents();
        const int expected = changeWhileAway ? 1300 : 1200;
        QCOMPARE(fx.engine.windowMinimumSize(wid), QSize(expected, 0));
        const int index = fx.state()->tiledWindowIndex(wid);
        QVERIFY(index >= 0 && index < fx.zones().size());
        QVERIFY2(fx.zones().at(index).width() >= expected, qPrintable(QString::number(fx.zones().at(index).width())));
    }

    /// The output is parked again during a return, with the same desktop out of view. The return must leave the new
    /// park alone, so the next return finds the window there.
    void olderReturnLeavesTheNewerPark()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        AutotileEngine& engine = fx.engine;
        const auto holdOnBothDesktops = [&engine, wid] {
            engine.setCurrentDesktop(2);
            engine.reconcileWindowMemberships(wid, [](const QString&) {
                PhosphorEngine::DesktopSpan s;
                s.known = true;
                s.desktops = {1, 2};
                return s;
            });
            engine.setCurrentDesktop(1);
        };
        const auto isOnSecond = [&engine, wid] {
            const auto* const state = engine.stateForContext(kScreen, 2, QString());
            return state && state->managedWindows().contains(wid);
        };
        const auto comesBack = [&engine] {
            engine.pruneStatesForRemovedScreen(kScreen);
            engine.setAutotileScreens(QSet<QString>{kScreen});
            engine.setCurrentDesktop(1);
        };
        fx.openWindows({0, 0});
        holdOnBothDesktops();
        QVERIFY(isOnSecond());
        QCOMPARE(engine.parkOutput(kScreen).size(), 2);
        comesBack();
        int calls = 0;
        bool wasOnSecond = false;
        QObject::connect(&engine, &AutotileEngine::windowFloatingStateSynced, &engine, [&] {
            if (++calls == 1) {
                holdOnBothDesktops();
                wasOnSecond = isOnSecond();
                engine.parkOutput(kScreen);
            }
        });
        QVERIFY(engine.readoptParked(wid, kScreen, kScreen));
        QVERIFY(calls > 0 && wasOnSecond);
        comesBack();
        QVERIFY(!isOnSecond());
        QVERIFY(engine.readoptParked(wid, kScreen, kScreen));
        QVERIFY(isOnSecond());
    }

    /// The window comes back before its screen tiles, and it floats on the desktop in view. The tile that it had on
    /// another desktop stays a tile.
    void parkedTileOutranksAFloatElsewhere()
    {
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        AutotileEngine& engine = fx.engine;
        const auto showOnSecond = [&engine, wid] {
            engine.setCurrentDesktop(2);
            engine.reconcileWindowMemberships(wid, [](const QString&) {
                PhosphorEngine::DesktopSpan s;
                s.known = true;
                s.desktops = {1, 2};
                return s;
            });
        };
        fx.openWindows({0, 0});
        showOnSecond();
        QVERIFY(fx.state()->containsWindow(wid) && !fx.state()->isFloating(wid));
        engine.setCurrentDesktop(1);
        engine.parkOutput(kScreen);
        engine.pruneStatesForRemovedScreen(kScreen);
        engine.setAutotileScreens({});
        QVERIFY(engine.readoptParked(wid, kScreen, kScreen));

        engine.setAutotileScreens(QSet<QString>{kScreen});
        engine.setCurrentDesktop(1);
        engine.windowOpened(wid, kScreen, 0, 0);
        engine.setWindowFloat(wid, true, kScreen);
        QVERIFY(fx.state()->isFloating(wid));
        int synced = 0;
        bool isToldToFloat = true;
        QObject::connect(&engine, &AutotileEngine::windowFloatingStateSynced, &engine,
                         [&synced, &isToldToFloat](const QString&, bool isFloating) {
                             ++synced;
                             isToldToFloat = isFloating;
                         });
        showOnSecond();
        QVERIFY(synced > 0 && !isToldToFloat);
        QVERIFY(fx.state()->containsWindow(wid));
        QVERIFY(!fx.state()->isFloating(wid));
        engine.setCurrentDesktop(1);
        QVERIFY(fx.state()->isFloating(wid));
    }

    /// The re-seat of a window tells its float state. A slot of that signal
    /// can change the park: the output goes away again, or another parked
    /// window closes. The newest entry of the output counts.
    void parkChangesWhileAWindowComesBack_data()
    {
        QTest::addColumn<bool>("isParkedAgain");
        QTest::newRow("output parked again") << true;
        QTest::newRow("last other window of a context dropped") << false;
    }

    void parkChangesWhileAWindowComesBack()
    {
        QFETCH(bool, isParkedAgain);
        EngineFixture fx;
        const QString wid = EngineFixture::windowId(0);
        const QString other = EngineFixture::windowId(1);
        fx.openWindows({0, 0});
        for (const int desktop : {2, 3}) {
            fx.engine.setCurrentDesktop(desktop);
            fx.engine.reconcileWindowMemberships(wid, [&](const QString& w) {
                PhosphorEngine::DesktopSpan s;
                s.known = true;
                s.desktops = w == wid ? QSet<int>{1, 2, 3} : QSet<int>{1};
                return s;
            });
            fx.engine.retile(kScreen);
            QCoreApplication::processEvents();
            QVERIFY(fx.state()->containsWindow(wid));
        }
        fx.engine.setCurrentDesktop(1);
        QCOMPARE(fx.engine.parkOutput(kScreen).size(), 2);
        fx.engine.pruneStatesForRemovedScreen(kScreen);
        fx.engine.setAutotileScreens(QSet<QString>{kScreen});
        fx.engine.setCurrentDesktop(1);

        int calls = 0;
        // The lambda takes no type of this file, because a unity build warns about one.
        AutotileEngine& engine = fx.engine;
        QObject::connect(&engine, &AutotileEngine::windowFloatingStateSynced, &engine,
                         [&engine, &calls, isParkedAgain, other] {
                             if (++calls > 1) {
                                 return;
                             }
                             if (isParkedAgain) {
                                 engine.parkOutput(kScreen);
                             } else {
                                 engine.dropParked(other, kScreen, 0, QString());
                             }
                         });
        QVERIFY(fx.engine.readoptParked(wid, kScreen, kScreen));
        QVERIFY(calls > 0);
        QVERIFY(fx.state()->containsWindow(wid));
        // The output parked again holds the window, and the old places on desktops 2 and 3 wait on.
        QCOMPARE(fx.engine.hasParked(wid, kScreen), isParkedAgain);
        for (const int desktop : {2, 3}) {
            const auto* const state = fx.engine.stateForContext(kScreen, desktop, QString());
            QCOMPARE(state && state->managedWindows().contains(wid), !isParkedAgain);
        }
    }

    /// With "respect minimum size" off, the layout ignores the minimums and
    /// nothing overflows.
    void respectMinimumOffDoesNotOverflow()
    {
        EngineFixture fx;
        fx.engine.config()->respectMinimumSize = false;
        fx.openWindows({900, 900, 900});
        QCOMPARE(fx.zones().size(), 3);
        QVERIFY(!fx.state()->isFloating(EngineFixture::windowId(2)));
    }

    /// Monitor 1 returns under a new ID with granted places while Monitor 2 takes
    /// Monitor 1's old ID with its own windows and split ratio. Disconnecting
    /// Monitor 2 must neither overwrite Monitor 1's ratio nor lose Monitor 2's.
    void swappedMonitorIds_keepSeparateSplitRatios()
    {
        const QString m1Old = kScreen;
        const QString m1New = kScreen2;
        EngineFixture fx(QRect(0, 0, 2000, 1200), /*twoScreens=*/true);
        fx.useAlgorithm(QStringLiteral("test-memory"));
        fx.engine.setContextModeResolver([](const QString&, int desktop, const QString&) {
            return desktop == 2;
        });
        fx.engine.setAutotileScreens(QSet<QString>{m1Old});
        fx.engine.setCurrentDesktopForScreen(m1Old, 2);
        const QString a1 = QStringLiteral("org.example.app|a1");
        const QString a2 = QStringLiteral("org.example.app|a2");
        fx.engine.windowOpened(a1, m1Old, 0, 0);
        fx.engine.windowOpened(a2, m1Old, 0, 0);
        fx.engine.retile(m1Old);
        QCoreApplication::processEvents();
        fx.engine.windowFocused(a1, m1Old);
        fx.engine.increaseMasterRatio(0.2);
        QCoreApplication::processEvents();
        const auto* const initialM1 =
            static_cast<const PhosphorTiles::TilingState*>(fx.engine.stateForContext(m1Old, 2, QString()));
        QVERIFY(initialM1);
        const qreal ratioM1 = initialM1->splitRatio();
        QVERIFY(qAbs(ratioM1 - 0.7) < 0.02);

        // Monitor 1 disconnects while desktop 1 is shown.
        fx.engine.setCurrentDesktopForScreen(m1Old, 1);
        fx.engine.setAutotileScreens({});
        QCOMPARE(fx.engine.parkOutput(m1Old).size(), 2);
        fx.engine.pruneStatesForRemovedScreen(m1Old);

        // Monitor 1 returns under a new ID on desktop 1 (not tiling yet): grants live on m1New.
        fx.engine.setCurrentDesktopForScreen(m1New, 1);
        QVERIFY(fx.engine.readoptParked(a1, m1Old, m1New));
        QVERIFY(fx.engine.readoptParked(a2, m1Old, m1New));
        QVERIFY(!fx.engine.hasParked(a1, m1Old));
        QVERIFY(!fx.engine.hasParked(a2, m1Old));

        // Monitor 2 takes m1Old on desktop 2 with its own windows and split ratio 0.3.
        fx.engine.setCurrentDesktopForScreen(m1Old, 2);
        fx.engine.setAutotileScreens(QSet<QString>{m1Old});
        const QString b1 = QStringLiteral("org.example.app|b1");
        const QString b2 = QStringLiteral("org.example.app|b2");
        fx.engine.windowOpened(b1, m1Old, 0, 0);
        fx.engine.windowOpened(b2, m1Old, 0, 0);
        fx.engine.retile(m1Old);
        QCoreApplication::processEvents();
        fx.engine.windowFocused(b1, m1Old);
        fx.engine.decreaseMasterRatio(0.2);
        QCoreApplication::processEvents();
        const auto* const initialM2 =
            static_cast<const PhosphorTiles::TilingState*>(fx.engine.stateForContext(m1Old, 2, QString()));
        QVERIFY(initialM2);
        const qreal ratioM2 = initialM2->splitRatio();
        QVERIFY(qAbs(ratioM2 - 0.3) < 0.02);

        // Monitor 2 disconnects.
        QCOMPARE(fx.engine.parkOutput(m1Old).size(), 2);
        fx.engine.pruneStatesForRemovedScreen(m1Old);

        // Monitor 1 switches to desktop 2: its granted places restore ratioM1 (0.7), not ratioM2.
        fx.engine.setCurrentDesktopForScreen(m1New, 2);
        fx.engine.setAutotileScreens(QSet<QString>{m1New});
        fx.engine.windowOpened(a2, m1New, 0, 0);
        fx.engine.windowOpened(a1, m1New, 0, 0);
        fx.engine.retile(m1New);
        QCoreApplication::processEvents();
        const auto* const stateM1 =
            static_cast<const PhosphorTiles::TilingState*>(fx.engine.stateForContext(m1New, 2, QString()));
        QVERIFY(stateM1);
        QCOMPARE(stateM1->windowOrder(), QStringList({a1, a2}));
        QVERIFY2(qAbs(stateM1->splitRatio() - ratioM1) < 0.02, "Monitor 1 must keep its own split ratio");

        // Monitor 2 returns on desktop 2: it must keep ratioM2 (0.3), not revert to default.
        fx.engine.setCurrentDesktopForScreen(m1Old, 2);
        fx.engine.setAutotileScreens(QSet<QString>{m1New, m1Old});
        QVERIFY(fx.engine.readoptParked(b1, m1Old, m1Old));
        QVERIFY(fx.engine.readoptParked(b2, m1Old, m1Old));
        fx.engine.retile(m1Old);
        QCoreApplication::processEvents();
        const auto* const stateM2 =
            static_cast<const PhosphorTiles::TilingState*>(fx.engine.stateForContext(m1Old, 2, QString()));
        QVERIFY(stateM2);
        QCOMPARE(stateM2->windowOrder(), QStringList({b1, b2}));
        QVERIFY2(qAbs(stateM2->splitRatio() - ratioM2) < 0.02, "Monitor 2 must keep its own split ratio");
    }

    /// Opening a new window on a hidden desktop under another monitor ID must not
    /// lose the split ratio carried by granted places on that context.
    void newWindowOnHiddenDesktopUnderNewMonitorId_preservesSplitRatio()
    {
        const QString m1Old = kScreen;
        const QString m1New = kScreen2;
        EngineFixture fx(QRect(0, 0, 2000, 1200), /*twoScreens=*/true);
        fx.useAlgorithm(QStringLiteral("test-memory"));
        fx.engine.setContextModeResolver([](const QString&, int desktop, const QString&) {
            return desktop == 2;
        });
        fx.engine.setAutotileScreens(QSet<QString>{m1Old});
        fx.engine.setCurrentDesktopForScreen(m1Old, 2);
        const QString w1 = QStringLiteral("org.example.app|w1");
        const QString w2 = QStringLiteral("org.example.app|w2");
        fx.engine.windowOpened(w1, m1Old, 0, 0);
        fx.engine.windowOpened(w2, m1Old, 0, 0);
        fx.engine.retile(m1Old);
        QCoreApplication::processEvents();
        fx.engine.windowFocused(w1, m1Old);
        fx.engine.increaseMasterRatio(0.2);
        QCoreApplication::processEvents();
        const auto* const initial =
            static_cast<const PhosphorTiles::TilingState*>(fx.engine.stateForContext(m1Old, 2, QString()));
        QVERIFY(initial);
        const qreal tuned = initial->splitRatio();
        QVERIFY(qAbs(tuned - 0.7) < 0.02);

        // First absence, then return under m1New with desktop 1 in view (grants on m1New desktop 2).
        fx.engine.setCurrentDesktopForScreen(m1Old, 1);
        fx.engine.setAutotileScreens({});
        QCOMPARE(fx.engine.parkOutput(m1Old).size(), 2);
        fx.engine.pruneStatesForRemovedScreen(m1Old);
        fx.engine.setCurrentDesktopForScreen(m1New, 1);
        QVERIFY(fx.engine.readoptParked(w1, m1Old, m1New));
        QVERIFY(fx.engine.readoptParked(w2, m1Old, m1New));

        // A new window opens on desktop 2 of m1New without user tuning, then m1New disconnects.
        fx.engine.setCurrentDesktopForScreen(m1New, 2);
        fx.engine.setAutotileScreens(QSet<QString>{m1New});
        const QString w3 = QStringLiteral("org.example.app|w3");
        fx.engine.windowOpened(w3, m1New, 0, 0);
        fx.engine.retile(m1New);
        QCoreApplication::processEvents();
        const QStringList reparked = fx.engine.parkOutput(m1New);
        QVERIFY(reparked.contains(w1));
        QVERIFY(reparked.contains(w2));
        QVERIFY(reparked.contains(w3));
        fx.engine.pruneStatesForRemovedScreen(m1New);

        // m1New returns with desktop 2 in view: all three windows are seated and the tuned ratio survives.
        fx.engine.setCurrentDesktopForScreen(m1New, 2);
        fx.engine.setAutotileScreens(QSet<QString>{m1New});
        QVERIFY(fx.engine.readoptParked(w1, m1New, m1New));
        QVERIFY(fx.engine.readoptParked(w2, m1New, m1New));
        QVERIFY(fx.engine.readoptParked(w3, m1New, m1New));
        fx.engine.retile(m1New);
        QCoreApplication::processEvents();
        const auto* const state =
            static_cast<const PhosphorTiles::TilingState*>(fx.engine.stateForContext(m1New, 2, QString()));
        QVERIFY(state);
        QCOMPARE(state->windowCount(), 3);
        QVERIFY2(qAbs(state->splitRatio() - tuned) < 0.02, "Split ratio must survive a new window on another ID");
    }

    /// An empty or dropped park entry of a third monitor must not be taken over
    /// or interfere with another monitor's parked or granted places.
    void emptyThirdMonitorParkEntry_notTakenOver()
    {
        const QString m1 = kScreen;
        const QString m3 = QStringLiteral("Acme:M3:3003");
        EngineFixture fx;
        fx.engine.setContextModeResolver([](const QString&, int desktop, const QString&) {
            return desktop == 2;
        });

        // Third monitor disconnects with nothing to park, and a parked window on it is dropped.
        QVERIFY(fx.engine.parkOutput(m3).isEmpty());
        QVERIFY(fx.engine.parkedPlaces(QStringLiteral("org.example.app|ghost"), m3).isEmpty());

        fx.engine.setAutotileScreens(QSet<QString>{m1});
        fx.engine.setCurrentDesktopForScreen(m1, 2);
        const QString w1 = QStringLiteral("org.example.app|w1");
        fx.engine.windowOpened(w1, m1, 0, 0);
        fx.engine.retile(m1);
        QCoreApplication::processEvents();

        fx.engine.setCurrentDesktopForScreen(m1, 1);
        fx.engine.setAutotileScreens({});
        QCOMPARE(fx.engine.parkOutput(m1), QStringList{w1});
        fx.engine.pruneStatesForRemovedScreen(m1);

        // Return on m1 (hidden desktop 2 -> granted), then park m3 again: m1's grant stays untouched.
        fx.engine.setCurrentDesktopForScreen(m1, 1);
        QVERIFY(fx.engine.readoptParked(w1, m1, m1));
        QVERIFY(fx.engine.parkOutput(m3).isEmpty());
        QVERIFY(!fx.engine.hasParked(w1, m3));

        // m1 disconnects again: w1 re-parks under m1, not m3.
        QCOMPARE(fx.engine.parkOutput(m1), QStringList{w1});
        QVERIFY(fx.engine.hasParked(w1, m1));
        QVERIFY(!fx.engine.hasParked(w1, m3));
    }
};

QTEST_GUILESS_MAIN(TestAutotileMinSize)
#include "test_autotile_minsize.moc"
