// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorAnimation/PhosphorProfileRegistry.h>
#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionSlots.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/DaemonGeometryResolver.h>
#include <PhosphorEngineRuntime/DropProxy.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/LayoutPreviewSerialize.h>
#include <PhosphorEngineRuntime/OverlayHelpers.h>
#include <PhosphorEngineRuntime/OverlayQmlPropertyNames.h>
#include <PhosphorEngineRuntime/OverlayService.h>
#include <PhosphorEngineRuntime/PerScreenResolver.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/StripCardSerialize.h>
#include <PhosphorEngineRuntime/StripSelectorHitTest.h>
#include <PhosphorEngineRuntime/UnifiedLayoutList.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorLayoutApi/LayoutPreview.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/MatchExpression.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScrollEngine/ScrollEngineTypes.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneDetector.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QQuickItem>
#include <QRectF>
#include <QScreen>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

using namespace PhosphorEngineRuntime;

namespace {

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }

    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow*,
                                                            const PhosphorLayer::TransportAttachArgs&) override
    {
        return nullptr;
    }

    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback) override
    {
        return 0;
    }

    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

PhosphorZones::Layout* makeLayout(const QString& name, int zoneCount, QObject* parent)
{
    auto* layout = new PhosphorZones::Layout(name, parent);
    const qreal w = 1.0 / static_cast<qreal>(zoneCount);
    for (int i = 0; i < zoneCount; ++i) {
        auto* z = new PhosphorZones::Zone(layout);
        z->setZoneNumber(i + 1);
        z->setName(QStringLiteral("Zone %1").arg(i + 1));
        z->setRelativeGeometry(QRectF(i * w, 0.0, w, 1.0));
        layout->addZone(z);
    }
    return layout;
}

QVector<PhosphorLayout::LayoutPreview> makeSamplePreviews()
{
    QVector<PhosphorLayout::LayoutPreview> previews;
    previews.reserve(12);
    for (int i = 0; i < 12; ++i) {
        PhosphorLayout::LayoutPreview p;
        p.id = QUuid::createUuid().toString();
        p.displayName = QStringLiteral("Layout %1").arg(i + 1);
        p.description = QStringLiteral("Sample layout description %1").arg(i + 1);
        p.zoneCount = 4 + (i % 3);
        p.isSystem = (i < 6);
        p.recommended = (i % 2 == 0);
        p.autoAssign = (i % 3 == 0);
        p.aspectRatioClass = PhosphorLayout::AspectRatioClass::Standard;
        p.referenceAspectRatio = 16.0 / 9.0;
        p.sectionKey = QStringLiteral("standard");
        p.sectionLabel = QStringLiteral("Standard (16:9)");
        p.sectionOrder = 1;
        const qreal w = 1.0 / static_cast<qreal>(p.zoneCount);
        for (int z = 0; z < p.zoneCount; ++z) {
            p.zones.append(QRectF(z * w, 0.0, w, 1.0));
            p.zoneNumbers.append(z + 1);
        }
        if (i >= 8) {
            PhosphorLayout::AlgorithmMetadata meta;
            meta.supportsMasterCount = true;
            meta.supportsSplitRatio = true;
            meta.supportsMemory = true;
            meta.reflowsOnResize = true;
            p.algorithm = meta;
            p.masterCount = 1;
        }
        previews.append(std::move(p));
    }
    return previews;
}

PhosphorScrollEngine::ScrollStripSnapshot makeSampleStripSnapshot()
{
    PhosphorScrollEngine::ScrollStripSnapshot snap;
    snap.activeColumnIndex = 2;
    snap.columns.reserve(8);
    for (int c = 0; c < 8; ++c) {
        PhosphorScrollEngine::ScrollStripSnapshotColumn col;
        col.tabbed = (c % 3 == 0);
        col.widthFraction = 0.25 + 0.1 * (c % 4);
        const int tileCount = 1 + (c % 3);
        col.tiles.reserve(tileCount);
        for (int t = 0; t < tileCount; ++t) {
            PhosphorScrollEngine::ScrollStripSnapshotTile tile;
            tile.windowId = QStringLiteral("win-%1-%2").arg(c).arg(t);
            tile.relRect = QRectF(0.0, static_cast<qreal>(t) / tileCount, 1.0, 1.0 / tileCount);
            tile.activeTab = (t == 0);
            col.tiles.append(std::move(tile));
        }
        snap.columns.append(std::move(col));
    }
    return snap;
}

QString makeDropProxyJson(int cellCount)
{
    QJsonArray cells;
    const int cellW = 30;
    for (int i = 0; i < cellCount; ++i) {
        QJsonObject cell;
        cell[QStringLiteral("id")] = QUuid::createUuid().toString();
        cell[QStringLiteral("rect")] = QJsonArray{i * cellW, 0, cellW, 40};
        cells.append(cell);
    }
    QJsonObject root;
    root[QStringLiteral("rect")] = QJsonArray{0, 0, cellCount * cellW, 40};
    root[QStringLiteral("cells")] = cells;
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

QVariantList makeOverlayZonesList(int count)
{
    QVariantList list;
    list.reserve(count);
    for (int i = 0; i < count; ++i) {
        QVariantMap z;
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Id),
                 QStringLiteral("{00000000-0000-0000-0000-00000000000%1}").arg(i + 1));
        z.insert(QString(PhosphorZones::ZoneJsonKeys::X), static_cast<qreal>(i * 320));
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Y), 0.0);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Width), 320.0);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::Height), 1080.0);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::ZoneNumber), i + 1);
        z.insert(QString(PhosphorZones::ZoneJsonKeys::IsHighlighted), i == 0);
        list.append(z);
    }
    return list;
}

} // namespace

class EngineRuntimeBenchmarkTest : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_tempDir;
    std::unique_ptr<PhosphorConfig::IBackend> m_backend;
    std::unique_ptr<PhosphorRules::RuleStore> m_ruleStore;
    std::unique_ptr<Settings> m_settings;
    std::unique_ptr<PhosphorZones::LayoutRegistry> m_layoutRegistry;
    std::unique_ptr<PhosphorScreens::ScreenManager> m_screenManager;
    std::unique_ptr<PhosphorZones::ZoneDetector> m_zoneDetector;
    std::unique_ptr<PhosphorEngine::WindowRegistry> m_windowRegistry;
    std::unique_ptr<WindowTracker> m_windowTracker;
    std::unique_ptr<PhosphorAnimation::PhosphorProfileRegistry> m_profileRegistry;
    std::unique_ptr<OverlayService> m_overlayService;
    PhosphorZones::Layout* m_layout = nullptr;

private Q_SLOTS:
    void initTestCase()
    {
        QLoggingCategory::setFilterRules(QStringLiteral("*.debug=false"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());

        m_tempDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_tempDir->isValid());

        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-dod-test"));
        for (const char* var : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString dir = m_tempDir->filePath(QString::fromLatin1(var));
            QVERIFY(QDir().mkpath(dir));
            qputenv(var, QFile::encodeName(dir));
        }

        m_backend = createDefaultConfigBackend();
        m_ruleStore = std::make_unique<PhosphorRules::RuleStore>(m_tempDir->path() + QStringLiteral("/rules.json"));
        m_settings = std::make_unique<Settings>(m_backend.get(), nullptr, m_ruleStore.get(), nullptr);

        m_settings->setPerScreenZoneSelectorSetting(QStringLiteral("Dell:U2722D:115107"), QStringLiteral("Position"),
                                                    1);
        m_settings->setPerScreenZoneSelectorSetting(QStringLiteral("Dell:U2722D:115107"),
                                                    QStringLiteral("TriggerDistance"), 90);
        m_settings->setPerScreenAutotileSetting(QStringLiteral("Dell:U2722D:115107"), QStringLiteral("Algorithm"),
                                                QStringLiteral("bsp"));
        m_settings->setPerScreenAutotileSetting(QStringLiteral("Dell:U2722D:115107"), QStringLiteral("InnerGap"), 10);

        m_layoutRegistry =
            std::make_unique<PhosphorZones::LayoutRegistry>(m_ruleStore.get(), QStringLiteral("bench-layouts"));
        for (int i = 0; i < 16; ++i) {
            auto* l = makeLayout(QStringLiteral("Bench Layout %1").arg(i + 1), 6, m_layoutRegistry.get());
            m_layoutRegistry->addLayout(l);
            if (i == 0) {
                m_layout = l;
                m_layoutRegistry->setActiveLayout(l);
            }
        }

        m_screenManager = std::make_unique<PhosphorScreens::ScreenManager>();
        m_zoneDetector = std::make_unique<PhosphorZones::ZoneDetector>();
        m_windowRegistry = std::make_unique<PhosphorEngine::WindowRegistry>();

        // Seed 12 rules for WindowTracker rule-predicate benchmarking.
        QList<PhosphorRules::Rule> rules;
        rules.reserve(12);
        for (int i = 0; i < 12; ++i) {
            PhosphorRules::Rule r;
            r.id = QUuid::createUuid();
            r.name = QStringLiteral("Rule %1").arg(i + 1);
            r.enabled = true;
            r.priority = 100 - i;
            r.match =
                PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId, PhosphorRules::Operator::Equals,
                                                         QStringLiteral("org.example.app%1").arg(i));
            PhosphorRules::RuleAction act;
            act.type = QString(PhosphorEngineRules::ActionType::Float);
            r.actions.append(act);
            rules.append(std::move(r));
        }
        m_ruleStore->setAllRules(rules);

        m_windowTracker = std::make_unique<WindowTracker>(m_layoutRegistry.get(), m_zoneDetector.get(),
                                                          m_screenManager.get(), m_settings.get(), nullptr, nullptr);
        m_windowTracker->setRuleStore(m_ruleStore.get());
        m_windowTracker->setWindowRegistry(m_windowRegistry.get());

        PhosphorEngine::WindowMetadata meta;
        meta.appId = QStringLiteral("org.example.app99");
        meta.title = QStringLiteral("Benchmark Window");
        meta.virtualDesktop = 1;
        meta.width = 1200;
        meta.height = 800;
        m_windowRegistry->upsert(QStringLiteral("win-bench-1"), meta);

        m_profileRegistry = std::make_unique<PhosphorAnimation::PhosphorProfileRegistry>();
        m_overlayService = std::make_unique<OverlayService>(m_screenManager.get(), nullptr, m_profileRegistry.get(),
                                                            std::make_unique<StubLayerShellTransport>(), nullptr);
        m_overlayService->setSettings(m_settings.get());
        m_overlayService->setLayoutManager(m_layoutRegistry.get());
    }

    void perScreenSettingsAndPathResolver()
    {
        const QString knownScreen = QStringLiteral("Dell:U2722D:115107");
        const QString plainScreen = QStringLiteral("LG:27GN950:999999");
        const QString groupOk = QStringLiteral("AutotileScreen:Dell:U2722D:115107");
        const QString groupBad = QStringLiteral("ZoneSelector:");
        const QString groupOther = QStringLiteral("General");
        const QString prefix = QStringLiteral("AutotileScreen");
        const QString category = QStringLiteral("Autotile");
        PerScreenPathResolver resolver;

        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 500; ++i) {
                const ZoneSelectorConfig cfg1 = m_settings->resolvedZoneSelectorConfig(knownScreen);
                const ZoneSelectorConfig cfg2 = m_settings->resolvedZoneSelectorConfig(plainScreen);
                const ZoneSelectorConfig cfg3 = m_settings->resolvedScrollingZoneSelectorConfig(plainScreen);
                const QVariantMap gaps1 = m_settings->perScreenGapOverrides(plainScreen);
                const QVariantMap gaps2 = m_settings->perScreenGapOverrides(knownScreen);
                sink +=
                    cfg1.triggerDistance + cfg2.triggerDistance + cfg3.triggerDistance + gaps1.size() + gaps2.size();
                sink += PerScreenPathResolver::isPerScreenPrefix(groupOk) ? 1 : 0;
                sink += PerScreenPathResolver::isMalformedPerScreen(groupBad) ? 1 : 0;
                sink += PerScreenPathResolver::isPerScreenPrefix(groupOther) ? 1 : 0;
                sink += PerScreenPathResolver::prefixToCategory(prefix).size();
                sink += PerScreenPathResolver::categoryToPrefix(category).size();
                const auto path = resolver.toJsonPath(groupOk);
                sink += path ? path->size() : 0;
            }
        }
        QVERIFY(sink > 0);
    }

    void geometryCascadeAndDaemonResolver()
    {
        const QString plainScreen = QStringLiteral("LG:27GN950:999999");
        QScreen* screen = QGuiApplication::primaryScreen();
        QVERIFY(screen != nullptr);

        DaemonGeometryResolver resolver(
            m_settings.get(), m_layoutRegistry.get(),
            [](const QString&) {
                return 1;
            },
            []() {
                return QString();
            });

        const auto zones = m_layout->zones();
        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 500; ++i) {
                for (PhosphorZones::Zone* z : zones) {
                    const QRect r =
                        GeometryUtils::getZoneGeometryForScreen(m_screenManager.get(), z, screen, plainScreen, m_layout,
                                                                m_settings.get(), m_layoutRegistry.get());
                    sink += r.width();
                }
                sink += resolver.resolveInnerGap(m_layout, plainScreen);
                const auto og = resolver.resolveOuterGaps(m_layout, plainScreen);
                sink += og.top + og.bottom;
            }
        }
        QVERIFY(sink > 0);
    }

    void stripSelectorHitTestVertical()
    {
        QVector<QRectF> cards;
        QVector<bool> tabbed;
        cards.reserve(8);
        tabbed.reserve(8);
        for (int i = 0; i < 8; ++i) {
            cards.append(QRectF(10.0, 10.0 + i * 110.0, 180.0, 96.0));
            tabbed.append(i % 3 == 0);
        }
        const QPointF probes[4] = {
            QPointF(100.0, 58.0),
            QPointF(100.0, 114.0),
            QPointF(100.0, 480.0),
            QPointF(500.0, 500.0),
        };
        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 2000; ++i) {
                for (const QPointF& p : probes) {
                    const StripSelectorHit hit = classifyStripSelectorPoint(cards, tabbed, p, 12.0, true);
                    sink += (hit.isValid() ? 1 : 0) + hit.columnIndex + 2;
                }
            }
        }
        QVERIFY(sink != 0);
    }

    void dropProxyAndOverlayHelpersHotPath()
    {
        DropProxyRegistry registry;
        for (int s = 0; s < 4; ++s) {
            QVERIFY(registry.registerProxy(QStringLiteral("MON:MODEL:%1").arg(s), makeDropProxyJson(16),
                                           QStringLiteral(":1.42")));
        }
        const QString targetScreen = QStringLiteral("MON:MODEL:2");

        QVariantList zones = makeOverlayZonesList(6);
        QObject host;
        host.setProperty(OverlayQmlPropertyNames::HighlightedZoneId.data(),
                         QStringLiteral("{00000000-0000-0000-0000-000000000001}"));
        host.setProperty(OverlayQmlPropertyNames::HighlightedZoneIds.data(), QVariantList{});

        QQuickItem root;
        for (int i = 0; i < 6; ++i) {
            auto* branch = new QQuickItem(&root);
            branch->setObjectName(QStringLiteral("branch_%1").arg(i));
            for (int j = 0; j < 4; ++j) {
                auto* leaf = new QQuickItem(branch);
                leaf->setObjectName(j == 2 ? QStringLiteral("stripColumnCard") : QStringLiteral("child_%1").arg(j));
            }
        }

        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 1000; ++i) {
                const auto res = registry.resolve(targetScreen, QPoint(250, 20));
                sink += static_cast<int>(res.hit);

                const QVariantList patched = patchZonesWithHighlight(zones, &host);
                sink += patched.size();

                QQuickItem* found = findQmlItemByName(&root, QStringLiteral("branch_4"));
                sink += found ? 1 : 0;
            }
        }
        QVERIFY(sink > 0);
    }

    void serializeLayoutPreviewAndStripCards()
    {
        const QVector<PhosphorLayout::LayoutPreview> previews = makeSamplePreviews();
        const PhosphorScrollEngine::ScrollStripSnapshot snapshot = makeSampleStripSnapshot();
        const QVariantList prebuiltColumns = stripColumnsToVariantList(snapshot);

        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 100; ++i) {
                const QVariantList maps = toVariantList(previews);
                const QVariantList cols = stripColumnsToVariantList(snapshot);
                const QList<qreal> fracs = stripFractionsFromColumns(prebuiltColumns);
                sink += maps.size() + cols.size() + fracs.size();
            }
        }
        QVERIFY(sink > 0);
    }

    void overlayVisibleLayoutCount()
    {
        const QString screenId = QStringLiteral("Dell:U2722D:115107");
        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 200; ++i) {
                sink += m_overlayService->visibleLayoutCount(screenId);
            }
        }
        QVERIFY(sink > 0);
    }

    void windowTrackerRulePredicates()
    {
        const QString winId = QStringLiteral("org.example.app99|win-bench-1");
        const QString screenId = QStringLiteral("Dell:U2722D:115107");
        int sink = 0;
        QBENCHMARK {
            for (int i = 0; i < 200; ++i) {
                sink += m_windowTracker->shouldFloatByRule(winId, screenId) ? 1 : 0;
                sink += m_windowTracker->shouldRestoreSizeOnUnsnap(winId) ? 1 : 0;
                sink += m_windowTracker->shouldRestoreFloatedPosition(
                            winId, PhosphorZones::AssignmentEntry::Mode::Snapping, true, screenId)
                    ? 1
                    : 0;
                sink += m_windowTracker->tabColorRuleParams(winId).size();
            }
        }
        QVERIFY(sink >= 0);
    }
};

QTEST_MAIN(EngineRuntimeBenchmarkTest)
#include "test_engineruntime_benchmark.moc"
