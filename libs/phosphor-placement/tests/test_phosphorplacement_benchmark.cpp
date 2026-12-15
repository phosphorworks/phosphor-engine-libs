// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorPlacement/SnapStateResolver.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorSnapEngine/SnapState.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QHash>
#include <QLoggingCategory>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <array>
#include <memory>

namespace {

using PhosphorEngine::PlacementStateKey;
using PhosphorPlacement::SnapStateResolver;
using PhosphorPlacement::WindowTrackingService;
using PhosphorSnapEngine::SnapState;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;
using PhosphorZones::Zone;

struct MultiStoreHarness
{
    QTemporaryDir tmpDir;
    std::unique_ptr<PhosphorRules::RuleStore> ruleStore;
    std::unique_ptr<LayoutRegistry> layoutRegistry;

    QString screenA = QStringLiteral("DP-1");
    QString screenB = QStringLiteral("DP-2");
    std::array<std::unique_ptr<SnapState>, 4> stores; // [A/d1, A/d2, B/d1, B/d2]
    QHash<const SnapState*, PlacementStateKey> storeKeys;
    QHash<QString, SnapState*> primaryStore;
    std::unique_ptr<WindowTrackingService> wts;

    Layout* layoutA = nullptr;
    Layout* layoutB = nullptr;
    QStringList zoneIdsA;
    QStringList zoneIdsB;
    QStringList windowIds;

    MultiStoreHarness()
    {
        ruleStore = std::make_unique<PhosphorRules::RuleStore>(tmpDir.filePath(QStringLiteral("rules.json")));
        layoutRegistry = std::make_unique<LayoutRegistry>(ruleStore.get(), QStringLiteral("pp-bench-layouts"));

        auto makeLayout = [](const QString& name, QStringList& outIds) {
            auto* layout = new Layout(name);
            for (int i = 0; i < 8; ++i) {
                auto* z = new Zone(layout);
                z->setZoneNumber(i + 1);
                z->setRelativeGeometry(QRectF(0.125 * i, 0.0, 0.125, 1.0));
                layout->addZone(z);
                outIds.append(z->id().toString());
            }
            return layout;
        };

        layoutA = makeLayout(QStringLiteral("LayoutA"), zoneIdsA);
        layoutB = makeLayout(QStringLiteral("LayoutB"), zoneIdsB);
        layoutRegistry->addLayout(layoutA);
        layoutRegistry->addLayout(layoutB);
        layoutRegistry->setActiveLayout(layoutA);

        stores[0] = std::make_unique<SnapState>(screenA);
        stores[1] = std::make_unique<SnapState>(screenA);
        stores[2] = std::make_unique<SnapState>(screenB);
        stores[3] = std::make_unique<SnapState>(screenB);
        storeKeys.insert(stores[0].get(), PlacementStateKey{screenA, 1, QString()});
        storeKeys.insert(stores[1].get(), PlacementStateKey{screenA, 2, QString()});
        storeKeys.insert(stores[2].get(), PlacementStateKey{screenB, 1, QString()});
        storeKeys.insert(stores[3].get(), PlacementStateKey{screenB, 2, QString()});

        wts = std::make_unique<WindowTrackingService>(layoutRegistry.get(), nullptr, nullptr);

        SnapStateResolver resolver;
        resolver.forWindow = [this](const QString& wId) -> SnapState* {
            return primaryStore.value(wId, stores[0].get());
        };
        resolver.holdsWindow = [this](const QString& wId, const SnapState* st) -> bool {
            return primaryStore.value(wId, stores[0].get()) == st;
        };
        resolver.forWindowOnScreen = [this](const QString& wId, const QString& sId, int desktop) -> SnapState* {
            const int screenIdx = (sId == screenB) ? 1 : 0;
            const int deskIdx = (desktop == 2) ? 1 : 0;
            SnapState* target = stores[static_cast<size_t>(screenIdx * 2 + deskIdx)].get();
            primaryStore.insert(wId, target);
            return target;
        };
        resolver.forScreen = [this](const QString& sId) -> SnapState* {
            return (sId == screenB) ? stores[2].get() : stores[0].get();
        };
        resolver.globals = [this]() -> SnapState* {
            return stores[0].get();
        };
        resolver.allStates = [this]() -> QList<SnapState*> {
            return {stores[0].get(), stores[1].get(), stores[2].get(), stores[3].get()};
        };
        resolver.keyFor = [this](const SnapState* st) -> std::optional<PlacementStateKey> {
            const auto it = storeKeys.constFind(st);
            if (it == storeKeys.constEnd()) {
                return std::nullopt;
            }
            return it.value();
        };
        wts->setSnapStateResolver(std::move(resolver));

        windowIds.reserve(64);
        for (int i = 0; i < 64; ++i) {
            const QString wId = QStringLiteral("org.example.app%1|win-%2").arg(i % 8).arg(i);
            windowIds.append(wId);
            const QString& screen = (i < 32) ? screenA : screenB;
            const int desktop = ((i / 16) % 2) + 1;
            // Leave zone 7 empty on layoutA/desktop 1 so findEmptyZoneInLayout always finds one.
            const int zoneIdx = (screen == screenA && desktop == 1) ? (i % 7) : (i % 8);
            const QString& zId = (screen == screenA) ? zoneIdsA[zoneIdx] : zoneIdsB[zoneIdx];
            wts->assignWindowToZone(wId, zId, screen, desktop);
        }
    }
};

} // namespace

class TestPhosphorPlacementBenchmark : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("org.phosphor.*=false"));
    }

    void assignWindowToZone64Windows()
    {
        MultiStoreHarness h;
        int phase = 0;
        qint64 sink = 0;
        QBENCHMARK {
            ++phase;
            qint64 acc = 0;
            for (int i = 0; i < 64; ++i) {
                const QString& screen = (i < 32) ? h.screenA : h.screenB;
                const int desktop = ((i / 16) % 2) + 1;
                const int zoneIdx = (i + phase) % 7;
                const QString& zId = (screen == h.screenA) ? h.zoneIdsA[zoneIdx] : h.zoneIdsB[zoneIdx];
                h.wts->assignWindowToZone(h.windowIds[i], zId, screen, desktop);
                ++acc;
            }
            sink = acc;
        }
        QVERIFY(sink > 0);
    }

    void buildOccupiedZoneSetSteady64Windows()
    {
        MultiStoreHarness h;
        qint64 sink = 0;
        QBENCHMARK {
            const QSet<QUuid> occ = h.wts->buildOccupiedZoneSet(h.screenA, 1);
            sink = occ.size();
        }
        QCOMPARE(sink, qint64(7));
    }

    void assignThenBuildOccupiedZoneSet64Windows()
    {
        MultiStoreHarness h;
        int phase = 0;
        qint64 sink = 0;
        QBENCHMARK {
            ++phase;
            h.wts->assignWindowToZone(h.windowIds[0], h.zoneIdsA[phase % 7], h.screenA, 1);
            const QSet<QUuid> occ = h.wts->buildOccupiedZoneSet(h.screenA, 1);
            sink = occ.size();
        }
        QVERIFY(sink >= 6);
    }

    void findEmptyZoneInLayout64Windows()
    {
        MultiStoreHarness h;
        int phase = 0;
        qint64 sink = 0;
        QBENCHMARK {
            ++phase;
            h.wts->assignWindowToZone(h.windowIds[0], h.zoneIdsA[phase % 7], h.screenA, 1);
            const QString empty = h.wts->findEmptyZoneInLayout(h.layoutA, h.screenA, 1);
            sink = empty.size();
        }
        QVERIFY(sink > 0);
    }

    void windowsInZoneAndSnappedQueries()
    {
        MultiStoreHarness h;
        qint64 sink = 0;
        QBENCHMARK {
            qint64 acc = 0;
            for (const QString& zId : h.zoneIdsA) {
                acc += h.wts->windowsInZone(zId).size();
            }
            acc += h.wts->snappedWindows().size();
            sink = acc;
        }
        QVERIFY(sink > 0);
    }

    void occupiesZoneAndManagedFrameQueries()
    {
        MultiStoreHarness h;
        const QRect probeFrame(100, 100, 400, 300);
        qint64 sink = 0;
        QBENCHMARK {
            qint64 acc = 0;
            for (const QString& wId : h.windowIds) {
                acc += h.wts->occupiesZoneInView(wId) ? 1 : 0;
                acc += h.wts->isManagedFrame(wId, probeFrame) ? 1 : 0;
            }
            sink = acc;
        }
        QVERIFY(sink > 0);
    }

    void populateResnapBufferEmptySuspensions()
    {
        MultiStoreHarness h;
        int phase = 0;
        qint64 sink = 0;
        QBENCHMARK {
            ++phase;
            h.wts->assignWindowToZone(h.windowIds[0], h.zoneIdsA[phase % 7], h.screenA, 1);
            h.wts->populateResnapBufferForAllScreens();
            sink = h.wts->takeResnapBuffer().size();
        }
        QVERIFY(sink > 0);
    }

    void populateResnapBufferWithSuspensions()
    {
        MultiStoreHarness h;
        for (int i = 0; i < 8; ++i) {
            h.wts->unsnapForFloat(h.windowIds[i]);
            h.stores[0]->setFloating(h.windowIds[i], true);
            h.wts->markSuspensionFloat(h.windowIds[i]);
        }
        int phase = 0;
        qint64 sink = 0;
        QBENCHMARK {
            ++phase;
            h.wts->assignWindowToZone(h.windowIds[8], h.zoneIdsA[phase % 7], h.screenA, 1);
            h.wts->populateResnapBufferForAllScreens();
            sink = h.wts->takeResnapBuffer().size();
        }
        QVERIFY(sink > 0);
    }
};

QTEST_GUILESS_MAIN(TestPhosphorPlacementBenchmark)
#include "test_phosphorplacement_benchmark.moc"
