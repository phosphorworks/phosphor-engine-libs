// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/CompositorBridgeAdaptor.h>
#include <PhosphorPlacementDBus/DBusHelpers.h>
#include <PhosphorPlacementDBus/DBusVariantUtils.h>
#include <PhosphorPlacementDBus/OverlayAdaptor.h>
#include <PhosphorPlacementDBus/PlacementDBusHost.h>
#include <PhosphorPlacementDBus/WindowTrackingAdaptor.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneDetector.h>

#include <QDBusContext>
#include <QDBusVariant>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantList>
#include <QVariantMap>

#include <memory>
#include <utility>

using namespace PhosphorPlacementDBus;

namespace {

class BenchmarkBusHost : public QObject, protected QDBusContext
{
    Q_OBJECT

public:
    explicit BenchmarkBusHost(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
};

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

QVariantMap makeRealisticPlainSettingsMap()
{
    QVariantList triggers;
    triggers.reserve(4);
    for (int i = 0; i < 4; ++i) {
        QVariantMap trigger;
        trigger.insert(QStringLiteral("modifier"), i + 1);
        trigger.insert(QStringLiteral("mouseButton"), 0);
        trigger.insert(QStringLiteral("enabled"), true);
        triggers.append(trigger);
    }

    QVariantMap nested;
    nested.insert(QStringLiteral("innerGap"), 8);
    nested.insert(QStringLiteral("outerGap"), 12);
    nested.insert(QStringLiteral("smartGaps"), true);

    QVariantMap map;
    map.insert(QStringLiteral("zoneSpanEnabled"), true);
    map.insert(QStringLiteral("zonePadding"), 8);
    map.insert(QStringLiteral("outerGap"), 12);
    map.insert(QStringLiteral("opacity"), 0.85);
    map.insert(QStringLiteral("defaultLayoutId"), QStringLiteral("{11111111-2222-3333-4444-555555555555}"));
    map.insert(QStringLiteral("excludedApps"),
               QStringList{QStringLiteral("org.example.one"), QStringLiteral("org.example.two")});
    map.insert(QStringLiteral("dragActivationTriggers"), triggers);
    map.insert(QStringLiteral("tilingDefaults"), nested);
    map.insert(QStringLiteral("showOsdOnLayoutSwitch"), true);
    map.insert(QStringLiteral("pollIntervalMs"), 16);
    map.insert(QStringLiteral("minimumZoneSizePx"), 96);
    map.insert(QStringLiteral("snapAssistEnabled"), true);
    return map;
}

QVariantMap makeWindowMetadataExtendedMap()
{
    namespace Key = PhosphorProtocol::Service::WindowMetadataKey;
    QVariantMap extended;
    extended.insert(QString(Key::VirtualDesktops), QVariantList{1, 2, 3});
    extended.insert(QString(Key::Activities), QVariantList{QStringLiteral("act-main"), QStringLiteral("act-work")});
    extended.insert(QStringLiteral("skipTaskbar"), false);
    extended.insert(QStringLiteral("keepAbove"), false);
    extended.insert(QStringLiteral("fullscreen"), false);
    return extended;
}

} // namespace

class PlacementDBusBenchmarkTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-placement-dbus-bench"));
    }

    void convertPlainVariantMapBurst()
    {
        const QVariant payload = makeRealisticPlainSettingsMap();
        QBENCHMARK {
            qsizetype totalKeys = 0;
            for (int i = 0; i < 2000; ++i) {
                const QVariant out = DBusVariantUtils::convertDbusArgument(payload);
                totalKeys += out.toMap().size();
            }
            QVERIFY(totalKeys > 0);
        }
    }

    void convertNestedDbusVariantBurst()
    {
        QVariantMap map = makeRealisticPlainSettingsMap();
        map.insert(QStringLiteral("wrappedCount"), QVariant::fromValue(QDBusVariant(42)));
        const QVariant payload = map;
        QBENCHMARK {
            int sum = 0;
            for (int i = 0; i < 2000; ++i) {
                const QVariant out = DBusVariantUtils::convertDbusArgument(payload);
                sum += out.toMap().size();
            }
            QVERIFY(sum > 0);
        }
    }

    void convertPrimitiveVariantsBurst()
    {
        const QVariant vInt(42);
        const QVariant vBool(true);
        const QVariant vDouble(0.75);
        const QVariant vString(QStringLiteral("DP-1"));
        const QVariant vStringList(QStringList{QStringLiteral("a"), QStringLiteral("b")});
        const QVariant vBytes(QByteArrayLiteral("payload"));
        QBENCHMARK {
            int validCount = 0;
            for (int i = 0; i < 5000; ++i) {
                validCount += DBusVariantUtils::convertDbusArgument(vInt).isValid() ? 1 : 0;
                validCount += DBusVariantUtils::convertDbusArgument(vBool).isValid() ? 1 : 0;
                validCount += DBusVariantUtils::convertDbusArgument(vDouble).isValid() ? 1 : 0;
                validCount += DBusVariantUtils::convertDbusArgument(vString).isValid() ? 1 : 0;
                validCount += DBusVariantUtils::convertDbusArgument(vStringList).isValid() ? 1 : 0;
                validCount += DBusVariantUtils::convertDbusArgument(vBytes).isValid() ? 1 : 0;
            }
            QCOMPARE(validCount, 30000);
        }
    }

    void windowMetadataPlainBurst()
    {
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        BenchmarkBusHost host;
        PhosphorZones::ZoneDetector detector(&host);
        PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")), &host);
        PhosphorZones::LayoutRegistry layouts(&ruleStore, QStringLiteral("bench-layouts"), &host);
        PhosphorEngineRuntime::Settings settings(&host);
        PhosphorEngineRuntime::WindowTracker tracker(&layouts, &detector, nullptr, &settings, nullptr, nullptr, &host);
        auto* adaptor = new WindowTrackingAdaptor(&tracker, &host);

        const QString instanceId = QStringLiteral("win-1");
        const QString appId = QStringLiteral("org.example.editor");
        const QString desktopFile = QStringLiteral("org.example.editor.desktop");
        const QString title = QStringLiteral("Document.txt");
        const QString role = QStringLiteral("main");
        const QString activity = QStringLiteral("act-main");
        const QVariantMap extended = makeWindowMetadataExtendedMap();

        QBENCHMARK {
            for (int i = 0; i < 2000; ++i) {
                adaptor->setWindowMetadata(instanceId, appId, desktopFile, title, role, 1234, 1, activity, 0, extended);
            }
        }
    }

    void convertPlainVariantListBurst()
    {
        const QVariant payload = QVariantList{1, 2, 3, 4, QStringLiteral("act-main"), QStringLiteral("act-work")};
        QBENCHMARK {
            qsizetype totalItems = 0;
            for (int i = 0; i < 5000; ++i) {
                const QVariant out = DBusVariantUtils::convertDbusArgument(payload);
                totalItems += out.toList().size();
            }
            QCOMPARE(totalItems, 30000);
        }
    }

    void dbusHelpersGateAndWrapperBurst()
    {
        BenchmarkBusHost host;
        for (int i = 0; i < 14; ++i) {
            new QObject(&host);
        }
        auto* bridge = new CompositorBridgeAdaptor(&host);
        bridge->setInProcessCompositor(QStringLiteral("bench-comp"), QStringLiteral("1"), {});

        const QString caller = QStringLiteral(":1.99");
        const QString wrapped = QStringLiteral(".kwin_wayland_wrapper-wrapped");
        const QString plain = QStringLiteral("kwin_wayland");
        QBENCHMARK {
            int hits = 0;
            for (int i = 0; i < 10000; ++i) {
                hits += DbusHelpers::admitCompositorReport(bridge, QLatin1StringView("reportModifierState")) ? 1 : 0;
                hits += DbusHelpers::isBridgeCaller(bridge, caller) ? 1 : 0;
                hits += OverlayAdaptor::isKwinWaylandWrapper(wrapped) ? 1 : 0;
                hits += OverlayAdaptor::isKwinWaylandWrapper(plain) ? 1 : 0;
            }
            QCOMPARE(hits, 20000);
        }
    }

    void dbusHelpersPlacementHostFastPathBurst()
    {
        PhosphorEngineRuntime::EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.useGeometrySensors = false;
        PhosphorEngineRuntime::EngineRuntime runtime(std::move(platform));
        QVERIFY(runtime.init());

        HostOptions options;
        options.mode = HostMode::InProcessCompositor;
        options.inProcessCompositorName = QStringLiteral("bench-comp");
        options.inProcessCompositorVersion = QStringLiteral("1");
        PlacementDBusHost host(&runtime, std::move(options));
        QVERIFY(host.windowTrackingAdaptor() != nullptr);

        const QString caller = QStringLiteral(":1.99");
        QBENCHMARK {
            int hits = 0;
            for (int i = 0; i < 10000; ++i) {
                hits += DbusHelpers::admitCompositorReport(host.windowTrackingAdaptor(),
                                                           QLatin1StringView("setFrameGeometry"))
                    ? 1
                    : 0;
                hits += DbusHelpers::isBridgeCaller(host.windowTrackingAdaptor(), caller) ? 1 : 0;
            }
            QCOMPARE(hits, 10000);
        }
        host.detach();
    }
};

QTEST_MAIN(PlacementDBusBenchmarkTest)
#include "test_placement_dbus_benchmark.moc"
