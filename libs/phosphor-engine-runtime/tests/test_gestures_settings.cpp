// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorCompositor/IPlacementTransport.h>
#include <PhosphorConfig/JsonBackend.h>
#include <PhosphorEngine/TouchpadGestures.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/EnginePlacementTransport.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsSchema.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScrollEngine/ScrollEngine.h>
#include <PhosphorScrollEngine/ScrollModePlugin.h>
#include <PhosphorScrollEngine/ScrollState.h>
#include <PhosphorScrollEngine/ScrollStrip.h>

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <utility>

using namespace PhosphorEngineRuntime;
using namespace PhosphorEngine::TouchpadGestures;
namespace Interface = PhosphorProtocol::Service::Interface;

namespace {

class StubPhysicalScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT
public:
    explicit StubPhysicalScreenSource(QVector<PhosphorScreens::PhysicalScreen> initial, QObject* parent = nullptr)
        : IPhysicalScreenSource(parent)
        , m_screens(std::move(initial))
    {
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
        return 1;
    }

    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

} // namespace

class TestGesturesSettings : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-gestures-test"));
    }

    void schemaDefaultsAndClamping()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto backend = std::make_unique<PhosphorConfig::JsonBackend>(dir.filePath(QStringLiteral("config.json")));
        Settings settings(backend.get(), nullptr, nullptr, nullptr);

        QVERIFY(!settings.gesturesEnabled());
        QCOMPARE(settings.gesturesEnabled(), ConfigDefaults::gesturesEnabled());
        QCOMPARE(settings.gesturesNaturalScroll(), ConfigDefaults::gesturesNaturalScroll());
        QCOMPARE(settings.gesturesSwipeThreshold(), ConfigDefaults::gesturesSwipeThreshold());
        QCOMPARE(settings.gesturesPinchThreshold(), ConfigDefaults::gesturesPinchThreshold());
        QCOMPARE(settings.gesturesAxisLockDeadzone(), ConfigDefaults::gesturesAxisLockDeadzone());
        QCOMPARE(settings.gesturesPanSensitivity(), ConfigDefaults::gesturesPanSensitivity());
        QCOMPARE(settings.gesturesBindings(), ConfigDefaults::gesturesBindings());

        // Out-of-range values clamp cleanly through the schema validators.
        QSignalSpy thresholdSpy(&settings, &ISettings::gesturesSwipeThresholdChanged);
        settings.setGesturesSwipeThreshold(9999.0);
        QCOMPARE(settings.gesturesSwipeThreshold(), ConfigDefaults::gesturesSwipeThresholdMax());
        QCOMPARE(thresholdSpy.count(), 1);

        settings.setGesturesPinchThreshold(0.001);
        QCOMPARE(settings.gesturesPinchThreshold(), ConfigDefaults::gesturesPinchThresholdMin());

        settings.setGesturesAxisLockDeadzone(500.0);
        QCOMPARE(settings.gesturesAxisLockDeadzone(), ConfigDefaults::gesturesAxisLockDeadzoneMax());

        settings.setGesturesPanSensitivity(0.01);
        QCOMPARE(settings.gesturesPanSensitivity(), ConfigDefaults::gesturesPanSensitivityMin());

        // Malformed entries and duplicate trigger keys are canonicalized cleanly.
        QVariantList raw;
        raw.append(QStringLiteral("not-a-map"));
        raw.append(bindingToVariantMap(GestureBinding{PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any,
                                                      GestureAction::SnapFocusDirection}));
        raw.append(bindingToVariantMap(GestureBinding{PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any,
                                                      GestureAction::SnapMoveDirection}));
        settings.setGesturesBindings(raw);
        const QVariantList canonical = settings.gesturesBindings();
        QCOMPARE(canonical.size(), 1);
        QCOMPARE(canonical.constFirst().toMap().value(QStringLiteral("action")).toString(),
                 QStringLiteral("snap.focus_direction"));

        // Reset restores defaults.
        settings.setGesturesEnabled(true);
        QVERIFY(settings.gesturesEnabled());
        settings.reset();
        QVERIFY(!settings.gesturesEnabled());
        QCOMPARE(settings.gesturesSwipeThreshold(), ConfigDefaults::gesturesSwipeThreshold());
        QCOMPARE(settings.gesturesBindings(), ConfigDefaults::gesturesBindings());
    }

    /// A host takes the settings that it does not apply out of the service. Each is then an unknown key, and the
    /// value in the config stays.
    void settingsServiceRemovesTheSettingsOfAnotherHost()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto backend = std::make_unique<PhosphorConfig::JsonBackend>(dir.filePath(QStringLiteral("config.json")));
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        SettingsService svc(&settings);
        const QString key = QStringLiteral("hideWindowTitleBars");
        const bool before = settings.hideWindowTitleBars();
        QVERIFY(svc.getSettingKeys().contains(key));
        const QString hostKey = QStringLiteral("hostOwnedSwitch");
        bool hostValue = false;
        svc.registerHostSetting(
            hostKey, QStringLiteral("bool"), QStringLiteral("Host"), QStringLiteral("Switch"),
            [&hostValue]() {
                return QVariant(hostValue);
            },
            [&hostValue](const QVariant& value) {
                hostValue = value.toBool();
                return true;
            });
        QVERIFY(svc.setSetting(hostKey, true));

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("unknown setting.*not-a-setting")));
        svc.removeSettings({key, hostKey, QStringLiteral("not-a-setting")});
        QVERIFY(!svc.setSetting(hostKey, false));
        QCOMPARE(hostValue, true);
        QVERIFY(!svc.getAllSettings().contains(key));
        QVERIFY(!svc.getAllSettingSchemas().contains(key));
        QVERIFY(!svc.getSettingKeys().contains(key));
        QVERIFY(!svc.getSetting(key).has_value());
        QVERIFY(!svc.setSetting(key, !before));
        QVERIFY(!svc.setSettings({{key, !before}}));
        QCOMPARE(settings.hideWindowTitleBars(), before);
        QVERIFY(svc.getSetting(QStringLiteral("showWindowBorder")).has_value());
    }

    void settingsServiceRegistryRoundTripAndValidation()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto backend = std::make_unique<PhosphorConfig::JsonBackend>(dir.filePath(QStringLiteral("config.json")));
        Settings settings(backend.get(), nullptr, nullptr, nullptr);
        SettingsService svc(&settings);

        const QJsonObject schemaObj =
            QJsonDocument::fromJson(svc.getSettingSchema(QStringLiteral("gesturesBindings")).toUtf8()).object();
        QCOMPARE(schemaObj.value(QLatin1String("type")).toString(), QStringLiteral("maplist"));

        QVERIFY(svc.setSetting(QStringLiteral("gesturesEnabled"), true));
        QCOMPARE(svc.getSetting(QStringLiteral("gesturesEnabled")).value().toBool(), true);
        QVERIFY(svc.setSetting(QStringLiteral("gesturesEnabled"), false));
        QCOMPARE(svc.getSetting(QStringLiteral("gesturesEnabled")).value().toBool(), false);

        QVERIFY(svc.setSetting(QStringLiteral("gesturesNaturalScroll"), false));
        QCOMPARE(svc.getSetting(QStringLiteral("gesturesNaturalScroll")).value().toBool(), false);

        QVERIFY(svc.setSetting(QStringLiteral("gesturesSwipeThreshold"), 120.0));
        QCOMPARE(svc.getSetting(QStringLiteral("gesturesSwipeThreshold")).value().toDouble(), 120.0);
        QVERIFY(!svc.setSetting(QStringLiteral("gesturesSwipeThreshold"), QStringLiteral("not-a-number")));

        // Reject non-lists, malformed entries, duplicate triggers, and lists past the cap.
        QVERIFY(!svc.setSetting(QStringLiteral("gesturesBindings"), QStringLiteral("not-a-list")));
        QVariantList malformed;
        malformed.append(QStringLiteral("bad-element"));
        QVERIFY(!svc.setSetting(QStringLiteral("gesturesBindings"), QVariant(malformed)));

        QVariantList dup;
        dup.append(bindingToVariantMap(GestureBinding{PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any,
                                                      GestureAction::SnapFocusDirection}));
        dup.append(bindingToVariantMap(GestureBinding{PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any,
                                                      GestureAction::SnapMoveDirection}));
        QVERIFY(!svc.setSetting(QStringLiteral("gesturesBindings"), QVariant(dup)));

        QVariantList overCap;
        const QVariantMap validEntry = bindingToVariantMap(GestureBinding{
            PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any, GestureAction::SnapMoveDirection});
        for (int i = 0; i < 257; ++i) {
            overCap.append(validEntry);
        }
        QVERIFY(!svc.setSetting(QStringLiteral("gesturesBindings"), QVariant(overCap)));

        const QVariantList custom = bindingsToVariantList({GestureBinding{
            PlacementMode::Snap, GestureType::Swipe, 3, GestureDirection::Any, GestureAction::SnapMoveDirection}});
        QVERIFY(svc.setSetting(QStringLiteral("gesturesBindings"), QVariant(custom)));
        QCOMPARE(svc.getSetting(QStringLiteral("gesturesBindings")).value().toList().size(), 1);
    }

    void controlServiceTriggerGestureActionForwardsAndDetaches()
    {
        ControlService control(nullptr, nullptr, nullptr, nullptr);
        QString gotScreen;
        int gotMode = 0;
        int gotAction = 0;
        int gotDir = 0;
        int calls = 0;
        control.setGestureActionHandler([&](const QString& screenId, int mode, int action, int direction) {
            gotScreen = screenId;
            gotMode = mode;
            gotAction = action;
            gotDir = direction;
            ++calls;
        });

        control.triggerGestureAction(QStringLiteral("DP-1"), static_cast<int>(PlacementMode::Autotile),
                                     static_cast<int>(GestureAction::TileFocusDirection),
                                     static_cast<int>(GestureDirection::Right));
        QCOMPARE(calls, 1);
        QCOMPARE(gotScreen, QStringLiteral("DP-1"));
        QCOMPARE(gotMode, static_cast<int>(PlacementMode::Autotile));
        QCOMPARE(gotAction, static_cast<int>(GestureAction::TileFocusDirection));
        QCOMPARE(gotDir, static_cast<int>(GestureDirection::Right));

        // After detach, calls degrade cleanly to a no-op.
        control.detach();
        control.triggerGestureAction(QStringLiteral("DP-1"), static_cast<int>(PlacementMode::Autotile),
                                     static_cast<int>(GestureAction::TileFocusDirection),
                                     static_cast<int>(GestureDirection::Left));
        QCOMPARE(calls, 1);
    }

    void scrollingServiceCommitScrollPanUpdatesStripAndRejectsNonFinite()
    {
        PhosphorScrollEngine::ScrollEngine engine(nullptr, nullptr);
        const QString screen = QStringLiteral("DP-1");
        const auto geo = [](const QString&) {
            return QRect(0, 0, 1200, 800);
        };
        engine.setScreenGeometryProviders(geo, geo);
        engine.setActiveScreens(QSet<QString>{screen});
        engine.windowOpened(QStringLiteral("w1"), screen);
        engine.windowOpened(QStringLiteral("w2"), screen);
        engine.windowOpened(QStringLiteral("w3"), screen);
        engine.windowOpened(QStringLiteral("w4"), screen);

        const auto* state = static_cast<const PhosphorScrollEngine::ScrollState*>(engine.stateForScreen(screen));
        QVERIFY(state != nullptr);
        PhosphorScrollEngine::ScrollLayoutParams params;
        params.workArea = QRect(0, 0, 1200, 800);
        const int offsetBefore = state->strip().viewOffsetFor(params);

        ScrollingService svc(&engine);
        svc.setContextGateProvider([](const QString&) {
            return false;
        });

        // Non-finite and empty-screen inputs leave the strip unchanged.
        svc.commitScrollPan(screen, std::numeric_limits<double>::quiet_NaN(), 0.0);
        svc.commitScrollPan(screen, 100.0, std::numeric_limits<double>::infinity());
        svc.commitScrollPan(QString(), 100.0, 200.0);
        QCOMPARE(state->strip().viewOffsetFor(params), offsetBefore);

        // Finite pan commit past half a column snaps the strip view offset left.
        svc.commitScrollPan(screen, -400.0, 0.0);
        QVERIFY(state->strip().viewOffsetFor(params) < offsetBefore);

        // Null engine degrades cleanly to a no-op.
        ScrollingService nullSvc(nullptr);
        nullSvc.commitScrollPan(screen, 100.0, 0.0);
    }

    void enginePlacementTransportDispatchesGestureMethods()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto saveEnv = [](const char* name) {
            return std::pair<const char*, std::optional<QByteArray>>(
                name, qEnvironmentVariableIsSet(name) ? std::optional<QByteArray>(qgetenv(name)) : std::nullopt);
        };
        const std::array savedEnv = {saveEnv("XDG_CONFIG_HOME"), saveEnv("XDG_DATA_HOME"), saveEnv("XDG_STATE_HOME"),
                                     saveEnv("XDG_CACHE_HOME")};
        const auto envGuard = qScopeGuard([savedEnv]() {
            for (const auto& [name, prev] : savedEnv) {
                if (prev.has_value()) {
                    qputenv(name, *prev);
                } else {
                    qunsetenv(name);
                }
            }
        });
        qputenv("XDG_CONFIG_HOME", dir.filePath(QStringLiteral("config")).toUtf8());
        qputenv("XDG_DATA_HOME", dir.filePath(QStringLiteral("data")).toUtf8());
        qputenv("XDG_STATE_HOME", dir.filePath(QStringLiteral("state")).toUtf8());
        qputenv("XDG_CACHE_HOME", dir.filePath(QStringLiteral("cache")).toUtf8());

        const PhosphorScreens::PhysicalScreen scr{
            .name = QStringLiteral("DP-1"),
            .identifier = QStringLiteral("Acme:DisplayA:1001"),
            .geometry = QRect(0, 0, 1920, 1080),
            .qscreen = nullptr,
        };

        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens =
            std::make_unique<StubPhysicalScreenSource>(QVector<PhosphorScreens::PhysicalScreen>{scr});
        platform.useGeometrySensors = false;
        auto modePlugins = EngineRuntime::defaultBuiltInModePlugins();
        modePlugins.append(std::make_shared<PhosphorScrollEngine::ScrollModePlugin>());
        platform.modePlugins = std::move(modePlugins);

        EngineRuntime runtime(std::move(platform));
        QVERIFY(runtime.init());
        runtime.start();
        const auto stopGuard = qScopeGuard([&runtime]() {
            runtime.stop();
        });
        EnginePlacementTransport transport(&runtime);

        int controlCalls = 0;
        QString controlScreen;
        runtime.controlService()->setGestureActionHandler([&](const QString& screenId, int, int, int) {
            ++controlCalls;
            controlScreen = screenId;
        });

        bool controlReplied = false;
        bool controlOk = false;
        transport.callAsync(this, QLatin1String(Interface::Control), QStringLiteral("triggerGestureAction"),
                            {QStringLiteral("DP-1"), static_cast<int>(PlacementMode::Autotile),
                             static_cast<int>(GestureAction::TileFocusDirection),
                             static_cast<int>(GestureDirection::Right)},
                            [&](const PhosphorCompositor::TransportReply& reply) {
                                controlReplied = true;
                                controlOk = reply.ok;
                            });

        bool scrollReplied = false;
        bool scrollOk = false;
        transport.callAsync(this, QLatin1String(Interface::Scrolling), QStringLiteral("commitScrollPan"),
                            {QStringLiteral("DP-1"), 150.0, 0.0}, [&](const PhosphorCompositor::TransportReply& reply) {
                                scrollReplied = true;
                                scrollOk = reply.ok;
                            });

        QTRY_VERIFY(controlReplied && scrollReplied);
        QVERIFY(controlOk);
        QVERIFY(scrollOk);
        QCOMPARE(controlCalls, 1);
        QCOMPARE(controlScreen, QStringLiteral("Acme:DisplayA:1001"));

        // Unknown screen must be rejected by ControlService::triggerGestureAction.
        runtime.controlService()->triggerGestureAction(
            QStringLiteral("HDMI-99"), static_cast<int>(PlacementMode::Autotile),
            static_cast<int>(GestureAction::TileFocusDirection), static_cast<int>(GestureDirection::Right));
        QCOMPARE(controlCalls, 1);
    }
};

QTEST_MAIN(TestGesturesSettings)
#include "test_gestures_settings.moc"
