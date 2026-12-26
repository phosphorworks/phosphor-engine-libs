// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/TilingParams.h>
#include <PhosphorTiles/TilingState.h>
#include <PhosphorTiles/TilingStateStore.h>

#include <QSignalSpy>
#include <QString>
#include <QStringList>
#include <QTest>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <memory_resource>
#include <new>
#include <vector>

#if defined(__SANITIZE_ADDRESS__)
#define PT_ASAN_ACTIVE 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define PT_ASAN_ACTIVE 1
#else
#define PT_ASAN_ACTIVE 0
#endif
#else
#define PT_ASAN_ACTIVE 0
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

#if !PT_ASAN_ACTIVE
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

void operator delete(void* p) noexcept
{
    std::free(p);
}

void operator delete[](void* p) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t, std::align_val_t) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t, std::align_val_t) noexcept
{
    std::free(p);
}
#endif

using namespace PhosphorTiles;

class TestTilingStateStore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void generationalHandlesInvalidateOnRemoveAndClear()
    {
        TilingStateStore store(QStringLiteral("DP-1"));
        store.reserve(8);

        QVERIFY(store.addWindow(QStringLiteral("w1")));
        QVERIFY(store.addWindow(QStringLiteral("w2")));
        QVERIFY(store.addWindow(QStringLiteral("w3")));

        const TiledWindowHandle h1 = store.findHandle(QStringLiteral("w1"));
        const TiledWindowHandle h2 = store.findHandle(QStringLiteral("w2"));
        QVERIFY(store.isValidHandle(h1));
        QVERIFY(store.isValidHandle(h2));
        QCOMPARE(store.windowIndex(h2), 1);
        QCOMPARE(store.tiledWindowIndex(h2), 1);

        const auto rem = store.removeWindow(QStringLiteral("w2"));
        QVERIFY(rem.removed);
        QVERIFY(!store.isValidHandle(h2));
        QCOMPARE(store.windowIndex(h2), -1);
        QCOMPARE(store.tiledWindowIndex(h2), -1);
        QCOMPARE(store.windowId(h2), QString());

        // Adding another window recycles h2's slot with an incremented generation.
        QVERIFY(store.addWindow(QStringLiteral("w4")));
        QVERIFY(!store.isValidHandle(h2));
        const TiledWindowHandle h4 = store.findHandle(QStringLiteral("w4"));
        QVERIFY(store.isValidHandle(h4));
        QCOMPARE(h4.index, h2.index);
        QCOMPARE(h4.generation, h2.generation + 1U);

        const auto cleared = store.clear();
        QVERIFY(cleared.changed);
        QVERIFY(cleared.hadWindows);
        QVERIFY(!store.isValidHandle(h1));
        QVERIFY(!store.isValidHandle(h4));
        QCOMPARE(store.windowCount(), 0);
        QCOMPARE(store.tiledWindowCount(), 0);
    }

    void orderMutationsAndMixedFloatingRotation()
    {
        TilingState state(QStringLiteral("eDP-1"));
        QVERIFY(state.addWindow(QStringLiteral("a")));
        QVERIFY(state.addWindow(QStringLiteral("b")));
        QVERIFY(state.addWindow(QStringLiteral("c")));
        QVERIFY(state.addWindow(QStringLiteral("d")));
        state.setFloating(QStringLiteral("b"), true);

        QCOMPARE(state.tiledWindowCount(), 3);
        QCOMPARE(state.tiledWindows(), (QStringList{QStringLiteral("a"), QStringLiteral("c"), QStringLiteral("d")}));
        QCOMPARE(state.floatingWindows(), QStringList{QStringLiteral("b")});

        // Clockwise rotation rotates tiled windows [a, c, d] -> [d, a, c] while keeping b at index 1.
        QVERIFY(state.rotateWindows(true));
        QCOMPARE(state.windowOrder(),
                 (QStringList{QStringLiteral("d"), QStringLiteral("b"), QStringLiteral("a"), QStringLiteral("c")}));
        QCOMPARE(state.tiledWindows(), (QStringList{QStringLiteral("d"), QStringLiteral("a"), QStringLiteral("c")}));

        // Counterclockwise restores [a, c, d] with b still pinned at index 1.
        QVERIFY(state.rotateWindows(false));
        QCOMPARE(state.windowOrder(),
                 (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}));

        // Move tiled window d to tiled index 0 (raw index 0).
        QVERIFY(state.moveToTiledPosition(QStringLiteral("d"), 0));
        QCOMPARE(state.windowOrder(),
                 (QStringList{QStringLiteral("d"), QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
        QCOMPARE(state.splitTree()->leafOrder(), state.tiledWindows());
    }

    void cloneHasTheSameContentAndAStateOfItsOwn()
    {
        TilingState state(QStringLiteral("S1"));
        for (int i = 0; i < 4; ++i) {
            state.addWindow(QStringLiteral("app|%1").arg(i));
        }
        state.removeWindow(QStringLiteral("app|1"));
        state.setFloating(QStringLiteral("app|3"), true);
        state.setSplitRatio(0.7);
        state.setMasterCount(2);
        state.setFocusedWindow(QStringLiteral("app|2"));
        state.setScriptState({{QStringLiteral("key"), 1}});
        TuningSource source;
        source.algorithmId = QStringLiteral("bsp");
        state.setTuningSource(source);
        state.setCalculatedZones({QRect(0, 0, 70, 100), QRect(70, 0, 30, 100)});
        state.setSplitTree(std::make_unique<SplitTree>());
        state.splitTree()->rebuildFromOrder(state.tiledWindows(), 0.7);
        LayoutSettings settings;
        settings.algorithmId = QStringLiteral("bsp");
        settings.innerGap = 9;
        state.setLayoutSettings(settings);

        const std::unique_ptr<TilingState> copy = state.clone();
        QCOMPARE(copy->screenId(), state.screenId());
        QCOMPARE(copy->windowOrder(), state.windowOrder());
        QCOMPARE(copy->tiledWindows(), state.tiledWindows());
        QVERIFY(copy->isFloating(QStringLiteral("app|3")));
        QCOMPARE(copy->splitRatio(), state.splitRatio());
        QCOMPARE(copy->masterCount(), 2);
        QCOMPARE(copy->focusedWindow(), QStringLiteral("app|2"));
        QCOMPARE(copy->scriptState(), state.scriptState());
        QCOMPARE(copy->tuningSource().algorithmId, QStringLiteral("bsp"));
        QCOMPARE(copy->calculatedZones(), state.calculatedZones());
        QVERIFY(copy->layoutSettings());
        QCOMPARE(copy->layoutSettings()->innerGap, 9);
        const QRect area(0, 0, 1000, 500);
        QVERIFY(copy->splitTree());
        QVERIFY(copy->splitTree() != state.splitTree());
        const QVector<QRect> before = state.splitTree()->applyGeometry(area, 0);
        QCOMPARE(copy->splitTree()->applyGeometry(area, 0), before);

        copy->setFloating(QStringLiteral("app|0"), true);
        copy->splitTree()->rebuildFromOrder(copy->tiledWindows(), 0.5);
        QCOMPARE(copy->splitTree()->leafCount(), 1);
        QVERIFY(!state.isFloating(QStringLiteral("app|0")));
        QCOMPARE(state.tiledWindowCount(), 2);
        QCOMPARE(state.splitTree()->applyGeometry(area, 0), before);
    }

    void noOpMutationsEmitNoSignals()
    {
        TilingState state(QStringLiteral("HDMI-1"));
        QVERIFY(state.addWindow(QStringLiteral("a")));
        QVERIFY(state.addWindow(QStringLiteral("b")));

        QSignalSpy orderSpy(&state, &TilingState::windowOrderChanged);
        QSignalSpy stateSpy(&state, &TilingState::stateChanged);
        QSignalSpy floatSpy(&state, &TilingState::floatingChanged);
        QSignalSpy focusSpy(&state, &TilingState::focusedWindowChanged);

        QVERIFY(state.moveWindow(0, 0));
        QVERIFY(state.swapWindows(1, 1));
        QVERIFY(state.promoteToMaster(QStringLiteral("a")));
        state.setFloating(QStringLiteral("a"), false);
        state.setFocusedWindow(QStringLiteral("missing"));

        QCOMPARE(orderSpy.count(), 0);
        QCOMPARE(stateSpy.count(), 0);
        QCOMPARE(floatSpy.count(), 0);
        QCOMPARE(focusSpy.count(), 0);

        // Clearing an already-default state emits nothing.
        TilingState empty(QStringLiteral("DP-2"));
        QSignalSpy emptySpy(&empty, &TilingState::stateChanged);
        empty.clear();
        QCOMPARE(emptySpy.count(), 0);
    }

    void engineFloatMarkEndsWithTheFloat()
    {
        TilingState state(QStringLiteral("DP-1"));
        const QString window = QStringLiteral("w1");
        QVERIFY(state.addWindow(window));
        state.markEngineFloat(window);
        QVERIFY2(!state.isEngineFloat(window), "a tile takes no mark");
        state.setFloating(window, true);
        QVERIFY2(!state.isEngineFloat(window), "a float is the user's until something says otherwise");
        state.markEngineFloat(window);
        QVERIFY(state.isEngineFloat(window));
        state.setFloating(window, true);
        QVERIFY(state.isEngineFloat(window));
        state.setFloating(window, false);
        QVERIFY(!state.isEngineFloat(window));
        state.setFloating(window, true);
        QVERIFY(!state.isEngineFloat(window));

        state.markEngineFloat(window);
        QVERIFY(state.removeWindow(window));
        QVERIFY(state.addWindow(window));
        state.setFloating(window, true);
        QVERIFY(!state.isEngineFloat(window));
    }

    void focusLayerMemoriesAndBuildWindowInfos()
    {
        TilingState state(QStringLiteral("DP-1"));
        QVERIFY(state.addWindow(QStringLiteral("w1")));
        QVERIFY(state.addWindow(QStringLiteral("w2")));
        QVERIFY(state.addWindow(QStringLiteral("w3")));
        state.setFloating(QStringLiteral("w2"), true);

        state.setFocusedWindow(QStringLiteral("w3"));
        QCOMPARE(state.lastTiledFocus(), QStringLiteral("w3"));
        QVERIFY(!state.floatingHasFocus());
        QCOMPARE(state.focusedTiledIndex(), 1);

        int focusedIdx = -1;
        const QVector<WindowInfo> infos = buildWindowInfos(
            &state, 2,
            [](const QString& id) {
                return QStringLiteral("app-") + id;
            },
            focusedIdx);
        QCOMPARE(infos.size(), 2);
        QCOMPARE(infos[0].windowId, QStringLiteral("w1"));
        QCOMPARE(infos[0].appId, QStringLiteral("app-w1"));
        QVERIFY(!infos[0].focused);
        QCOMPARE(infos[1].windowId, QStringLiteral("w3"));
        QVERIFY(infos[1].focused);
        QCOMPARE(focusedIdx, 1);

        // Floating the focused window shifts focus memory to floating layer.
        state.setFloating(QStringLiteral("w3"), true);
        QVERIFY(state.floatingHasFocus());
        QCOMPARE(state.lastTiledFocus(), QString());
        QCOMPARE(state.lastFloatingFocus(), QStringLiteral("w3"));
        QCOMPARE(state.focusedTiledIndex(), -1);

        // Removing the focused floating window clears focus and layer memory.
        QVERIFY(state.removeWindow(QStringLiteral("w3")));
        QCOMPARE(state.focusedWindow(), QString());
        QCOMPARE(state.lastFloatingFocus(), QString());
    }

    void zeroSteadyStateOperatorNewAllocations()
    {
#if !PT_ASAN_ACTIVE
        // Verify that operator new interposition observes allocations inside libPhosphorTiles.
        {
            std::size_t baselineAllocs = 0;
            {
                ScopedAllocCounter baseline;
                TilingStateStore probe(QStringLiteral("DP-1"));
                probe.reserve(64);
                QCOMPARE(probe.windowCount(), 0);
                baselineAllocs = baseline.count();
            }
            QVERIFY(baselineAllocs > 0);
        }
#endif

        constexpr int kCount = 16;
        QStringList ids;
        ids.reserve(kCount);
        for (int i = 0; i < kCount; ++i) {
            ids.append(QStringLiteral("tile-win-%1").arg(i));
        }

        TilingStateStore store(QStringLiteral("DP-1"));
        store.reserve(kCount);
        for (const QString& id : ids) {
            QVERIFY(store.addWindow(id));
        }
        // Pre-reserve the lazily created split tree so steady-state tree ops reuse slots.
        QVERIFY(store.splitTree() != nullptr);
        store.splitTree()->reserveNodes(kCount);
        store.setFloating(ids[0], true);
        store.setFocusedWindow(ids[kCount - 1]);

        alignas(std::max_align_t) std::array<std::byte, 1024> handleBuf;
        std::pmr::monotonic_buffer_resource handleArena(handleBuf.data(), handleBuf.size());
        std::pmr::vector<TiledWindowHandle> tiledHandles(&handleArena);
        tiledHandles.reserve(kCount);

        bool movedOk = false;
        bool swappedOk = false;
        bool rotCwOk = false;
        bool rotCcwOk = false;
        bool moveTiledOk = false;
        bool floatOnOk = false;
        bool floatOffOk = false;
        bool removedOk = false;
        bool addedOk = false;
        int tiledCount = 0;
        int focusedIdx = -1;
        std::size_t steadyAllocs = 0;

        // Steady-state TilingStateStore operations invoke zero C++ operator new calls.
        {
            ScopedAllocCounter counter;

            movedOk = store.moveWindow(1, 2).ok;
            swappedOk = store.swapWindows(2, kCount - 1).ok;
            rotCwOk = store.rotateWindows(true).ok;
            rotCcwOk = store.rotateWindows(false).ok;
            moveTiledOk = store.moveToTiledPosition(ids[kCount - 1], 2).ok;
            floatOnOk = store.setFloating(ids[1], true).changed;
            floatOffOk = store.setFloating(ids[1], false).changed;
            removedOk = store.removeWindow(ids[kCount - 1]).removed;
            addedOk = store.addWindow(ids[kCount - 1]);

            store.setFocusedWindow(ids[2]);
            tiledCount = store.tiledWindowCount();
            focusedIdx = store.tiledWindowIndex(ids[2]);
            store.collectTiledHandles(tiledHandles);

            steadyAllocs = counter.count();
        }
        QVERIFY(movedOk);
        QVERIFY(swappedOk);
        QVERIFY(rotCwOk);
        QVERIFY(rotCcwOk);
        QVERIFY(moveTiledOk);
        QVERIFY(floatOnOk);
        QVERIFY(floatOffOk);
        QVERIFY(removedOk);
        QVERIFY(addedOk);
        QCOMPARE(tiledCount, kCount - 1);
        QVERIFY(focusedIdx >= 0);
        QCOMPARE(static_cast<int>(tiledHandles.size()), kCount - 1);
#if !PT_ASAN_ACTIVE
        QCOMPARE(steadyAllocs, std::size_t{0});
#else
        Q_UNUSED(steadyAllocs);
#endif
    }
};

QTEST_APPLESS_MAIN(TestTilingStateStore)
#include "test_tilingstatestore.moc"
