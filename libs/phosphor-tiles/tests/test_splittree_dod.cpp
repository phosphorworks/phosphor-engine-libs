// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorTiles/SplitTree.h>
#include <PhosphorTiles/SplitTreeResize.h>
#include <PhosphorTiles/TilingState.h>

#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QVector>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory_resource>
#include <new>
#include <span>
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

class TestSplitTreeDod : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void generationalHandlesRejectStaleLookups()
    {
        SplitTree tree;
        tree.reserveNodes(8);
        tree.insertAtEnd(QStringLiteral("a"));
        tree.insertAtEnd(QStringLiteral("b"));
        tree.insertAtEnd(QStringLiteral("c"));

        const SplitNodeHandle root = tree.rootHandle();
        const SplitNodeHandle leafA = tree.leafHandleForWindow(QStringLiteral("a"));
        const SplitNodeHandle leafB = tree.leafHandleForWindow(QStringLiteral("b"));
        const SplitNodeHandle leafC = tree.leafHandleForWindow(QStringLiteral("c"));
        const SplitNodeHandle inner = tree.secondChild(root);

        QVERIFY(tree.isValidHandle(root));
        QVERIFY(!tree.isLeaf(root));
        QVERIFY(tree.isValidHandle(leafA));
        QVERIFY(tree.isLeaf(leafA));
        QCOMPARE(tree.windowId(leafA), QStringLiteral("a"));
        QCOMPARE(tree.firstChild(root), leafA);
        QCOMPARE(tree.parent(leafA), root);
        QCOMPARE(tree.parent(leafB), inner);
        QCOMPARE(tree.parent(leafC), inner);

        // Removing b frees leafB and collapses inner, incrementing both generations.
        tree.remove(QStringLiteral("b"));
        QVERIFY(!tree.isValidHandle(leafB));
        QVERIFY(!tree.isValidHandle(inner));
        QVERIFY(!tree.resizeSplitHandle(inner, 0.7));
        QCOMPARE(tree.windowId(leafB), QString());

        // Re-inserting recycles the freed slots with incremented generations so old handles stay invalid.
        tree.insertAtEnd(QStringLiteral("d"));
        QVERIFY(!tree.isValidHandle(leafB));
        QVERIFY(!tree.isValidHandle(inner));
        const SplitNodeHandle leafD = tree.leafHandleForWindow(QStringLiteral("d"));
        QVERIFY(tree.isValidHandle(leafD));
        QCOMPARE(tree.windowId(leafD), QStringLiteral("d"));
        const bool recycledB = (leafD.index == leafB.index && leafD.generation == leafB.generation + 1U);
        const bool recycledInner = (leafD.index == inner.index && leafD.generation == inner.generation + 1U);
        QVERIFY(recycledB || recycledInner);
    }

    void handleAndLegacyBridgeStayInSync()
    {
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("w1"));
        tree.insertAtEnd(QStringLiteral("w2"));
        tree.insertAtEnd(QStringLiteral("w3"));

        const SplitNodeHandle rootH = tree.rootHandle();
        const SplitNodeHandle ownerRight = tree.splitHandleOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Right);
        const SplitNodeHandle ownerTop = tree.splitHandleOwningEdge(QStringLiteral("w3"), SplitTree::Edge::Top);
        QCOMPARE(ownerRight, rootH);
        QCOMPARE(ownerTop, tree.secondChild(rootH));
        QVERIFY(!tree.splitHandleOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Left).isValid());

        // Legacy pointer API matches handle resolution.
        SplitNode* rootPtr = tree.root();
        QVERIFY(rootPtr != nullptr);
        QCOMPARE(tree.splitOwningEdge(QStringLiteral("w1"), SplitTree::Edge::Right), rootPtr);
        QCOMPARE(tree.splitOwningEdge(QStringLiteral("w3"), SplitTree::Edge::Top), rootPtr->second.get());

        // Direct legacy field mutation propagates to SoA reads and geometry.
        rootPtr->splitRatio = 0.75;
        QCOMPARE(tree.splitRatio(rootH), 0.75);
        const QVector<QRect> zones = tree.applyGeometry(QRect(0, 0, 1000, 1000), 0);
        QCOMPARE(zones.size(), 3);
        QCOMPARE(zones[0].width(), 750);

        const FlatSplitTree flat = FlatSplitTree::fromTree(tree);
        QCOMPARE(flat.nodes[0].splitRatio, 0.75);

        // Handle resize updates cached legacy node in place without invalidating pointer.
        QVERIFY(tree.resizeSplitHandle(rootH, 0.3));
        QCOMPARE(rootPtr->splitRatio, 0.3);
        QCOMPARE(tree.splitRatio(rootH), 0.3);

        // Legacy resizeSplitNode updates SoA ratio.
        tree.resizeSplitNode(rootPtr, 0.6);
        QCOMPARE(tree.splitRatio(rootH), 0.6);

        // Empty braced-init call stays unambiguous with rebuildFromOrder(const QStringList&, qreal).
        QVERIFY(tree.rebuildFromOrder({}));
        QVERIFY(tree.isEmpty());
    }

    void geometryMatchesFlatGeometryAcrossNormalAndDegenerateGaps()
    {
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("a"), 0.4);
        tree.insertAtEnd(QStringLiteral("b"), 0.4);
        tree.insertAtEnd(QStringLiteral("c"), 0.65);
        tree.insertAtPosition(QStringLiteral("d"), 1, 0.35);

        const FlatSplitTree flat = FlatSplitTree::fromTree(tree);
        QCOMPARE(flat.leafCount(), 4);

        const QRect normalArea(10, 20, 1920, 1080);
        const QVector<QRect> treeZones = tree.applyGeometry(normalArea, 12);
        const QVector<QRect> flatZones = applyFlatGeometry(flat, normalArea, 12);
        QCOMPARE(treeZones, flatZones);

        QVector<QRect> reusedZones;
        tree.applyGeometryInto(normalArea, 12, reusedZones);
        QCOMPARE(reusedZones, treeZones);

        QVector<QRect> flatReused;
        applyFlatGeometryInto(flat, normalArea, 12, flatReused);
        QCOMPARE(flatReused, treeZones);

        // When innerGap exceeds available width, the second subtree collapses to 1x1 origin rects.
        const QRect tinyArea(5, 7, 10, 10);
        const QVector<QRect> treeDegenerate = tree.applyGeometry(tinyArea, 50);
        const QVector<QRect> flatDegenerate = applyFlatGeometry(flat, tinyArea, 50);
        QCOMPARE(treeDegenerate.size(), 4);
        QCOMPARE(treeDegenerate, flatDegenerate);
        QCOMPARE(treeDegenerate[0], tinyArea);
        const QRect originRect(tinyArea.x(), tinyArea.y(), 1, 1);
        QCOMPARE(treeDegenerate[1], originRect);
        QCOMPARE(treeDegenerate[2], originRect);
        QCOMPARE(treeDegenerate[3], originRect);
    }

    void flatMinSizesAndApplyRatiosToTree()
    {
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("a"));
        tree.insertAtEnd(QStringLiteral("b"));
        tree.insertAtEnd(QStringLiteral("c"));

        const FlatSplitTree flat = FlatSplitTree::fromTree(tree);
        const QVector<QSize> mins = {QSize(300, 200), QSize(250, 150), QSize(200, 180)};

        // Root splits vertically so width sums first and max(second) while height takes max.
        const QSize totalMin = subtreeMinSize(flat, 0, 10, mins);
        QCOMPARE(totalMin.width(), 300 + 10 + 250);
        QCOMPARE(totalMin.height(), std::max(200, 150 + 10 + 180));

        const qreal clamped = clampSplitRatioToMinSizes(flat, 0, QRect(0, 0, 1000, 800), 10, 0.1, mins);
        const QVector<QRect> zones = applyFlatGeometry(flat, QRect(0, 0, 1000, 800), 10, {{0, clamped}});
        QVERIFY(zones[0].width() >= 300);

        QVERIFY(applyFlatRatiosToTree(tree, {{0, 0.62}}));
        QCOMPARE(tree.splitRatio(tree.rootHandle()), 0.62);
    }

    void rebuildFromOrderPreservesLeafPairsAndDeduplicates()
    {
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("a"));
        tree.insertAtEnd(QStringLiteral("b"));
        tree.insertAtEnd(QStringLiteral("c"));
        tree.resizeSplit(QStringLiteral("b"), 0.72);

        const SplitNodeHandle oldRoot = tree.rootHandle();
        // Rebuilding with the reversed leaf pair (c, b) preserves the tuned ratio and direction.
        QVERIFY(tree.rebuildFromOrder({QStringLiteral("a"), QStringLiteral("c"), QStringLiteral("b")}, 0.5));
        QVERIFY(!tree.isValidHandle(oldRoot));
        const SplitNodeHandle inner = tree.secondChild(tree.rootHandle());
        QCOMPARE(tree.splitRatio(inner), 0.72);

        // Breaking the pair resets the inner split to default.
        QVERIFY(tree.rebuildFromOrder({QStringLiteral("b"), QStringLiteral("a"), QStringLiteral("c")}, 0.5));
        const SplitNodeHandle brokenInner = tree.secondChild(tree.rootHandle());
        QCOMPARE(tree.splitRatio(brokenInner), 0.5);

        // Exact MaxRuntimeTreeDepth unique windows plus trailing duplicate must NOT truncate.
        QStringList atCap;
        atCap.reserve(AutotileDefaults::MaxRuntimeTreeDepth + 2);
        for (int i = 0; i < AutotileDefaults::MaxRuntimeTreeDepth; ++i) {
            atCap.append(QStringLiteral("w%1").arg(i));
        }
        atCap.append(QStringLiteral("w0"));
        atCap.append(QString());
        QVERIFY(tree.rebuildFromOrder(atCap, 0.5));
        QCOMPARE(tree.leafCount(), AutotileDefaults::MaxRuntimeTreeDepth);

        // One extra unique window must truncate and return false.
        atCap.append(QStringLiteral("overflow"));
        QVERIFY(!tree.rebuildFromOrder(atCap, 0.5));
        QCOMPARE(tree.leafCount(), AutotileDefaults::MaxRuntimeTreeDepth);
    }

    void insertAtPositionMatchesTileOrder()
    {
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("a"));
        tree.insertAtEnd(QStringLiteral("b"));
        tree.insertAtEnd(QStringLiteral("c"));
        QCOMPARE(tree.leafOrder(), (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));

        // Inserting at position 0 places the window before the existing leaf at 0.
        tree.insertAtPosition(QStringLiteral("x0"), 0, 0.7);
        QCOMPARE(tree.leafOrder(),
                 (QStringList{QStringLiteral("x0"), QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));

        // Inserting in the middle places the window at that exact index.
        tree.insertAtPosition(QStringLiteral("x2"), 2, 0.6);
        QCOMPARE(tree.leafOrder(),
                 (QStringList{QStringLiteral("x0"), QStringLiteral("a"), QStringLiteral("x2"), QStringLiteral("b"),
                              QStringLiteral("c")}));

        // Out-of-range and negative positions fall back to appending at the end.
        tree.insertAtPosition(QStringLiteral("end1"), 99, 0.5);
        tree.insertAtPosition(QStringLiteral("end2"), -1, 0.5);
        QCOMPARE(tree.leafOrder(),
                 (QStringList{QStringLiteral("x0"), QStringLiteral("a"), QStringLiteral("x2"), QStringLiteral("b"),
                              QStringLiteral("c"), QStringLiteral("end1"), QStringLiteral("end2")}));

        // TilingState::addWindow at arbitrary positions keeps splitTree()->leafOrder() aligned with tiledWindows().
        TilingState state(QStringLiteral("DP-1"));
        QVERIFY(state.addWindow(QStringLiteral("w2")));
        QVERIFY(state.addWindow(QStringLiteral("w3")));
        QVERIFY(state.splitTree() != nullptr);
        QCOMPARE(state.splitTree()->leafOrder(), state.tiledWindows());
        QVERIFY(state.addWindow(QStringLiteral("w1"), 0));
        QCOMPARE(state.tiledWindows(), (QStringList{QStringLiteral("w1"), QStringLiteral("w2"), QStringLiteral("w3")}));
        QCOMPARE(state.splitTree()->leafOrder(), state.tiledWindows());
        QVERIFY(state.addWindow(QStringLiteral("w1b"), 1));
        QCOMPARE(
            state.tiledWindows(),
            (QStringList{QStringLiteral("w1"), QStringLiteral("w1b"), QStringLiteral("w2"), QStringLiteral("w3")}));
        QCOMPARE(state.splitTree()->leafOrder(), state.tiledWindows());
    }

    void insertAtPositionAndDepthRestoresSubtreeStructure()
    {
        // Wrapping the root when A returns at position 0, depth 0 after B and C formed root(B, C).
        SplitTree tree;
        tree.insertAtEnd(QStringLiteral("b"), 0.6);
        tree.insertAtEnd(QStringLiteral("c"), 0.6);
        QCOMPARE(tree.splitRatio(tree.rootHandle()), 0.6);
        QVERIFY(!tree.splitHorizontal(tree.rootHandle()));

        tree.insertAtPositionAndDepth(QStringLiteral("a"), 0, 0, 0.7);
        QCOMPARE(tree.leafOrder(), (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
        const SplitNodeHandle root = tree.rootHandle();
        QCOMPARE(tree.splitRatio(root), 0.7);
        QVERIFY(!tree.splitHorizontal(root));
        QCOMPARE(tree.windowId(tree.firstChild(root)), QStringLiteral("a"));
        const SplitNodeHandle inner = tree.secondChild(root);
        QCOMPARE(tree.splitRatio(inner), 0.6);
        QVERIFY(tree.splitHorizontal(inner));
        QCOMPARE(tree.windowId(tree.firstChild(inner)), QStringLiteral("b"));
        QCOMPARE(tree.windowId(tree.secondChild(inner)), QStringLiteral("c"));

        // Wrapping an inner subtree: A, C, D -> B returns at position 1, depth 1.
        SplitTree tree4;
        tree4.insertAtEnd(QStringLiteral("a"), 0.7);
        tree4.insertAtEnd(QStringLiteral("c"), 0.7);
        tree4.insertAtEnd(QStringLiteral("d"), 0.4);
        tree4.insertAtPositionAndDepth(QStringLiteral("b"), 1, 1, 0.6);
        QCOMPARE(tree4.leafOrder(),
                 (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}));
        const SplitNodeHandle r4 = tree4.rootHandle();
        const SplitNodeHandle n1 = tree4.secondChild(r4);
        const SplitNodeHandle n2 = tree4.secondChild(n1);
        QCOMPARE(tree4.splitRatio(r4), 0.7);
        QVERIFY(!tree4.splitHorizontal(r4));
        QCOMPARE(tree4.windowId(tree4.firstChild(r4)), QStringLiteral("a"));
        QCOMPARE(tree4.splitRatio(n1), 0.6);
        QVERIFY(tree4.splitHorizontal(n1));
        QCOMPARE(tree4.windowId(tree4.firstChild(n1)), QStringLiteral("b"));
        QCOMPARE(tree4.splitRatio(n2), 0.4);
        QVERIFY(!tree4.splitHorizontal(n2));
        QCOMPARE(tree4.windowId(tree4.firstChild(n2)), QStringLiteral("c"));
        QCOMPARE(tree4.windowId(tree4.secondChild(n2)), QStringLiteral("d"));

        // Not wrapping above targetDepth: B at depth 1 with targetDepth 1 splits leaf B without touching root.
        SplitTree balanced;
        balanced.insertAtEnd(QStringLiteral("b"), 0.7);
        balanced.insertAtEnd(QStringLiteral("c"), 0.7);
        balanced.insertAtEnd(QStringLiteral("d"), 0.6);
        balanced.insertAtPositionAndDepth(QStringLiteral("a"), 0, 1, 0.3);
        QCOMPARE(balanced.leafOrder(),
                 (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d")}));
        const SplitNodeHandle br = balanced.rootHandle();
        QCOMPARE(balanced.splitRatio(br), 0.7);
        const SplitNodeHandle leftSub = balanced.firstChild(br);
        QCOMPARE(balanced.splitRatio(leftSub), 0.3);
        QCOMPARE(balanced.windowId(balanced.firstChild(leftSub)), QStringLiteral("a"));
        QCOMPARE(balanced.windowId(balanced.secondChild(leftSub)), QStringLiteral("b"));

        // Removing and re-inserting at the same position and depth preserves alternating split axes.
        for (const bool portrait : {false, true}) {
            SplitTree roundTrip;
            roundTrip.setRootSplitHorizontal(portrait);
            roundTrip.insertAtEnd(QStringLiteral("a"), 0.7);
            roundTrip.insertAtEnd(QStringLiteral("b"), 0.7);
            roundTrip.insertAtEnd(QStringLiteral("c"), 0.6);
            QCOMPARE(roundTrip.splitHorizontal(roundTrip.rootHandle()), portrait);
            QCOMPARE(roundTrip.splitHorizontal(roundTrip.secondChild(roundTrip.rootHandle())), !portrait);

            roundTrip.remove(QStringLiteral("a"));
            // Promoted inner split keeps its original axis (!portrait).
            QCOMPARE(roundTrip.splitHorizontal(roundTrip.rootHandle()), !portrait);

            roundTrip.insertAtPositionAndDepth(QStringLiteral("a"), 0, 0, 0.7);
            QCOMPARE(roundTrip.leafOrder(),
                     (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
            const SplitNodeHandle rtRoot = roundTrip.rootHandle();
            const SplitNodeHandle rtInner = roundTrip.secondChild(rtRoot);
            QCOMPARE(roundTrip.splitHorizontal(rtRoot), portrait);
            QCOMPARE(roundTrip.splitHorizontal(rtInner), !portrait);
            QCOMPARE(roundTrip.splitRatio(rtRoot), 0.7);
            QCOMPARE(roundTrip.splitRatio(rtInner), 0.6);
        }

        // Wrapping a multi-level subtree with both first and second internal children flips every level.
        SplitTree nested;
        nested.insertAtEnd(QStringLiteral("b"), 0.55);
        nested.insertAtEnd(QStringLiteral("d"), 0.55);
        nested.insertAtPosition(QStringLiteral("c"), 0, 0.45);
        nested.insertAtEnd(QStringLiteral("e"), 0.65);
        // nested is root(V, left(H, c, b), right(H, d, e)).
        QVERIFY(!nested.splitHorizontal(nested.rootHandle()));
        QVERIFY(nested.splitHorizontal(nested.firstChild(nested.rootHandle())));
        QVERIFY(nested.splitHorizontal(nested.secondChild(nested.rootHandle())));

        nested.insertAtPositionAndDepth(QStringLiteral("a"), 0, 0, 0.7);
        QCOMPARE(nested.leafOrder(),
                 (QStringList{QStringLiteral("a"), QStringLiteral("c"), QStringLiteral("b"), QStringLiteral("d"),
                              QStringLiteral("e")}));
        const SplitNodeHandle nRoot = nested.rootHandle();
        const SplitNodeHandle wrapped = nested.secondChild(nRoot);
        const SplitNodeHandle wrappedFirst = nested.firstChild(wrapped);
        const SplitNodeHandle wrappedSecond = nested.secondChild(wrapped);
        QVERIFY(!nested.splitHorizontal(nRoot));
        QCOMPARE(nested.splitRatio(nRoot), 0.7);
        QCOMPARE(nested.windowId(nested.firstChild(nRoot)), QStringLiteral("a"));
        QVERIFY(nested.splitHorizontal(wrapped));
        QCOMPARE(nested.splitRatio(wrapped), 0.55);
        QVERIFY(!nested.splitHorizontal(wrappedFirst));
        QCOMPARE(nested.splitRatio(wrappedFirst), 0.45);
        QVERIFY(!nested.splitHorizontal(wrappedSecond));
        QCOMPARE(nested.splitRatio(wrappedSecond), 0.65);

        // Rightmost-spine wrapping (newFirst = false): root(V, a, b) wrapped with c on the right.
        SplitTree rightSpine;
        rightSpine.insertAtEnd(QStringLiteral("a"), 0.4);
        rightSpine.insertAtEnd(QStringLiteral("b"), 0.4);
        rightSpine.insertAtPositionAndDepth(QStringLiteral("c"), 2, 0, 0.7, /*newFirst=*/false);
        QCOMPARE(rightSpine.leafOrder(), (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
        const SplitNodeHandle rsRoot = rightSpine.rootHandle();
        const SplitNodeHandle rsLeft = rightSpine.firstChild(rsRoot);
        QVERIFY(!rightSpine.splitHorizontal(rsRoot));
        QCOMPARE(rightSpine.splitRatio(rsRoot), 0.7);
        QCOMPARE(rightSpine.windowId(rightSpine.secondChild(rsRoot)), QStringLiteral("c"));
        QVERIFY(rightSpine.splitHorizontal(rsLeft));
        QCOMPARE(rightSpine.splitRatio(rsLeft), 0.4);
        QCOMPARE(rightSpine.windowId(rightSpine.firstChild(rsLeft)), QStringLiteral("a"));
        QCOMPARE(rightSpine.windowId(rightSpine.secondChild(rsLeft)), QStringLiteral("b"));

        // Edge inputs: negative targetDepth, targetDepth deeper than leaf, out-of-range position, ratio clamping.
        SplitTree edges;
        edges.insertAtEnd(QStringLiteral("b"), 0.6);
        edges.insertAtEnd(QStringLiteral("c"), 0.6);
        // Negative targetDepth clamps to 0 and wraps the root.
        edges.insertAtPositionAndDepth(QStringLiteral("a"), 0, -5, 0.01);
        QCOMPARE(edges.leafOrder(), (QStringList{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
        QCOMPARE(edges.splitRatio(edges.rootHandle()), AutotileDefaults::MinSplitRatio);
        QCOMPARE(edges.windowId(edges.firstChild(edges.rootHandle())), QStringLiteral("a"));

        // targetDepth deeper than leaf splits leaf "a" directly without wrapping root.
        edges.insertAtPositionAndDepth(QStringLiteral("a0"), 0, 10, 0.99);
        QCOMPARE(edges.leafOrder(),
                 (QStringList{QStringLiteral("a0"), QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
        const SplitNodeHandle eLeft = edges.firstChild(edges.rootHandle());
        QCOMPARE(edges.splitRatio(eLeft), AutotileDefaults::MaxSplitRatio);
        QCOMPARE(edges.windowId(edges.firstChild(eLeft)), QStringLiteral("a0"));
        QCOMPARE(edges.windowId(edges.secondChild(eLeft)), QStringLiteral("a"));

        // Out-of-range positions fall back to insertAtEnd with default ratio when initialRatio is 0.0.
        edges.insertAtPositionAndDepth(QStringLiteral("tail1"), -1, 0, 0.0);
        edges.insertAtPositionAndDepth(QStringLiteral("tail2"), 99, 0, 0.0);
        QCOMPARE(edges.leafOrder(),
                 (QStringList{QStringLiteral("a0"), QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"),
                              QStringLiteral("tail1"), QStringLiteral("tail2")}));
        const SplitNodeHandle tailParent = edges.parent(edges.leafHandleForWindow(QStringLiteral("tail2")));
        QCOMPARE(edges.splitRatio(tailParent), AutotileDefaults::DefaultSplitRatio);
    }

    void zeroSteadyStateOperatorNewAllocations()
    {
#if !PT_ASAN_ACTIVE
        // Verify that operator new interposition observes allocations inside libPhosphorTiles.
        {
            std::size_t baselineAllocs = 0;
            {
                ScopedAllocCounter baseline;
                SplitTree probe;
                probe.reserveNodes(64);
                QVERIFY(probe.isEmpty());
                baselineAllocs = baseline.count();
            }
            QVERIFY(baselineAllocs > 0);
        }
#endif

        constexpr int kCount = 16;
        QStringList ids;
        ids.reserve(kCount);
        for (int i = 0; i < kCount; ++i) {
            ids.append(QStringLiteral("steady-win-%1").arg(i));
        }
        std::array<const QString*, kCount> idPtrs{};
        for (int i = 0; i < kCount; ++i) {
            idPtrs[static_cast<size_t>(i)] = &ids[i];
        }

        SplitTree tree;
        tree.reserveNodes(kCount);
        tree.insertAtEnd(ids[0], 0.52);
        for (int idx = 1; idx < kCount;) {
            const int leavesAtLevel = idx;
            for (int leaf = 0; leaf < leavesAtLevel && idx < kCount; ++leaf) {
                tree.insertAtPosition(ids[idx], leaf * 2, 0.52);
                ++idx;
            }
        }

        const QString leftLeafId = tree.leafOrder().constFirst();
        const FlatSplitTree flat = FlatSplitTree::fromTree(tree);
        const QVector<QRect> baseZones = applyFlatGeometry(flat, QRect(0, 0, 1920, 1080), 8);
        const QVector<QSize> minSizes(kCount, QSize(100, 80));
        const int32_t splitIdx = flat.splitOwningEdge(leftLeafId, SplitTree::Edge::Right);
        QVERIFY(splitIdx >= 0);
        QVector<SplitRatioOverride> overrides = {{splitIdx, 0.55}};

        alignas(std::max_align_t) std::array<std::byte, 4096> geomBuf;
        std::pmr::monotonic_buffer_resource geomArena(geomBuf.data(), geomBuf.size());
        std::pmr::vector<QRect> pmrZones(&geomArena);
        pmrZones.reserve(kCount);

        // Steady-state SplitTree and FlatSplitTree hot operations invoke zero C++ operator new calls.
        SplitNodeHandle leafH;
        SplitNodeHandle edgeH;
        bool resizedOk = false;
        bool swappedOk = false;
        bool rebuiltOk = false;
        std::size_t steadyAllocs = 0;
        {
            ScopedAllocCounter counter;

            tree.applyGeometryInto(QRect(0, 0, 1920, 1080), 8, pmrZones);
            leafH = tree.leafHandleForWindow(ids[kCount - 1]);
            edgeH = tree.splitHandleOwningEdge(leftLeafId, SplitTree::Edge::Right);
            resizedOk = tree.resizeSplitHandle(edgeH, 0.58);
            swappedOk = tree.swapLeaves(ids[0], ids[1]);
            tree.remove(ids[kCount - 1]);
            tree.insertAtEnd(ids[kCount - 1], 0.52);
            tree.remove(leftLeafId);
            tree.insertAtPositionAndDepth(leftLeafId, 0, 0, 0.52);
            rebuiltOk = tree.rebuildFromOrderSpan(std::span<const QString* const>(idPtrs.data(), idPtrs.size()), 0.5);

            const QRect bbox = flat.subtreeBoundingRect(splitIdx, baseZones);
            const qreal clamped = clampSplitRatioToMinSizes(flat, splitIdx, bbox, 8, 0.45, minSizes);
            overrides[0].ratio = clamped;
            applyFlatGeometryInto(flat, QRect(0, 0, 1920, 1080), 8, pmrZones, overrides);

            steadyAllocs = counter.count();
        }
        QVERIFY(leafH.isValid());
        QVERIFY(edgeH.isValid());
        QVERIFY(resizedOk);
        QVERIFY(swappedOk);
        QVERIFY(rebuiltOk);
        QCOMPARE(static_cast<int>(pmrZones.size()), kCount);
#if !PT_ASAN_ACTIVE
        QCOMPARE(steadyAllocs, std::size_t{0});
#else
        Q_UNUSED(steadyAllocs);
#endif
    }
};

QTEST_APPLESS_MAIN(TestSplitTreeDod)
#include "test_splittree_dod.moc"
