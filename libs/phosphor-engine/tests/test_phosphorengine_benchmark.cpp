// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowPlacement.h>
#include <PhosphorEngine/WindowPlacementStore.h>
#include <PhosphorEngine/WindowRegistry.h>

#include <QLoggingCategory>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QTest>
#include <QVector>

#include <utility>

using namespace PhosphorEngine;

namespace {

constexpr int kWindowCount = 64;
constexpr int kAppCount = 30;
constexpr int kRecordsPerApp = 8;

WindowMetadata makeWindowMetadata(int i)
{
    WindowMetadata m;
    m.appId = QStringLiteral("org.example.app%1").arg(i % 12);
    m.desktopFile = m.appId + QStringLiteral(".desktop");
    m.title = QStringLiteral("Document %1").arg(i);
    m.pid = 1000 + i;
    m.virtualDesktop = (i % 4) + 1;
    if ((i % 7) == 0) {
        m.virtualDesktops = {1, 2, 3};
    }
    m.activity = QStringLiteral("act-%1").arg(i % 2);
    m.isMinimized = ((i % 5) == 0);
    m.isMaximized = ((i % 9) == 0);
    m.isAxisMaximized = ((i % 11) == 0);
    m.isFullscreen = ((i % 13) == 0);
    m.isSticky = ((i % 10) == 0);
    m.isFocused = (i == 0);
    m.isResizable = true;
    m.isMovable = true;
    m.isMaximizable = true;
    m.width = 1280;
    m.height = 720;
    return m;
}

WindowPlacement makePlacement(int appIdx, int recIdx)
{
    WindowPlacement p;
    p.appId = QStringLiteral("org.example.app%1").arg(appIdx);
    p.windowId = QStringLiteral("%1|uuid-%2-%3").arg(p.appId).arg(appIdx).arg(recIdx);
    p.screenId = QStringLiteral("DP-%1").arg((appIdx % 3) + 1);
    p.virtualDesktop = (recIdx % 4) + 1;
    p.activity = QStringLiteral("act-0");

    EngineSlot snap;
    snap.state =
        (recIdx % 3 == 0) ? QString(WindowPlacement::stateFloating()) : QString(WindowPlacement::stateSnapped());
    if (snap.state == WindowPlacement::stateSnapped()) {
        snap.zoneIds = {QStringLiteral("zone-%1").arg(recIdx % 6)};
    }
    p.engines.insert(QStringLiteral("snap"), snap);

    if ((recIdx % 2) == 0) {
        EngineSlot tile;
        tile.state =
            (recIdx % 4 == 0) ? QString(WindowPlacement::stateFloating()) : QString(WindowPlacement::stateTiled());
        tile.order = recIdx;
        p.engines.insert(QStringLiteral("autotile"), tile);
    }

    p.freeGeometryByScreen.insert(p.screenId, QRect(100 + recIdx * 10, 100 + appIdx * 5, 960, 640));
    return p;
}

} // namespace

class TestPhosphorEngineBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.engine.*=false"));
    }

    void windowRegistryHotQueries()
    {
        WindowRegistry reg;
        QVector<QString> instanceIds;
        QVector<QString> compositeIds;
        instanceIds.reserve(kWindowCount);
        compositeIds.reserve(kWindowCount);

        for (int i = 0; i < kWindowCount; ++i) {
            const QString inst = QStringLiteral("inst-%1").arg(i);
            const WindowMetadata meta = makeWindowMetadata(i);
            const QString comp = meta.appId + QLatin1Char('|') + inst;
            instanceIds.append(inst);
            compositeIds.append(comp);
            reg.canonicalizeWindowId(comp);
            reg.upsert(inst, meta);
        }

        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < kWindowCount; ++i) {
                if (reg.minimizedState(compositeIds[i]).value_or(false)) {
                    ++sink;
                }
                if (reg.fillsOutputState(compositeIds[i]).value_or(false)) {
                    ++sink;
                }
                if (const auto ctx = reg.desktopContext(compositeIds[i])) {
                    sink += ctx->virtualDesktop;
                }
                if (const auto wctx = reg.windowContext(instanceIds[i])) {
                    sink += wctx->virtualDesktop;
                }
                sink += reg.appIdFor(instanceIds[i]).size();
                sink += reg.canonicalizeForLookup(compositeIds[i]).size();
                if (reg.contains(instanceIds[i])) {
                    ++sink;
                }
            }
        }
        QVERIFY(sink > 0);
    }

    void windowRegistryUpsertAndAppLookup()
    {
        WindowRegistry reg;
        QVector<QString> instanceIds;
        QVector<WindowMetadata> metas;
        instanceIds.reserve(kWindowCount);
        metas.reserve(kWindowCount);

        for (int i = 0; i < kWindowCount; ++i) {
            const QString inst = QStringLiteral("inst-%1").arg(i);
            const WindowMetadata meta = makeWindowMetadata(i);
            instanceIds.append(inst);
            metas.append(meta);
            reg.upsert(inst, meta);
        }

        int sink = 0;
        bool flip = false;
        QBENCHMARK {
            flip = !flip;
            for (int i = 0; i < kWindowCount; i += 4) {
                metas[i].isMinimized = flip;
                reg.upsert(instanceIds[i], metas[i]);
            }
            for (int app = 0; app < 12; ++app) {
                sink += reg.instancesWithAppId(QStringLiteral("org.example.app%1").arg(app)).size();
            }
        }
        QVERIFY(sink > 0);
    }

    void placementStoreSameInstanceQueries()
    {
        WindowPlacementStore store;
        QVector<QString> windowIds;
        QVector<QString> appIds;
        windowIds.reserve(kAppCount * kRecordsPerApp);
        appIds.reserve(kAppCount * kRecordsPerApp);

        for (int a = 0; a < kAppCount; ++a) {
            for (int r = 0; r < kRecordsPerApp; ++r) {
                WindowPlacement p = makePlacement(a, r);
                windowIds.append(p.windowId);
                appIds.append(p.appId);
                store.record(std::move(p));
            }
        }

        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 32; ++i) {
                const int idx = (i * 7) % windowIds.size();
                if (const auto p = store.peekExact(windowIds[idx])) {
                    sink += p->virtualDesktop;
                }
                if (const auto p = store.peek(windowIds[idx], appIds[idx])) {
                    sink += static_cast<int>(p->sequence & 0xFF);
                }
                if (store.contains(windowIds[idx], QString())) {
                    ++sink;
                }
            }
            sink += store.size();
        }
        QVERIFY(sink > 0);
    }

    void placementStoreRecordMergeAndFreeGeo()
    {
        WindowPlacementStore store;
        QVector<WindowPlacement> templates;
        templates.reserve(kAppCount * kRecordsPerApp);

        for (int a = 0; a < kAppCount; ++a) {
            for (int r = 0; r < kRecordsPerApp; ++r) {
                WindowPlacement p = makePlacement(a, r);
                templates.append(p);
                store.record(std::move(p));
            }
        }

        int mutatedHits = 0;
        int identicalHits = 0;
        int offset = 0;
        QBENCHMARK {
            offset = (offset + 1) & 15;
            for (int i = 0; i < 32; ++i) {
                const int idx = (i * 7) % templates.size();
                WindowPlacement update = templates[idx];
                update.freeGeometryByScreen.insert(update.screenId, QRect(200 + offset, 200, 900, 600));
                if (store.record(update)) {
                    ++mutatedHits;
                }
                // Content-identical re-capture.
                if (!store.record(update)) {
                    ++identicalHits;
                }
            }
        }
        QVERIFY(mutatedHits > 0);
        QVERIFY(identicalHits > 0);
    }

    void placementStoreOpenClaimAndReclaim()
    {
        WindowPlacementStore store;
        QVector<QString> appIds;
        appIds.reserve(kAppCount);

        for (int a = 0; a < kAppCount; ++a) {
            appIds.append(QStringLiteral("org.example.app%1").arg(a));
            for (int r = 0; r < kRecordsPerApp; ++r) {
                store.record(makePlacement(a, r));
            }
        }

        int sink = 0;
        QBENCHMARK {
            for (int a = 0; a < 16; ++a) {
                const QString freshId = QStringLiteral("%1|fresh-%2").arg(appIds[a]).arg(a);
                if (const auto claimed = store.claimForOpen(freshId, appIds[a])) {
                    sink += claimed->virtualDesktop;
                }
                if (const auto peeked = store.peekForReclaim(freshId, appIds[a])) {
                    sink += peeked->virtualDesktop;
                }
                store.releaseOpenClaim(freshId);
            }
        }
        QVERIFY(sink > 0);
    }
};

QTEST_APPLESS_MAIN(TestPhosphorEngineBenchmark)
#include "test_phosphorengine_benchmark.moc"
