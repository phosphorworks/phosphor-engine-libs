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
#include <cstdint>
#include <utility>

using namespace PhosphorTiles;

namespace {

constexpr int kWindowCount = 32;
constexpr int kInnerGap = 8;
const QRect kScreenArea(0, 0, 3840, 2160);

QStringList makeWindowIds(int count)
{
    QStringList ids;
    ids.reserve(count);
    for (int i = 0; i < count; ++i) {
        ids.append(QStringLiteral("window-instance-id-%1").arg(i, 3, 10, QLatin1Char('0')));
    }
    return ids;
}

void seedBalancedSplitTree(SplitTree& tree, const QStringList& ids)
{
    if (ids.isEmpty()) {
        return;
    }
    tree.insertAtEnd(ids[0]);
    int idx = 1;
    // Build a balanced BSP tree level-by-level by splitting leaves 0, 2, 4, ...
    // so depth stays at log2(N).
    while (idx < ids.size()) {
        const int leavesAtLevel = idx;
        for (int leaf = 0; leaf < leavesAtLevel && idx < ids.size(); ++leaf) {
            tree.insertAtPosition(ids[idx], leaf * 2, 0.52);
            ++idx;
        }
    }
}

} // namespace

class TestPhosphorTilesBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void splitTreeApplyGeometry()
    {
        const QStringList ids = makeWindowIds(kWindowCount);
        SplitTree tree;
        seedBalancedSplitTree(tree, ids);
        QCOMPARE(tree.leafCount(), kWindowCount);

        QVector<QRect> zones;
        QBENCHMARK {
            zones = tree.applyGeometry(kScreenArea, kInnerGap);
        }
        QCOMPARE(zones.size(), kWindowCount);
    }

    void splitTreeLookupAndEdge()
    {
        const QStringList ids = makeWindowIds(kWindowCount);
        SplitTree tree;
        seedBalancedSplitTree(tree, ids);
        QCOMPARE(tree.leafCount(), kWindowCount);

        const SplitTree& constTree = std::as_const(tree);
        int hits = 0;
        QBENCHMARK {
            int iterHits = 0;
            for (const QString& id : ids) {
                if (constTree.leafForWindow(id) != nullptr) {
                    ++iterHits;
                }
                if (constTree.splitOwningEdge(id, SplitTree::Edge::Left) != nullptr) {
                    ++iterHits;
                }
                if (constTree.splitOwningEdge(id, SplitTree::Edge::Right) != nullptr) {
                    ++iterHits;
                }
                if (constTree.splitOwningEdge(id, SplitTree::Edge::Top) != nullptr) {
                    ++iterHits;
                }
                if (constTree.splitOwningEdge(id, SplitTree::Edge::Bottom) != nullptr) {
                    ++iterHits;
                }
            }
            hits = iterHits;
        }
        QVERIFY(hits > 0);
    }

    void splitTreeHandleLookupAndEdge()
    {
        const QStringList ids = makeWindowIds(kWindowCount);
        SplitTree tree;
        seedBalancedSplitTree(tree, ids);
        QCOMPARE(tree.leafCount(), kWindowCount);

        int hits = 0;
        QBENCHMARK {
            int iterHits = 0;
            for (const QString& id : ids) {
                if (tree.leafHandleForWindow(id).isValid()) {
                    ++iterHits;
                }
                if (tree.splitHandleOwningEdge(id, SplitTree::Edge::Left).isValid()) {
                    ++iterHits;
                }
                if (tree.splitHandleOwningEdge(id, SplitTree::Edge::Right).isValid()) {
                    ++iterHits;
                }
                if (tree.splitHandleOwningEdge(id, SplitTree::Edge::Top).isValid()) {
                    ++iterHits;
                }
                if (tree.splitHandleOwningEdge(id, SplitTree::Edge::Bottom).isValid()) {
                    ++iterHits;
                }
            }
            hits = iterHits;
        }
        QVERIFY(hits > 0);
    }

    void splitTreeChurnAndRebuild()
    {
        const QStringList ids = makeWindowIds(kWindowCount);
        QStringList reversed = ids;
        std::reverse(reversed.begin(), reversed.end());

        SplitTree tree;
        seedBalancedSplitTree(tree, ids);

        QBENCHMARK {
            for (int i = 0; i < kWindowCount / 2; ++i) {
                tree.remove(ids[i]);
            }
            for (int i = 0; i < kWindowCount / 2; ++i) {
                tree.insertAtEnd(ids[i], 0.55);
            }
            tree.rebuildFromOrder(reversed, 0.5);
            tree.rebuildFromOrder(ids, 0.5);
        }
        QCOMPARE(tree.leafCount(), kWindowCount);
    }

    void flatSplitTreeInteractiveResize()
    {
        const QStringList ids = makeWindowIds(kWindowCount);
        SplitTree tree;
        seedBalancedSplitTree(tree, ids);
        const FlatSplitTree flat = FlatSplitTree::fromTree(tree);
        QCOMPARE(flat.leafCount(), kWindowCount);

        const QVector<QRect> baseZones = applyFlatGeometry(flat, kScreenArea, kInnerGap);
        QCOMPARE(baseZones.size(), kWindowCount);

        QVector<QSize> minSizes(kWindowCount, QSize(120, 80));
        const int32_t splitIdx = flat.splitOwningEdge(ids[kWindowCount / 2], SplitTree::Edge::Right);
        QVERIFY(splitIdx >= 0);

        QVector<SplitRatioOverride> overrides = {{splitIdx, 0.5}};
        QVector<QRect> zones;
        uint32_t frame = 0;
        QBENCHMARK {
            const qreal desired = 0.35 + (static_cast<qreal>(frame++ & 31U) * 0.01);
            const QRect bbox = flat.subtreeBoundingRect(splitIdx, baseZones);
            const qreal clamped = clampSplitRatioToMinSizes(flat, splitIdx, bbox, kInnerGap, desired, minSizes);
            overrides[0].ratio = clamped;
            zones = applyFlatGeometry(flat, kScreenArea, kInnerGap, overrides);
        }
        QCOMPARE(zones.size(), kWindowCount);
    }

    void tilingStateHotQueries()
    {
        const QStringList ids = makeWindowIds(kWindowCount);
        TilingState state(QStringLiteral("DP-1"));
        for (const QString& id : ids) {
            QVERIFY(state.addWindow(id));
        }
        for (int i = 0; i < kWindowCount; i += 4) {
            state.setFloating(ids[i], true);
        }
        state.setFocusedWindow(ids[kWindowCount - 1]);

        int accum = 0;
        QBENCHMARK {
            int iterAccum = 0;
            iterAccum += state.tiledWindowCount();
            iterAccum += state.focusedTiledIndex();
            iterAccum += state.floatingHasFocus() ? 1 : 0;
            for (const QString& id : ids) {
                iterAccum += state.windowIndex(id);
                iterAccum += state.tiledWindowIndex(id);
                iterAccum += state.isMaster(id) ? 1 : 0;
                iterAccum += state.isFloating(id) ? 1 : 0;
            }
            accum = iterAccum;
        }
        QVERIFY(accum > 0);
    }

    void tilingStateReorderAndFloatChurn()
    {
        const QStringList ids = makeWindowIds(kWindowCount);
        TilingState state(QStringLiteral("DP-1"));
        for (const QString& id : ids) {
            QVERIFY(state.addWindow(id));
        }
        for (int i = 0; i < kWindowCount; i += 4) {
            state.setFloating(ids[i], true);
        }

        QBENCHMARK {
            state.moveWindow(1, 2);
            state.swapWindows(2, kWindowCount - 1);
            state.rotateWindows(true);
            state.rotateWindows(false);
            state.moveToTiledPosition(ids[kWindowCount - 1], 3);
            state.setFloating(ids[1], true);
            state.setFloating(ids[1], false);
        }
        QCOMPARE(state.windowCount(), kWindowCount);
    }
};

QTEST_APPLESS_MAIN(TestPhosphorTilesBenchmark)
#include "test_phosphortiles_benchmark.moc"
