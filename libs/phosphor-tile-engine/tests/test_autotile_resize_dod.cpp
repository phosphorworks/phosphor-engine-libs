// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/InteractiveResize.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/AutotileEngine.h>
#include <PhosphorTileEngine/NavigationController.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/SplitTreeResize.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/TilingStateStore.h>

#include <QJsonObject>
#include <QLoggingCategory>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QVector>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <utility>

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define PTE_ALLOC_COUNT_DISABLED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer) || __has_feature(memory_sanitizer)
#define PTE_ALLOC_COUNT_DISABLED 1
#endif
#endif

namespace {

thread_local bool g_countAllocs = false;
thread_local std::size_t g_allocCount = 0;

struct ScopedAllocCounter
{
    ScopedAllocCounter()
    {
        g_allocCount = 0;
        g_countAllocs = true;
    }

    ~ScopedAllocCounter()
    {
        g_countAllocs = false;
    }

    std::size_t count() const noexcept
    {
        return g_allocCount;
    }
};

} // namespace

#ifndef PTE_ALLOC_COUNT_DISABLED
void* operator new(std::size_t size)
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    if (size == 0) {
        size = 1;
    }
    void* p = std::malloc(size);
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size)
{
    return ::operator new(size);
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    return std::malloc(size == 0 ? 1 : size);
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept
{
    return ::operator new(size, std::nothrow);
}

void* operator new(std::size_t size, std::align_val_t alignment)
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    const std::size_t align = static_cast<std::size_t>(alignment);
    const std::size_t rounded = ((size == 0 ? 1 : size) + align - 1) & ~(align - 1);
    void* p = std::aligned_alloc(align, rounded);
    if (!p) {
        std::abort();
    }
    return p;
}

void* operator new[](std::size_t size, std::align_val_t alignment)
{
    return ::operator new(size, alignment);
}

void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    if (g_countAllocs) {
        ++g_allocCount;
    }
    const std::size_t align = static_cast<std::size_t>(alignment);
    const std::size_t rounded = ((size == 0 ? 1 : size) + align - 1) & ~(align - 1);
    return std::aligned_alloc(align, rounded);
}

void* operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return ::operator new(size, alignment, std::nothrow);
}

void operator delete(void* ptr) noexcept
{
    std::free(ptr);
}

void operator delete[](void* ptr) noexcept
{
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept
{
    std::free(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept
{
    std::free(ptr);
}

void operator delete(void* ptr, std::align_val_t) noexcept
{
    std::free(ptr);
}

void operator delete[](void* ptr, std::align_val_t) noexcept
{
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept
{
    std::free(ptr);
}

void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept
{
    std::free(ptr);
}
#endif

using namespace PhosphorEngine;
using namespace PhosphorTiles;
using namespace PhosphorTileEngine;

namespace {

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

class TestResizeHookAlgorithm final : public TilingAlgorithm
{
    Q_OBJECT

public:
    bool corruptStructureOnResize = false;
    bool mutateFocusOnResize = false;
    bool recordHookMetrics = true;
    bool isOverlapping = false;
    int masterZone = -1;
    QStringList observedFocusedWindows;
    QStringList observedLastTiledFocuses;
    int resizeCallCount = 0;

    explicit TestResizeHookAlgorithm(QObject* parent = nullptr)
        : TilingAlgorithm(parent)
    {
    }

    QString name() const override
    {
        return QStringLiteral("Test Master Stack");
    }

    QString description() const override
    {
        return QStringLiteral("Headless resize-hook test algorithm");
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

    bool producesOverlappingZones() const override
    {
        return isOverlapping;
    }

    int masterZoneIndex() const override
    {
        return masterZone;
    }

    void onWindowResized(TilingState* state, const ResizeEvent& ev) override
    {
        ++resizeCallCount;
        if (!state || ev.oldRect.width() <= 0) {
            return;
        }
        if (recordHookMetrics) {
            observedFocusedWindows.append(state->focusedWindow());
            observedLastTiledFocuses.append(state->lastTiledFocus());

            QJsonObject scriptState = state->scriptState();
            const int previousCalls = scriptState.value(QLatin1String("hookCalls")).toInt(0);
            scriptState.insert(QLatin1String("hookCalls"), previousCalls + 1);
            state->setScriptState(scriptState);
        }

        const qreal delta = static_cast<qreal>(ev.newRect.width() - ev.oldRect.width()) / 2000.0;
        const qreal next = std::clamp(state->splitRatio() + delta, 0.2, 0.8);
        state->setSplitRatio(next);

        if (mutateFocusOnResize && state->tiledWindowCount() >= 2) {
            state->setFocusedWindow(state->tiledWindows().last());
        }
        if (corruptStructureOnResize) {
            // Mutate membership and attach a split tree so the next frame must
            // detect drift and rebuild the scratch state.
            state->addWindow(QStringLiteral("org.example.app|rogue"));
            state->setFloating(state->tiledWindows().first(), true);
            auto rogueTree = std::make_unique<SplitTree>();
            rogueTree->insertAtEnd(QStringLiteral("org.example.app|rogue"));
            state->setSplitTree(std::move(rogueTree));
        }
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
        // Fail if scriptState leaked across frames (hookCalls must be 1 during preview).
        if (params.state) {
            const int calls = params.state->scriptState().value(QLatin1String("hookCalls")).toInt(0);
            if (calls > 1) {
                return {};
            }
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

struct EngineFixture
{
    TestPhysicalScreenSource screenSource;
    PhosphorScreens::ScreenManager screenManager;
    AlgorithmRegistry registry;
    TestSplitTreeAlgorithm* treeAlgo = nullptr;
    TestResizeHookAlgorithm* hookAlgo = nullptr;
    AutotileEngine engine;

    explicit EngineFixture(const QString& algoId, const QRect& screenRect = QRect(0, 0, 2000, 1200),
                           int maxWindows = 32)
        : screenSource(QStringLiteral("S1"), screenRect)
        , screenManager(PhosphorScreens::ScreenManager::Config{
              .physicalScreenSource = &screenSource,
              .useGeometrySensors = false,
          })
        , engine(nullptr, nullptr, &screenManager, &registry)
    {
        screenManager.start();
        treeAlgo = new TestSplitTreeAlgorithm(&registry);
        hookAlgo = new TestResizeHookAlgorithm(&registry);
        registry.registerAlgorithm(QStringLiteral("test-tree"), treeAlgo);
        registry.registerAlgorithm(QStringLiteral("test-hook"), hookAlgo);

        AutotileConfig cfg;
        cfg.algorithmId = algoId;
        cfg.innerGap = 8;
        cfg.outerGap = 8;
        cfg.maxWindows = maxWindows;
        engine.setAlgorithm(algoId);
        *engine.config() = cfg;
        engine.setCurrentDesktop(1);
        engine.setAutotileScreens(QSet<QString>{QStringLiteral("S1")});
    }

    void populateWindows(int count, int minW = 100, int minH = 80)
    {
        for (int i = 0; i < count; ++i) {
            const QString wid = QStringLiteral("org.example.app|win-%1").arg(i);
            engine.windowOpened(wid, QStringLiteral("S1"), minW, minH);
        }
        engine.retile(QStringLiteral("S1"));
    }
};

} // namespace

class TestAutotileResizeDod : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(
            QStringLiteral("org.phosphor.tile-engine=false\norg.phosphor.tiles=false\nphosphor.screens=false"));
    }

    void tierAInteractiveResizeParityAndCommit()
    {
        EngineFixture fx(QStringLiteral("test-tree"));
        fx.populateWindows(6);

        const TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        QVERIFY(state->splitTree() != nullptr);
        QCOMPARE(state->calculatedZones().size(), 6);
        const qreal initialRootRatio = state->splitTree()->splitRatio(state->splitTree()->rootHandle());
        const QRect initialFirst = state->calculatedZones().first();

        const QString target = QStringLiteral("org.example.app|win-0");
        const auto handle = fx.engine.beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        const LayoutProposal p1 = fx.engine.updateInteractiveResize(*handle, QPoint(120, 0));
        QVERIFY(p1.valid);
        QCOMPARE(p1.frames.size(), 6);
        const QRect grownFirst = p1.frameFor(target);
        QVERIFY(grownFirst.width() > initialFirst.width());

        // Live tree ratio stays untouched during drag preview.
        QCOMPARE(state->splitTree()->splitRatio(state->splitTree()->rootHandle()), initialRootRatio);

        // Repeated updates compute from the initial snapshot, not incrementally.
        const LayoutProposal p2 = fx.engine.updateInteractiveResize(*handle, QPoint(0, 0));
        QVERIFY(p2.valid);
        QCOMPARE(p2.frameFor(target), initialFirst);

        const LayoutProposal p3 = fx.engine.updateInteractiveResize(*handle, QPoint(160, 0));
        QVERIFY(p3.valid);
        const QRect finalProposed = p3.frameFor(target);
        QVERIFY(finalProposed.width() > grownFirst.width());

        // Commit without finalFrames uses lastOverrides captured by updateInteractiveResize.
        QVERIFY(fx.engine.commitInteractiveResize(*handle, {}));
        QVERIFY(state->splitTree()->splitRatio(state->splitTree()->rootHandle()) > initialRootRatio);
        QCOMPARE(state->calculatedZones().size(), 6);
        QCOMPARE(state->calculatedZones().first(), finalProposed);

        // Stale handle is rejected cleanly.
        const LayoutProposal stale = fx.engine.updateInteractiveResize(*handle, QPoint(50, 0));
        QVERIFY(!stale.valid);
        QVERIFY(!fx.engine.commitInteractiveResize(*handle, {}));

        // Cancel leaves the split ratios as they are.
        const qreal committedRatio = state->splitTree()->splitRatio(state->splitTree()->rootHandle());
        const auto handle2 = fx.engine.beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
        QVERIFY(handle2.has_value());
        QVERIFY(fx.engine.updateInteractiveResize(*handle2, QPoint(-140, 0)).valid);
        fx.engine.cancelInteractiveResize(*handle2);
        QCOMPARE(state->splitTree()->splitRatio(state->splitTree()->rootHandle()), committedRatio);
    }

    /// A window opens or closes during a resize, so the splits of the resize are not those of the tree.
    void tierAResizeEndsOnAChangedTree_data()
    {
        QTest::addColumn<bool>("closes");
        QTest::addColumn<bool>("commits");
        QTest::newRow("opens, commit") << false << true;
        QTest::newRow("opens, cancel") << false << false;
        QTest::newRow("closes, commit") << true << true;
        QTest::newRow("closes, cancel") << true << false;
    }
    void tierAResizeEndsOnAChangedTree()
    {
        QFETCH(bool, closes);
        QFETCH(bool, commits);
        EngineFixture fx(QStringLiteral("test-tree"));
        fx.populateWindows(3);
        const TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr && state->splitTree() != nullptr);

        const QString target = QStringLiteral("org.example.app|win-1");
        const auto handle = fx.engine.beginInteractiveResize(target, ResizeEdge::Left, QStringLiteral("S1"));
        QVERIFY(handle.has_value());
        QVERIFY(fx.engine.updateInteractiveResize(*handle, QPoint(-160, 0)).valid);
        if (closes) {
            fx.engine.windowClosed(QStringLiteral("org.example.app|win-0"));
        } else {
            fx.engine.windowOpened(QStringLiteral("org.example.app|win-3"), QStringLiteral("S1"), 100, 80);
        }
        // The user changes a ratio of the new tree.
        SplitTree* const tree = const_cast<TilingState*>(state)->splitTree();
        QVERIFY(PhosphorTiles::applyFlatRatiosToTree(*tree, {PhosphorTiles::SplitRatioOverride{0, 0.3}}));
        fx.engine.retile(QStringLiteral("S1"));
        const QVector<QRect> zones = state->calculatedZones();
        QCOMPARE(zones.size(), closes ? 2 : 4);

        QSignalSpy tiled(&fx.engine, &AutotileEngine::windowsTiled);
        if (commits) {
            QVERIFY(fx.engine.commitInteractiveResize(*handle, {}));
            // The windows leave the frames of the resize.
            QVERIFY(!tiled.isEmpty());
        } else {
            fx.engine.cancelInteractiveResize(*handle);
        }
        QVERIFY(!fx.engine.updateInteractiveResize(*handle, QPoint(50, 0)).valid);
        QCOMPARE(state->splitTree()->splitRatio(state->splitTree()->rootHandle()), 0.3);
        fx.engine.retile(QStringLiteral("S1"));
        QCOMPARE(state->calculatedZones(), zones);
    }

    void tierBResizeEndsOnChangedWindows_data()
    {
        QTest::addColumn<bool>("closes");
        QTest::newRow("opens") << false;
        QTest::newRow("closes") << true;
    }
    void tierBResizeEndsOnChangedWindows()
    {
        QFETCH(bool, closes);
        EngineFixture fx(QStringLiteral("test-hook"));
        fx.populateWindows(3);
        TilingState* const state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        const qreal ratio = state->splitRatio();
        const auto handle = fx.engine.beginInteractiveResize(QStringLiteral("org.example.app|win-0"), ResizeEdge::Right,
                                                             QStringLiteral("S1"));
        QVERIFY(handle.has_value());
        QVERIFY(fx.engine.updateInteractiveResize(*handle, QPoint(160, 0)).valid);
        if (closes) {
            fx.engine.windowClosed(QStringLiteral("org.example.app|win-2"));
        } else {
            fx.engine.windowOpened(QStringLiteral("org.example.app|win-3"), QStringLiteral("S1"), 100, 80);
        }
        QSignalSpy tiled(&fx.engine, &AutotileEngine::windowsTiled);
        QVERIFY(fx.engine.commitInteractiveResize(*handle, {}));
        QVERIFY(!tiled.isEmpty());
        QCOMPARE(state->splitRatio(), ratio);
        QVERIFY(state->scriptState().isEmpty());
        QCOMPARE(state->calculatedZones().size(), closes ? 2 : 4);
    }

    void tierAApplyTreeResizeReflowUsesHandles()
    {
        EngineFixture fx(QStringLiteral("test-tree"));
        fx.populateWindows(6);

        const TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        QVERIFY(state->splitTree() != nullptr);
        const SplitNodeHandle root = state->splitTree()->rootHandle();
        QVERIFY(root.isValid());
        const qreal beforeRatio = state->splitTree()->splitRatio(root);

        const QString target = QStringLiteral("org.example.app|win-0");
        QCOMPARE(state->calculatedZones().size(), 6);
        const QRect oldFrame = state->calculatedZones().first();
        const QRect expandedFrame(oldFrame.x(), oldFrame.y(), oldFrame.width() + 180, oldFrame.height());

        fx.engine.onWindowResized(target, oldFrame, expandedFrame, QStringLiteral("S1"));

        const qreal afterRatio = state->splitTree()->splitRatio(root);
        QVERIFY(afterRatio > beforeRatio);
        QCOMPARE(state->calculatedZones().size(), 6);
        QVERIFY(state->calculatedZones().first().width() > oldFrame.width());

        // Pure translation (both left and right shift by the same offset) does not change the split ratio.
        const QRect currentFrame = state->calculatedZones().first();
        const QRect translatedFrame = currentFrame.translated(40, 0);
        fx.engine.onWindowResized(target, currentFrame, translatedFrame, QStringLiteral("S1"));
        QCOMPARE(state->splitTree()->splitRatio(root), afterRatio);
    }

    void tierBInteractiveResizeScratchStateIsolation()
    {
        EngineFixture fx(QStringLiteral("test-hook"));
        fx.populateWindows(5);

        TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        const QString target = QStringLiteral("org.example.app|win-0");
        const QString focused = QStringLiteral("org.example.app|win-1");
        state->setFocusedWindow(focused);
        const qreal savedRatio = state->splitRatio();
        QCOMPARE(state->calculatedZones().size(), 5);
        const QRect initialFirst = state->calculatedZones().first();

        fx.hookAlgo->mutateFocusOnResize = true;
        fx.hookAlgo->corruptStructureOnResize = true;

        const auto handle = fx.engine.beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        // Frame 1 corrupts scratch state structure, scriptState, splitRatio, and focus.
        const LayoutProposal p1 = fx.engine.updateInteractiveResize(*handle, QPoint(200, 0));
        QVERIFY(p1.valid);
        QCOMPARE(p1.frames.size(), 5);
        QVERIFY(p1.frameFor(target).width() > initialFirst.width());

        // Frame 2 must detect drift, rebuild scratch state, reset scriptState/focus/ratio, and succeed.
        const LayoutProposal p2 = fx.engine.updateInteractiveResize(*handle, QPoint(-200, 0));
        QVERIFY(p2.valid);
        QCOMPARE(p2.frames.size(), 5);
        QVERIFY(p2.frameFor(target).width() < initialFirst.width());

        // Frame 3 with normal hook behavior produces identical geometry for delta 0.
        fx.hookAlgo->corruptStructureOnResize = false;
        const LayoutProposal p3 = fx.engine.updateInteractiveResize(*handle, QPoint(0, 0));
        QVERIFY(p3.valid);
        QCOMPARE(p3.frameFor(target), initialFirst);

        // Verify live state remained untouched and every preview frame observed the saved focusedWindow.
        QCOMPARE(state->splitRatio(), savedRatio);
        QVERIFY(state->scriptState().isEmpty());
        QCOMPARE(state->focusedWindow(), focused);
        QCOMPARE(fx.hookAlgo->observedFocusedWindows.size(), 3);
        for (const QString& seenFocus : std::as_const(fx.hookAlgo->observedFocusedWindows)) {
            QCOMPARE(seenFocus, focused);
        }

        // Commit applies the last proposed resize once to live state.
        QVERIFY(fx.engine.commitInteractiveResize(*handle, {}));
        QCOMPARE(state->scriptState().value(QLatin1String("hookCalls")).toInt(), 1);
    }

    void tierBInteractiveResizeEmptyAndFloatingFocus()
    {
        EngineFixture fx(QStringLiteral("test-hook"));
        fx.populateWindows(4);

        TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        state->setFocusedWindow(QString());
        fx.hookAlgo->mutateFocusOnResize = true;

        const QString target = QStringLiteral("org.example.app|win-0");
        const auto handle = fx.engine.beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
        QVERIFY(handle.has_value());

        QVERIFY(fx.engine.updateInteractiveResize(*handle, QPoint(100, 0)).valid);
        QVERIFY(fx.engine.updateInteractiveResize(*handle, QPoint(150, 0)).valid);
        fx.engine.cancelInteractiveResize(*handle);

        // Both frames must observe empty focusedWindow and empty lastTiledFocus even though frame 1 mutated focus.
        QCOMPARE(fx.hookAlgo->observedFocusedWindows.size(), 2);
        QCOMPARE(fx.hookAlgo->observedFocusedWindows[0], QString());
        QCOMPARE(fx.hookAlgo->observedFocusedWindows[1], QString());
        QCOMPARE(fx.hookAlgo->observedLastTiledFocuses.size(), 2);
        QCOMPARE(fx.hookAlgo->observedLastTiledFocuses[0], QString());
        QCOMPARE(fx.hookAlgo->observedLastTiledFocuses[1], QString());
    }

    void recalculateApplyOverflowAndDragInsertParity()
    {
        EngineFixture fx(QStringLiteral("test-hook"), QRect(0, 0, 2000, 1200), /*maxWindows=*/4);
        QSignalSpy batchFloatedSpy(&fx.engine, &AutotileEngine::windowsBatchFloated);

        fx.populateWindows(6);

        TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        QCOMPARE(state->tiledWindowCount(), 4);
        QCOMPARE(state->store().floatingWindowCount(), 2);
        QCOMPARE(state->calculatedZones().size(), 4);
        QVERIFY(!batchFloatedSpy.isEmpty());

        // NavigationController resolves tiled focus and directional neighbors via store-backed state.
        // With 1 master (win-0) and 3 stacked tiles (win-1..win-3), win-2 sits directly right of win-0's center.
        QSignalSpy activateSpy(&fx.engine, &AutotileEngine::activateWindowRequested);
        state->setFocusedWindow(QStringLiteral("org.example.app|win-0"));
        NavigationController nav(&fx.engine);
        nav.focusInDirection(QStringLiteral("right"), QStringLiteral("focus"));
        QCOMPARE(activateSpy.count(), 1);
        QCOMPARE(activateSpy.takeFirst().at(0).toString(), QStringLiteral("org.example.app|win-2"));
        state->setFocusedWindow(QStringLiteral("org.example.app|win-2"));
        nav.focusInDirection(QStringLiteral("up"), QStringLiteral("focus"));
        QCOMPARE(activateSpy.count(), 1);
        QCOMPARE(activateSpy.takeFirst().at(0).toString(), QStringLiteral("org.example.app|win-1"));

        // Drag-insert hit test resolves each zone accurately and holds index outside zones.
        const QString dragged = QStringLiteral("org.example.app|win-0");
        QVERIFY(fx.engine.beginDragInsertPreview(dragged, QStringLiteral("S1")));
        for (int i = 0; i < 4; ++i) {
            const QPoint center = state->calculatedZones().at(i).center();
            QCOMPARE(fx.engine.computeDragInsertIndexAtPoint(QStringLiteral("S1"), center), i);
        }
        QCOMPARE(fx.engine.computeDragInsertIndexAtPoint(QStringLiteral("S1"), QPoint(-100, -100)), 0);
        fx.engine.cancelDragInsertPreview();
    }

    /// A compositor that floats no minimized window leaves it in the layout. The focus passes over it, and its tile
    /// stays.
    void focusPassesOverMinimizedWindows()
    {
        // The registry outlives the engine that reads it.
        PhosphorEngine::WindowRegistry windows;
        EngineFixture fx(QStringLiteral("test-hook"));
        fx.engine.setWindowRegistry(&windows);
        fx.populateWindows(4);
        TilingState* state = fx.engine.tilingStateForScreen(QStringLiteral("S1"));
        QVERIFY(state != nullptr);
        QCOMPARE(state->calculatedZones().size(), 4);
        const auto window = [](int i) {
            return QStringLiteral("org.example.app|win-%1").arg(i);
        };
        const auto setMinimized = [&windows](int i, bool minimized) {
            PhosphorEngine::WindowMetadata metadata;
            metadata.isMinimized = minimized;
            windows.upsert(QStringLiteral("win-%1").arg(i), metadata);
        };
        QSignalSpy activateSpy(&fx.engine, &AutotileEngine::activateWindowRequested);
        NavigationController nav(&fx.engine);
        const auto target = [&](int from, const auto& action) {
            state->setFocusedWindow(window(from));
            activateSpy.clear();
            action();
            return activateSpy.isEmpty() ? QString() : activateSpy.first().first().toString();
        };
        const auto focus = [&](int from, const QString& direction) {
            return target(from, [&]() {
                nav.focusInDirection(direction, QStringLiteral("focus"));
            });
        };
        const auto next = [&](int from) {
            return target(from, [&]() {
                nav.focusNext();
            });
        };
        const auto previous = [&](int from) {
            return target(from, [&]() {
                nav.focusPrevious();
            });
        };
        const auto master = [&]() {
            return target(3, [&]() {
                nav.focusMaster();
            });
        };

        // The window 0 is the master, and the others are in a stack beside it.
        QCOMPARE(focus(0, QStringLiteral("right")), window(2));
        setMinimized(2, true);
        QVERIFY(QStringList({window(1), window(3)}).contains(focus(0, QStringLiteral("right"))));
        QCOMPARE(focus(1, QStringLiteral("down")), window(3));
        QCOMPARE(next(1), window(3));
        QCOMPARE(previous(3), window(1));

        setMinimized(0, true);
        QCOMPARE(focus(1, QStringLiteral("left")), QString());
        QCOMPARE(master(), window(1));
        QCOMPARE(next(3), window(1));
        QCOMPARE(fx.engine.entryWindowForCrossing(QStringLiteral("S1"), QStringLiteral("right")), window(1));

        setMinimized(1, true);
        setMinimized(3, true);
        QCOMPARE(focus(1, QStringLiteral("down")), QString());
        QCOMPARE(next(1), QString());
        QCOMPARE(master(), QString());
        QCOMPARE(fx.engine.entryWindowForCrossing(QStringLiteral("S1"), QStringLiteral("right")), QString());

        // Without a computed layout, the focus goes along the order.
        setMinimized(3, false);
        const QVector<QRect> zones = state->calculatedZones();
        state->setCalculatedZones({});
        QCOMPARE(focus(0, QStringLiteral("right")), window(3));
        state->setCalculatedZones(zones);
        setMinimized(3, true);

        // The tiles stay.
        QCOMPARE(state->tiledWindowCount(), 4);
        setMinimized(2, false);
        QCOMPARE(focus(0, QStringLiteral("right")), window(2));

        // A rotation of windows that lie on each other gives the focus to the front one that shows.
        fx.hookAlgo->isOverlapping = true;
        const auto rotate = [&]() {
            const QString front = target(2, [&]() {
                nav.rotateWindowOrder(true);
                QCoreApplication::processEvents();
            });
            return std::pair(front, state->tiledWindows());
        };
        for (const int i : {0, 1, 3}) {
            setMinimized(i, false);
        }
        const auto [last, order] = rotate();
        QCOMPARE(last, order.last());
        setMinimized(order.at(2).section(QLatin1Char('-'), -1).toInt(), true);
        const auto [shown, nextOrder] = rotate();
        QCOMPARE(nextOrder.last(), order.at(2));
        QCOMPARE(shown, nextOrder.at(2));
        // The master zone gets a minimized window, so the focus stays.
        fx.hookAlgo->masterZone = 0;
        const auto [master0, masterOrder] = rotate();
        QCOMPARE(masterOrder.first(), order.at(2));
        QCOMPARE(master0, QString());
        const auto [master1, lastOrder] = rotate();
        QCOMPARE(master1, lastOrder.first());
    }

    void tierBInteractiveResizeZeroOperatorNewAllocations()
    {
        EngineFixture fx(QStringLiteral("test-hook"));
        fx.hookAlgo->recordHookMetrics = false;
        fx.populateWindows(12);
        const QString target = QStringLiteral("org.example.app|win-0");

        std::optional<ResizeSessionHandle> handle;
        std::size_t baselineAllocs = 0;
        {
            // Probe cross-DSO operator new interposition inside libPhosphorTileEngine.so:
            // beginInteractiveResize allocates TileInteractiveResizeTable and scratchPreviewState.
            ScopedAllocCounter baseline;
            handle = fx.engine.beginInteractiveResize(target, ResizeEdge::Right, QStringLiteral("S1"));
            baselineAllocs = baseline.count();
        }
        QVERIFY(handle.has_value());
#ifndef PTE_ALLOC_COUNT_DISABLED
        QVERIFY(baselineAllocs > 0);
#else
        Q_UNUSED(baselineAllocs);
#endif

        // Warm up once before counting steady-state preview ticks.
        const LayoutProposal warmup = fx.engine.updateInteractiveResize(*handle, QPoint(10, 0));
        QVERIFY(warmup.valid);
        QCOMPARE(warmup.frames.size(), 12);

        int validFrames = 0;
        std::size_t steadyAllocs = 0;
        {
            ScopedAllocCounter counter;
            for (int frame = 0; frame < 64; ++frame) {
                const int dx = (frame - 32) * 4;
                const LayoutProposal prop = fx.engine.updateInteractiveResize(*handle, QPoint(dx, 0));
                if (prop.valid && prop.frames.size() == 12) {
                    ++validFrames;
                }
            }
            steadyAllocs = counter.count();
        }
        fx.engine.cancelInteractiveResize(*handle);
        QCOMPARE(validFrames, 64);
#ifndef PTE_ALLOC_COUNT_DISABLED
        QCOMPARE(steadyAllocs, std::size_t{0});
#else
        Q_UNUSED(steadyAllocs);
#endif
    }
};

QTEST_GUILESS_MAIN(TestAutotileResizeDod)
#include "test_autotile_resize_dod.moc"
