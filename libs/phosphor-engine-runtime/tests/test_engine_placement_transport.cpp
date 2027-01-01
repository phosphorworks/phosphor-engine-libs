// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorCompositor/IPlacementTransport.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EnginePlacementTransport.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/ISurfacePresentationHost.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorEngineRuntime/WindowTrackerInternal.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorPlacement/WindowTrackingService.h>
#include <PhosphorProtocol/BridgeMarshalling.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/DragMarshalling.h>
#include <PhosphorProtocol/DragTypes.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QScopeGuard>
#include <QStringList>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#ifdef QT_DBUS_LIB
#include <QDBusUnixFileDescriptor>
#endif

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>

namespace EngineTransportTest {

using PhosphorCompositor::IPlacementTransport;
using PhosphorCompositor::TransportReply;
using PhosphorEngineRuntime::DmabufThumbnailDesc;
using PhosphorEngineRuntime::EnginePlacementTransport;
using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::ISurfacePresentationHost;
using PhosphorScreens::IPhysicalScreenSource;
using PhosphorScreens::PhysicalScreen;
namespace Interface = PhosphorProtocol::Service::Interface;

class FakePhysicalScreenSource final : public IPhysicalScreenSource
{
    Q_OBJECT
public:
    explicit FakePhysicalScreenSource(QVector<PhysicalScreen> initial, QObject* parent = nullptr)
        : IPhysicalScreenSource(parent)
        , m_screens(std::move(initial))
    {
    }

    QVector<PhysicalScreen> screens() const override
    {
        return m_screens;
    }

    PhysicalScreen primaryScreen() const override
    {
        return m_screens.isEmpty() ? PhysicalScreen{} : m_screens.first();
    }

    void addScreen(const PhysicalScreen& screen)
    {
        m_screens.append(screen);
        Q_EMIT screenAdded(screen);
    }

private:
    QVector<PhysicalScreen> m_screens;
};

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }

    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow* /*win*/,
                                                            const PhosphorLayer::TransportAttachArgs& /*args*/) override
    {
        return nullptr;
    }

    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback /*cb*/) override
    {
        return 1;
    }

    void removeCompositorLostCallback(CompositorLostCookie /*cookie*/) override
    {
    }
};

class SignalRecorder final : public QObject
{
    Q_OBJECT
public:
    QStringList events;
    int lastModifiers = -1;
    int lastButtons = -1;
    QString lastBridgeName;
    QStringList addedScreens;
    QStringList availChangedScreens;

public Q_SLOTS:
    void onBridgeRegistered(const QString& name, const QString& /*version*/, const QStringList& /*caps*/)
    {
        lastBridgeName = name;
        events.append(QStringLiteral("signal:bridgeRegistered:%1").arg(name));
    }

    void onModifierStateChanged(int modifiers, int buttons)
    {
        lastModifiers = modifiers;
        lastButtons = buttons;
        events.append(QStringLiteral("signal:modifierStateChanged:%1:%2").arg(modifiers).arg(buttons));
    }

    void onBridgeRegisteredNoArgs()
    {
        events.append(QStringLiteral("signal:bridgeRegisteredNoArgs"));
    }

    void onScreenAdded(const QString& screenId)
    {
        addedScreens.append(screenId);
    }

    void onAvailableGeometryChanged(const QString& screenId)
    {
        availChangedScreens.append(screenId);
    }
};

struct HeadlessRuntimeFixture
{
    std::unique_ptr<EngineRuntime> runtime;
    FakePhysicalScreenSource* screenSource = nullptr;
};

/// A presentation host that does not know yet whether it can import a
/// dma-buf thumbnail, as a daemon before its first overlay window renders.
class NotReadyPresentationHost final : public ISurfacePresentationHost
{
public:
    int importCalls = 0;

    RenderBackend renderBackend() const override
    {
        return {};
    }
    void configureQmlEngine(QQmlEngine& /*engine*/) override
    {
    }
    bool thumbnailImportReady() override
    {
        return false;
    }
    bool importThumbnail(const QString& /*compositorHandle*/, const DmabufThumbnailDesc& /*desc*/,
                         RevealThumbnail /*reveal*/) override
    {
        ++importCalls;
        return true;
    }
    QString thumbnailUrlFor(const QString& /*compositorHandle*/) const override
    {
        return {};
    }
    void clearThumbnails() override
    {
    }
};

HeadlessRuntimeFixture createHeadlessRuntime(std::unique_ptr<ISurfacePresentationHost> presentation = {})
{
    const PhysicalScreen screenA{
        .name = QStringLiteral("DP-1"),
        .identifier = QStringLiteral("Acme:DisplayA:1001"),
        .geometry = QRect(0, 0, 2560, 1440),
        .qscreen = nullptr,
    };
    const PhysicalScreen screenB{
        .name = QStringLiteral("DP-2"),
        .identifier = QStringLiteral("Acme:DisplayB:2002"),
        .geometry = QRect(2560, 0, 1920, 1080),
        .qscreen = nullptr,
    };

    auto source = std::make_unique<FakePhysicalScreenSource>(QVector<PhysicalScreen>{screenA, screenB});
    FakePhysicalScreenSource* rawSource = source.get();

    EngineRuntime::Platform platform;
    platform.layerShell = std::make_unique<StubLayerShellTransport>();
    platform.physicalScreens = std::move(source);
    platform.useGeometrySensors = false;
    platform.presentation = std::move(presentation);
    platform.discoverModePlugins = true;
    platform.hostCapabilities = {QStringLiteral("zones"), QStringLiteral("tiling"), QStringLiteral("scrolling"),
                                 QStringLiteral("drag-insert")};
#ifdef PHOSPHOR_CORE_MODE_PLUGIN_DIR
    platform.pluginSearchDirs = {QStringLiteral(PHOSPHOR_CORE_MODE_PLUGIN_DIR)};
#else
    platform.modePlugins = EngineRuntime::defaultBuiltInModePlugins();
#endif

    return HeadlessRuntimeFixture{
        .runtime = std::make_unique<EngineRuntime>(std::move(platform)),
        .screenSource = rawSource,
    };
}

} // namespace EngineTransportTest

using namespace EngineTransportTest;

class TestEnginePlacementTransport final : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dataDir;
    std::unique_ptr<QTemporaryDir> m_xdgDir;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dataDir.isValid());
        const QString algoDir = m_dataDir.path() + QStringLiteral("/phosphor-works/algorithms");
        QVERIFY(QDir().mkpath(algoDir));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/bsp.luau"),
                            algoDir + QStringLiteral("/bsp.luau")));
        QVERIFY(QFile::copy(QStringLiteral(PHOSPHOR_ENGINE_DATA_DIR "/algorithms/master-stack.luau"),
                            algoDir + QStringLiteral("/master-stack.luau")));
        qputenv("XDG_DATA_DIRS", m_dataDir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-engine-placement-transport"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    void init()
    {
        m_xdgDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_xdgDir->isValid());
        const QString root = m_xdgDir->path();
        for (const char* sub : {"config", "data", "state", "cache"}) {
            QVERIFY(QDir().mkpath(root + QLatin1Char('/') + QLatin1String(sub)));
        }
        qputenv("XDG_CONFIG_HOME", (root + QStringLiteral("/config")).toUtf8());
        qputenv("XDG_DATA_HOME", (root + QStringLiteral("/data")).toUtf8());
        qputenv("XDG_STATE_HOME", (root + QStringLiteral("/state")).toUtf8());
        qputenv("XDG_CACHE_HOME", (root + QStringLiteral("/cache")).toUtf8());
    }

    void cleanup()
    {
        m_xdgDir.reset();
    }

    void bridgeRegistrationVersionGateAndOrdering()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });

        EnginePlacementTransport transport(fixture.runtime.get());
        QVERIFY(!transport.isDetached());

        SignalRecorder recorder;
        QVERIFY(transport.connectSignal(QString(Interface::CompositorBridge), QStringLiteral("bridgeRegistered"),
                                        &recorder, SLOT(onBridgeRegistered(QString, QString, QStringList))));
        // Trailing-argument omission must also connect cleanly.
        QVERIFY(transport.connectSignal(QString(Interface::CompositorBridge), QStringLiteral("bridgeRegistered"),
                                        &recorder, SLOT(onBridgeRegisteredNoArgs())));

        // Empty compositor name is rejected.
        TransportReply rejectedEmpty;
        transport.callAsync(this, QString(Interface::CompositorBridge), QStringLiteral("registerBridge"),
                            {QString(), QString::number(PhosphorProtocol::Service::ApiVersion), QStringList{}},
                            [&rejectedEmpty](const TransportReply& r) {
                                rejectedEmpty = r;
                            });
        // Reply must never execute synchronously.
        QVERIFY(!rejectedEmpty.ok);
        QCoreApplication::processEvents();
        QVERIFY(rejectedEmpty.ok);
        const auto emptyRes = rejectedEmpty.argAt<PhosphorProtocol::BridgeRegistrationResult>(0);
        QCOMPARE(emptyRes.sessionId, QStringLiteral("REJECTED"));
        QVERIFY(recorder.events.isEmpty());

        // Version below MinPeerApiVersion is rejected.
        TransportReply rejectedVersion;
        transport.callAsync(this, QString(Interface::CompositorBridge), QStringLiteral("registerBridge"),
                            {QStringLiteral("test-host"), QStringLiteral("0"), QStringList{}},
                            [&rejectedVersion](const TransportReply& r) {
                                rejectedVersion = r;
                            });
        QCoreApplication::processEvents();
        QVERIFY(rejectedVersion.ok);
        QCOMPARE(rejectedVersion.argAt<PhosphorProtocol::BridgeRegistrationResult>(0).sessionId,
                 QStringLiteral("REJECTED"));
        QVERIFY(recorder.events.isEmpty());

        // Valid registration succeeds and delivers queued signals strictly BEFORE the reply callback.
        TransportReply accepted;
        const QString versionStr = QString::number(PhosphorProtocol::Service::ApiVersion);
        const QStringList caps = {QStringLiteral("snap"), QStringLiteral("tiling")};
        transport.callAsync(this, QString(Interface::CompositorBridge), QStringLiteral("registerBridge"),
                            {QStringLiteral("test-host"), versionStr, caps},
                            [&accepted, &recorder](const TransportReply& r) {
                                accepted = r;
                                recorder.events.append(QStringLiteral("reply:registerBridge"));
                            });
        // Still empty synchronously.
        QVERIFY(recorder.events.isEmpty());
        QCoreApplication::processEvents();

        QVERIFY(accepted.ok);
        const auto regResult = accepted.argAt<PhosphorProtocol::BridgeRegistrationResult>(0);
        QCOMPARE(regResult.bridgeName, QStringLiteral("test-host"));
        QCOMPARE(regResult.apiVersion, versionStr);
        QVERIFY(!regResult.sessionId.isEmpty());
        QVERIFY(regResult.sessionId != QStringLiteral("REJECTED"));
        QCOMPARE(transport.bridgeName(), QStringLiteral("test-host"));
        QCOMPARE(transport.bridgeVersion(), versionStr);
        QCOMPARE(transport.bridgeCapabilities(), caps);

        QCOMPARE(recorder.events.size(), 3);
        QCOMPARE(recorder.events.at(0), QStringLiteral("signal:bridgeRegistered:test-host"));
        QCOMPARE(recorder.events.at(1), QStringLiteral("signal:bridgeRegisteredNoArgs"));
        QCOMPARE(recorder.events.at(2), QStringLiteral("reply:registerBridge"));
    }

    /// A host that carries the calls of a compositor sees each signal of a call
    /// before the call returns.
    void observedSignalsComeInsideTheCall()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        EnginePlacementTransport transport(fixture.runtime.get());
        QList<QVariantList> seen;
        const auto append = [&seen](const QVariantList& args) {
            seen.append(args);
        };
        const QString bridge(Interface::CompositorBridge);
        QVERIFY(transport.observeSignal(bridge, QStringLiteral("bridgeRegistered"), append));
        QVERIFY(!transport.observeSignal(bridge, QStringLiteral("other"), append));
        QVERIFY(!transport.observeSignal(QStringLiteral("org.example.Other"), QStringLiteral("a"), append));
        QVERIFY(!transport.observeSignal(bridge, QStringLiteral("bridgeRegistered"), {}));

        const QVariantList args{QStringLiteral("test"), QString::number(PhosphorProtocol::Service::ApiVersion),
                                QStringList{QStringLiteral("snap")}};
        QVERIFY(transport.call(bridge, QStringLiteral("registerBridge"), args).ok);
        QCOMPARE(seen, QList<QVariantList>{args});
        QVERIFY(transport.call(bridge, QStringLiteral("other"), {}).isUnknownMethod());

        // The handler ends the transport, and its own observer with it.
        QVERIFY(transport.observeSignal(bridge, QStringLiteral("bridgeRegistered"), [&transport](const QVariantList&) {
            transport.detach();
        }));
        QVERIFY(transport.call(bridge, QStringLiteral("registerBridge"), args).ok);
        QCOMPARE(seen.size(), 2);
        QVERIFY(!transport.call(bridge, QStringLiteral("registerBridge"), args).ok);
        QVERIFY(!transport.observeSignal(bridge, QStringLiteral("bridgeRegistered"), append));
        QCOMPARE(seen.size(), 2);
    }

    void compositorThatDisconnects()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        EnginePlacementTransport transport(fixture.runtime.get());
        QVERIFY(!fixture.runtime->hasCompositor());
        QVERIFY(
            transport
                .call(QString(Interface::CompositorBridge), QStringLiteral("registerBridge"),
                      {QStringLiteral("test"), QString::number(PhosphorProtocol::Service::ApiVersion), QStringList()})
                .ok);
        QVERIFY(fixture.runtime->hasCompositor());
        QVERIFY(transport
                    .call(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                          {QStringLiteral("app|1"), 100, 100, 800, 600, QStringLiteral("Acme:DisplayA:1001"), 1})
                    .ok);
        QVERIFY(fixture.runtime->dragResolver()->isDragSessionActive());
        fixture.runtime->compositorDisconnected();
        QVERIFY(!fixture.runtime->hasCompositor());
        QVERIFY(!fixture.runtime->dragResolver()->isDragSessionActive());
    }

    void dragLifecycleAndDestroyedContextSuppression()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });

        EnginePlacementTransport transport(fixture.runtime.get());
        const QString winId = QStringLiteral("{11111111-1111-1111-1111-111111111111}");
        const QString screenId = QStringLiteral("Acme:DisplayA:1001");

        TransportReply beginReply;
        transport.callAsync(this, QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                            {winId, 100, 100, 800, 600, screenId, 1}, [&beginReply](const TransportReply& r) {
                                beginReply = r;
                            });
        TransportReply endReply;
        transport.callAsync(this, QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                            {winId, 200, 200, 0, 0, true}, [&endReply](const TransportReply& r) {
                                endReply = r;
                            });
        QCoreApplication::processEvents();
        QVERIFY(beginReply.ok);
        QVERIFY(endReply.ok);
        QCOMPARE(endReply.argAt<PhosphorProtocol::DragOutcome>(0).windowId, winId);

        // Destroying context before processEvents() suppresses the callback.
        auto tempCtx = std::make_unique<QObject>();
        bool callbackInvoked = false;
        transport.callAsync(tempCtx.get(), QString(Interface::WindowTracking), QStringLiteral("getSnappedWindows"), {},
                            [&callbackInvoked](const TransportReply&) {
                                callbackInvoked = true;
                            });
        tempCtx.reset();
        QCoreApplication::processEvents();
        QVERIFY(!callbackInvoked);
    }

    void loadSettingAsyncPropertiesAndStrictValidation()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });

        EnginePlacementTransport transport(fixture.runtime.get());

        // Known setting delivers a valid variant.
        QVariant loadedValue;
        transport.loadSettingAsync(this, QStringLiteral("snappingEnabled"), [&loadedValue](const QVariant& v) {
            loadedValue = v;
        });

        // Unknown setting does NOT invoke the callback.
        bool unknownCalled = false;
        transport.loadSettingAsync(this, QStringLiteral("nonexistent_setting_key_xyz"),
                                   [&unknownCalled](const QVariant&) {
                                       unknownCalled = true;
                                   });

        // Properties.Get on Tiling, Scrolling, Autotile, and unknown property.
        TransportReply tilingEnabled;
        TransportReply scrollingScreens;
        TransportReply autotileAlgo;
        TransportReply unknownProp;
        bool unknownPropCalled = false;
        transport.getPropertyAsync(this, QString(Interface::Tiling), QStringLiteral("enabled"),
                                   [&tilingEnabled](const TransportReply& r) {
                                       tilingEnabled = r;
                                   });
        transport.getPropertyAsync(this, QString(Interface::Scrolling), QStringLiteral("scrollingScreens"),
                                   [&scrollingScreens](const TransportReply& r) {
                                       scrollingScreens = r;
                                   });
        transport.getPropertyAsync(this, QString(Interface::Autotile), QStringLiteral("algorithm"),
                                   [&autotileAlgo](const TransportReply& r) {
                                       autotileAlgo = r;
                                   });
        transport.getPropertyAsync(this, QString(Interface::Tiling), QStringLiteral("noSuchProperty"),
                                   [&unknownProp, &unknownPropCalled](const TransportReply& r) {
                                       unknownPropCalled = true;
                                       unknownProp = r;
                                   });

        // Introspectable.Introspect succeeds.
        TransportReply introspectReply;
        transport.callAsync(this, QStringLiteral("org.freedesktop.DBus.Introspectable"), QStringLiteral("Introspect"),
                            {}, [&introspectReply](const TransportReply& r) {
                                introspectReply = r;
                            });

        // Unknown method returns !ok and isUnknownMethod() == true.
        TransportReply unknownMethod;
        bool unknownMethodCalled = false;
        transport.callAsync(this, QString(Interface::Scrolling), QStringLiteral("noSuchMethod"), {},
                            [&unknownMethod, &unknownMethodCalled](const TransportReply& r) {
                                unknownMethodCalled = true;
                                unknownMethod = r;
                            });

        // Too few arguments -> InvalidArgs.
        TransportReply badArgs;
        bool badArgsCalled = false;
        transport.callAsync(this, QString(Interface::WindowTracking), QStringLiteral("setFrameGeometry"),
                            {QStringLiteral("only-one-arg")}, [&badArgs, &badArgsCalled](const TransportReply& r) {
                                badArgsCalled = true;
                                badArgs = r;
                            });

        // Extra trailing argument -> InvalidArgs.
        TransportReply extraArgs;
        bool extraArgsCalled = false;
        transport.callAsync(this, QString(Interface::WindowTracking), QStringLiteral("getSnappedWindows"),
                            {QStringLiteral("unexpected")}, [&extraArgs, &extraArgsCalled](const TransportReply& r) {
                                extraArgsCalled = true;
                                extraArgs = r;
                            });

        // Cross-family coercion (QString -> bool) -> InvalidArgs.
        TransportReply wrongTypeArgs;
        bool wrongTypeCalled = false;
        transport.callAsync(this, QString(Interface::WindowTracking), QStringLiteral("setWindowSticky"),
                            {QStringLiteral("win-1"), QStringLiteral("true")},
                            [&wrongTypeArgs, &wrongTypeCalled](const TransportReply& r) {
                                wrongTypeCalled = true;
                                wrongTypeArgs = r;
                            });

        // Negative int -> unsigned uint parameter -> InvalidArgs.
        TransportReply negUnsignedArgs;
        bool negUnsignedCalled = false;
        transport.callAsync(this, QString(Interface::Overlay), QStringLiteral("setWindowThumbnailDmabuf"),
                            {QStringLiteral("{33333333-3333-3333-3333-333333333333}"), 64, 64, -1, qulonglong{0},
                             uint{256}, uint{0}, -1, -1},
                            [&negUnsignedArgs, &negUnsignedCalled](const TransportReply& r) {
                                negUnsignedCalled = true;
                                negUnsignedArgs = r;
                            });

        // QDBusUnixFileDescriptor arguments are accepted without InvalidArgs (returns ok=true, value=false for invalid
        // fd).
        TransportReply dmabufFdReply;
        bool dmabufFdCalled = false;
#ifdef QT_DBUS_LIB
        const QVariant fdArg = QVariant::fromValue(QDBusUnixFileDescriptor());
        const QVariant fenceArg = QVariant::fromValue(QDBusUnixFileDescriptor());
#else
        const QVariant fdArg = QVariant(-1);
        const QVariant fenceArg = QVariant(-1);
#endif
        transport.callAsync(this, QString(Interface::Overlay), QStringLiteral("setWindowThumbnailDmabuf"),
                            {QStringLiteral("{33333333-3333-3333-3333-333333333333}"), 64, 64, uint{0x34325241},
                             qulonglong{0}, uint{256}, uint{0}, fdArg, fenceArg},
                            [&dmabufFdReply, &dmabufFdCalled](const TransportReply& r) {
                                dmabufFdCalled = true;
                                dmabufFdReply = r;
                            });

        QCoreApplication::processEvents();

        QVERIFY(loadedValue.isValid());
        QVERIFY(!unknownCalled);
        QVERIFY(tilingEnabled.ok);
        QVERIFY(scrollingScreens.ok);
        QVERIFY(autotileAlgo.ok);
        QVERIFY(!autotileAlgo.argAt<QString>(0).isEmpty());

        QVERIFY(unknownPropCalled);
        QVERIFY(!unknownProp.ok);
        QCOMPARE(unknownProp.errorName, QStringLiteral("org.freedesktop.DBus.Error.UnknownProperty"));

        QVERIFY(introspectReply.ok);

        QVERIFY(unknownMethodCalled);
        QVERIFY(!unknownMethod.ok);
        QVERIFY(unknownMethod.isUnknownMethod());

        QVERIFY(badArgsCalled);
        QVERIFY(!badArgs.ok);
        QVERIFY(!badArgs.isUnknownMethod());
        QCOMPARE(badArgs.errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        QVERIFY(extraArgsCalled);
        QVERIFY(!extraArgs.ok);
        QCOMPARE(extraArgs.errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        QVERIFY(wrongTypeCalled);
        QVERIFY(!wrongTypeArgs.ok);
        QCOMPARE(wrongTypeArgs.errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        QVERIFY(negUnsignedCalled);
        QVERIFY(!negUnsignedArgs.ok);
        QCOMPARE(negUnsignedArgs.errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));

        QVERIFY(dmabufFdCalled);
        QVERIFY(dmabufFdReply.ok);
        QCOMPARE(dmabufFdReply.argAt<bool>(0, true), false);
        // The second answer, notReady, is false: an invalid buffer is a
        // refusal.
        QCOMPARE(dmabufFdReply.count(), 2);
        QCOMPARE(dmabufFdReply.argAt<bool>(1, true), false);
    }

    /// A daemon that does not know yet whether it can import answers a valid
    /// dma-buf thumbnail with {accepted=false, notReady=true}, and imports
    /// nothing. The transport gives both answers, as the bus does.
    void dmabufThumbnailNotReadyDispatch()
    {
        auto host = std::make_unique<NotReadyPresentationHost>();
        NotReadyPresentationHost* rawHost = host.get();
        auto fixture = createHeadlessRuntime(std::move(host));
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        EnginePlacementTransport transport(fixture.runtime.get());

        const int fd = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
        QVERIFY(fd >= 0);
        const auto closeGuard = qScopeGuard([fd]() {
            ::close(fd);
        });
#ifdef QT_DBUS_LIB
        const QVariant fdArg = QVariant::fromValue(QDBusUnixFileDescriptor(fd));
        const QVariant fenceArg = QVariant::fromValue(QDBusUnixFileDescriptor());
#else
        const QVariant fdArg = QVariant(fd);
        const QVariant fenceArg = QVariant(-1);
#endif
        TransportReply reply;
        bool called = false;
        transport.callAsync(this, QString(Interface::Overlay), QStringLiteral("setWindowThumbnailDmabuf"),
                            {QStringLiteral("{33333333-3333-3333-3333-333333333333}"), 64, 64, uint{0x34325241},
                             qulonglong{0}, uint{256}, uint{0}, fdArg, fenceArg},
                            [&reply, &called](const TransportReply& r) {
                                called = true;
                                reply = r;
                            });
        QCoreApplication::processEvents();

        QVERIFY(called);
        QVERIFY2(reply.ok, qPrintable(reply.errorName));
        QCOMPARE(reply.count(), 2);
        QCOMPARE(reply.argAt<bool>(0, true), false);
        QCOMPARE(reply.argAt<bool>(1, false), true);
        QCOMPARE(rawHost->importCalls, 0);
    }

    /// Snap.windowResizedItselfInZone takes a window id, a width and a height.
    /// The in-process transport answers it, and refuses a wrong count or type
    /// with InvalidArgs, as the bus does.
    void windowResizedItselfInZoneDispatch()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        EnginePlacementTransport transport(fixture.runtime.get());

        const QString method = QStringLiteral("windowResizedItselfInZone");
        const QList<QVariantList> calls{
            {QStringLiteral("app|w"), 400, 300},
            {QStringLiteral("app|w"), 400},
            {QStringLiteral("app|w"), 400, 300, 1},
            {QStringLiteral("app|w"), QStringLiteral("400"), 300},
        };
        QList<TransportReply> replies(calls.size());
        QList<bool> answered(calls.size(), false);
        for (qsizetype n = 0; n < calls.size(); ++n) {
            transport.callAsync(this, QString(Interface::Snap), method, calls.at(n),
                                [&replies, &answered, n](const TransportReply& r) {
                                    answered[n] = true;
                                    replies[n] = r;
                                });
        }
        QCoreApplication::processEvents();

        QCOMPARE(answered, QList<bool>(calls.size(), true));
        QVERIFY2(replies.at(0).ok, qPrintable(replies.at(0).errorName));
        for (qsizetype n = 1; n < calls.size(); ++n) {
            QVERIFY(!replies.at(n).ok);
            QVERIFY(!replies.at(n).isUnknownMethod());
            QCOMPARE(replies.at(n).errorName, QStringLiteral("org.freedesktop.DBus.Error.InvalidArgs"));
        }
    }

    void multiOutParamsAndScreenDispatchAndSignals()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });

        EnginePlacementTransport transport(fixture.runtime.get());
        SignalRecorder recorder;
        QVERIFY(transport.connectSignal(QString(Interface::Screen), QStringLiteral("screenAdded"), &recorder,
                                        SLOT(onScreenAdded(QString))));
        QVERIFY(transport.connectSignal(QString(Interface::Screen), QStringLiteral("availableGeometryChanged"),
                                        &recorder, SLOT(onAvailableGeometryChanged(QString))));

        const QString winId = QStringLiteral("{22222222-2222-2222-2222-222222222222}");
        const QString screenA = QStringLiteral("Acme:DisplayA:1001");
        const QString screenB = QStringLiteral("Acme:DisplayB:2002");

        // Adding a new physical screen relays Screen.screenAdded(QString) with the effective screen ID.
        fixture.screenSource->addScreen(PhysicalScreen{
            .name = QStringLiteral("HDMI-A-1"),
            .identifier = QStringLiteral("Acme:DisplayC:3003"),
            .geometry = QRect(4480, 0, 1920, 1080),
            .qscreen = nullptr,
        });

        // Store pre-tile geometry then read back all 5 positional out values.
        transport.sendOneWay(QString(Interface::WindowTracking), QStringLiteral("storePreTileGeometry"),
                             {winId, 120, 140, 900, 650, screenA, true});
        TransportReply preTileReply;
        transport.callAsync(this, QString(Interface::WindowTracking), QStringLiteral("getValidatedPreTileGeometry"),
                            {winId}, [&preTileReply](const TransportReply& r) {
                                preTileReply = r;
                            });

        // Snap.resolveWindowRestore returns 5 positional out values.
        TransportReply restoreReply;
        transport.callAsync(this, QString(Interface::Snap), QStringLiteral("resolveWindowRestore"),
                            {winId, screenA, false, 0}, [&restoreReply](const TransportReply& r) {
                                restoreReply = r;
                            });

        // Screen dispatch: primary override, available geometry, pixel size, virtual screen config.
        transport.sendOneWay(QString(Interface::Screen), QStringLiteral("setPrimaryScreenFromKWin"),
                             {QStringLiteral("DP-2")});
        transport.sendOneWay(QString(Interface::Screen), QStringLiteral("setAvailableGeometryFromKWin"),
                             {QStringLiteral("DP-1"), 0, 40, 2560, 1400});
        transport.sendOneWay(QString(Interface::Screen), QStringLiteral("setPixelSizeFromKWin"),
                             {QStringLiteral("DP-1"), 2560, 1440});

        TransportReply primaryReply;
        TransportReply availReply;
        TransportReply vsConfigReply;
        transport.callAsync(this, QString(Interface::Screen), QStringLiteral("getPrimaryScreen"), {},
                            [&primaryReply](const TransportReply& r) {
                                primaryReply = r;
                            });
        transport.callAsync(this, QString(Interface::Screen), QStringLiteral("getAvailableGeometry"), {screenA},
                            [&availReply](const TransportReply& r) {
                                availReply = r;
                            });
        transport.callAsync(this, QString(Interface::Screen), QStringLiteral("getVirtualScreenConfig"), {screenA},
                            [&vsConfigReply](const TransportReply& r) {
                                vsConfigReply = r;
                            });

        QCoreApplication::processEvents();

        QCOMPARE(recorder.addedScreens, QStringList{QStringLiteral("Acme:DisplayC:3003")});
        QVERIFY(recorder.availChangedScreens.contains(screenA));

        QVERIFY(preTileReply.ok);
        QCOMPARE(preTileReply.count(), 5);
        QCOMPARE(preTileReply.argAt<bool>(0), true);
        QCOMPARE(preTileReply.argAt<int>(1), 120);
        QCOMPARE(preTileReply.argAt<int>(2), 140);
        QCOMPARE(preTileReply.argAt<int>(3), 900);
        QCOMPARE(preTileReply.argAt<int>(4), 650);

        QVERIFY(restoreReply.ok);
        QCOMPARE(restoreReply.count(), 5);

        QVERIFY(primaryReply.ok);
        QCOMPARE(primaryReply.argAt<QString>(0), screenB);

        QVERIFY(availReply.ok);
        QCOMPARE(availReply.argAt<QRect>(0), QRect(0, 40, 2560, 1400));

        QVERIFY(vsConfigReply.ok);
        const QJsonDocument doc = QJsonDocument::fromJson(vsConfigReply.argAt<QString>(0).toUtf8());
        QVERIFY(doc.isObject());
        QCOMPARE(doc.object().value(QStringLiteral("physicalScreenId")).toString(), screenA);
        QCOMPARE(fixture.runtime->screenManager()->pendingPixelSize(QStringLiteral("DP-1")),
                 std::optional<QSize>(QSize(2560, 1440)));

        // Clearing pixel size with 0x0 clears pendingPixelSize.
        transport.sendOneWay(QString(Interface::Screen), QStringLiteral("setPixelSizeFromKWin"),
                             {QStringLiteral("DP-1"), 0, 0});
        QVERIFY(!fixture.runtime->screenManager()->pendingPixelSize(QStringLiteral("DP-1")).has_value());
    }

    void signalDeduplicationDisconnectAndRuntimeStopDetaches()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();

        EnginePlacementTransport transport(fixture.runtime.get());
        SignalRecorder recorder;

        // Duplicate connectSignal must not duplicate deliveries.
        QVERIFY(transport.connectSignal(QString(Interface::CompositorBridge), QStringLiteral("modifierStateChanged"),
                                        &recorder, SLOT(onModifierStateChanged(int, int))));
        QVERIFY(transport.connectSignal(QString(Interface::CompositorBridge), QStringLiteral("modifierStateChanged"),
                                        &recorder, SLOT(onModifierStateChanged(int, int))));

        transport.sendOneWay(QString(Interface::CompositorBridge), QStringLiteral("reportModifierState"), {4, 1});
        QCoreApplication::processEvents();
        QCOMPARE(recorder.events.size(), 1);
        QCOMPARE(recorder.lastModifiers, 4);
        QCOMPARE(recorder.lastButtons, 1);

        // Disconnect stops further deliveries.
        transport.disconnectSignal(QString(Interface::CompositorBridge), QStringLiteral("modifierStateChanged"),
                                   &recorder, SLOT(onModifierStateChanged(int, int)));
        transport.sendOneWay(QString(Interface::CompositorBridge), QStringLiteral("reportModifierState"), {8, 2});
        QCoreApplication::processEvents();
        QCOMPARE(recorder.events.size(), 1);

        // Pending queued reply before runtime->stop() is suppressed when servicesClosing detaches the transport.
        bool lateCallbackRan = false;
        transport.callAsync(this, QString(Interface::WindowTracking), QStringLiteral("getSnappedWindows"), {},
                            [&lateCallbackRan](const TransportReply&) {
                                lateCallbackRan = true;
                            });
        fixture.runtime->stop();
        QVERIFY(transport.isDetached());
        QCoreApplication::processEvents();
        QVERIFY(!lateCallbackRan);

        // Calls made after detach() deliver a queued ServiceUnknown error and connectSignal returns false.
        QVERIFY(!transport.connectSignal(QString(Interface::CompositorBridge), QStringLiteral("modifierStateChanged"),
                                         &recorder, SLOT(onModifierStateChanged(int, int))));
        bool detachedReplyRan = false;
        TransportReply detachedReply;
        transport.callAsync(this, QString(Interface::WindowTracking), QStringLiteral("getSnappedWindows"), {},
                            [&detachedReplyRan, &detachedReply](const TransportReply& r) {
                                detachedReplyRan = true;
                                detachedReply = r;
                            });
        QVERIFY(!detachedReplyRan);
        QCoreApplication::processEvents();
        QVERIFY(detachedReplyRan);
        QVERIFY(!detachedReply.ok);
        QCOMPARE(detachedReply.errorName, QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown"));

        // Null runtime starts detached and delivers a queued ServiceUnknown error on callAsync().
        EnginePlacementTransport nullTransport(nullptr);
        QVERIFY(nullTransport.isDetached());
        nullTransport.sendOneWay(QString(Interface::WindowTracking), QStringLiteral("getSnappedWindows"), {});
        bool nullReplyRan = false;
        TransportReply nullReply;
        nullTransport.callAsync(this, QString(Interface::WindowTracking), QStringLiteral("getSnappedWindows"), {},
                                [&nullReplyRan, &nullReply](const TransportReply& r) {
                                    nullReplyRan = true;
                                    nullReply = r;
                                });
        QCoreApplication::processEvents();
        QVERIFY(nullReplyRan);
        QVERIFY(!nullReply.ok);
        QCOMPARE(nullReply.errorName, QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown"));
    }

    /// A tile goes to the slot at the release, not to the one of the last report. Without a trigger, only a drop proxy
    /// moves a tile, so a release outside of it floats the window.
    void dropOfATileUsesThePositionOfTheRelease_data()
    {
        QTest::addColumn<bool>("isAlwaysActive");
        QTest::addColumn<QPoint>("reported");
        QTest::newRow("report in another slot") << true << QPoint(300, 700);
        QTest::newRow("report on the picture") << true << QPoint(20, 25);
        QTest::newRow("report on the picture, no trigger") << false << QPoint(20, 25);
    }
    void dropOfATileUsesThePositionOfTheRelease()
    {
        QFETCH(const bool, isAlwaysActive);
        QFETCH(const QPoint, reported);
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        EnginePlacementTransport transport(fixture.runtime.get());
        const auto call = [&](const QString& iface, const QString& method, const QVariantList& args) {
            TransportReply reply;
            transport.callAsync(this, iface, method, args, [&reply](const TransportReply& r) {
                reply = r;
            });
            QCoreApplication::processEvents();
            return reply;
        };
        const QString screen = QStringLiteral("Acme:DisplayA:1001");
        QVariantList triggers;
        if (isAlwaysActive) {
            triggers.append(
                QVariantMap{{QStringLiteral("modifier"), int(PhosphorEngineRuntime::DragModifier::AlwaysActive)},
                            {QStringLiteral("mouseButton"), 0}});
        }
        fixture.runtime->settings()->setAutotileDragInsertTriggers(triggers);
        fixture.runtime->settings()->setAutotileDragBehavior(PhosphorTiles::AutotileDragBehavior::Float);
        auto* const layouts = fixture.runtime->layoutService();
        layouts->setAssignmentEntry(screen, 1, QString(), 1, QString(), QStringLiteral("master-stack"));
        layouts->applyAssignmentChanges();
        QCoreApplication::processEvents();
        const QString tag = QUuid::createUuid().toString(QUuid::Id128).left(8);
        QStringList windows;
        for (const QString& name : {QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}) {
            windows.append(QStringLiteral("win-slot-%1-%2").arg(tag, name));
            QVERIFY(
                call(QString(Interface::Tiling), QStringLiteral("windowOpened"), {windows.last(), screen, 0, 0}).ok);
        }
        const auto order = [&] {
            QStringList ids;
            const QJsonArray tiles =
                QJsonDocument::fromJson(call(QString(Interface::Tiling), QStringLiteral("currentTilesJson"), {screen})
                                            .argAt<QString>(0)
                                            .toUtf8())
                    .array();
            for (const QJsonValue& tile : tiles) {
                ids.append(tile.toObject().value(QStringLiteral("windowId")).toString());
            }
            return ids;
        };
        const QStringList before = order();
        QCOMPARE(before.size(), 3);
        const QString window = before.first();
        // The first cell of the picture is the slot of the window.
        const QJsonObject picture{{QStringLiteral("rect"), QJsonArray{0, 0, 100, 50}},
                                  {QStringLiteral("cells"),
                                   QJsonArray{QJsonObject{{QStringLiteral("id"), window},
                                                          {QStringLiteral("rect"), QJsonArray{0, 0, 45, 50}}}}}};
        QVERIFY(call(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"),
                     {screen, QString::fromUtf8(QJsonDocument(picture).toJson(QJsonDocument::Compact))})
                    .ok);
        const int button = int(Qt::LeftButton);
        QVERIFY(call(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                     {window, 0, 0, 1200, 1400, screen, button})
                    .ok);
        QVERIFY(call(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                     {window, reported.x(), reported.y(), 0, button})
                    .ok);
        const auto outcome =
            call(QString(Interface::WindowDrag), QStringLiteral("endDrag"), {window, 2300, 1300, 0, 0, false})
                .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(outcome.action,
                 isAlwaysActive ? PhosphorProtocol::DragOutcome::NoOp : PhosphorProtocol::DragOutcome::ApplyFloat);
        QCOMPARE(order(), isAlwaysActive ? (QStringList{before.at(1), before.at(2), window}) : before);
    }

    /// The list of tiles keeps the window that the user holds, and the batch that moves windows leaves it out.
    void aHeldTileStaysInTheListOfTiles()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        const QString screen = QStringLiteral("Acme:DisplayA:1001");
        const QString next = QStringLiteral("Acme:DisplayB:2002");
        auto* const layouts = fixture.runtime->layoutService();
        for (const QString& name : {screen, next}) {
            layouts->setAssignmentEntry(name, 1, QString(), 1, QString(), QStringLiteral("master-stack"));
        }
        layouts->applyAssignmentChanges();
        QCoreApplication::processEvents();
        auto* const tiling = fixture.runtime->tilingService();
        auto* const engine = fixture.runtime->autotileEngine();
        const auto tiles = [&tiling](const QString& name) {
            QStringList ids;
            QList<std::pair<QRect, bool>> places;
            const QJsonArray list = QJsonDocument::fromJson(tiling->currentTilesJson(name).toUtf8()).array();
            for (const QJsonValue& value : list) {
                ids.append(value[QStringLiteral("windowId")].toString());
                places.append({QRect(value[QStringLiteral("x")].toInt(), value[QStringLiteral("y")].toInt(),
                                     value[QStringLiteral("width")].toInt(), value[QStringLiteral("height")].toInt()),
                               value[QStringLiteral("monocle")].toBool()});
            }
            return std::pair(ids, places);
        };
        const QString tag = QUuid::createUuid().toString(QUuid::Id128).left(8);
        const QString held = QStringLiteral("win-held-%1-a").arg(tag);
        const QString other = QStringLiteral("win-held-%1-b").arg(tag);
        for (const QString& window : {held, other}) {
            tiling->windowOpened(window, screen, 0, 0);
        }
        QCoreApplication::processEvents();
        const auto [order, places] = tiles(screen);
        QCOMPARE(order, (QStringList{held, other}));

        QSignalSpy batches(tiling, &PhosphorEngineRuntime::TilingService::windowsTileRequested);
        engine->setInteractiveDragWindow(held);
        QVERIFY(engine->beginDragInsertPreview(held, screen));
        engine->updateDragInsertPreview({.primary = 1});
        QCoreApplication::processEvents();
        QCOMPARE(tiles(screen), std::pair(QStringList({other, held}), places));
        QVERIFY(!batches.isEmpty());

        // The user cancels the drag after the preview ended. No layout follows.
        engine->cancelDragInsertPreview(true);
        QCoreApplication::processEvents();
        engine->setInteractiveDragWindow(QString());
        QCoreApplication::processEvents();
        QCOMPARE(tiles(screen), std::pair(QStringList({held, other}), places));
        engine->setInteractiveDragWindow(held);

        // Alone on the next screen. The screen that it left does not have it any more.
        QVERIFY(engine->beginDragInsertPreview(held, next));
        QCoreApplication::processEvents();
        QCOMPARE(tiles(next).first, QStringList{held});
        QCOMPARE(tiles(screen).first, QStringList{other});
        for (const auto& batch : std::as_const(batches)) {
            for (const auto& entry : batch.first().value<PhosphorProtocol::TileRequestList>()) {
                QVERIFY(entry.windowId != held);
            }
        }

        engine->setInteractiveDragWindow(QString());
        engine->commitDragInsertPreview();
        QCoreApplication::processEvents();
        QCOMPARE(tiles(next).first, QStringList{held});
        QCOMPARE(batches.last().first().value<PhosphorProtocol::TileRequestList>().size(), 1);
    }

    void aScreenWithoutTilesHasAnEmptyList_data()
    {
        QTest::addColumn<QString>("step");
        for (const char* const step :
             {"next screen", "next screen scrolls", "floats on a screen with zones", "floats"}) {
            QTest::newRow(step) << QString::fromLatin1(step);
        }
    }
    /// A layout without tiles sends no batch, so the last one still has the window. A picture of the screen must not
    /// show it, because a drop on its cell has no target.
    void aScreenWithoutTilesHasAnEmptyList()
    {
        QFETCH(const QString, step);
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        const QString screen = QStringLiteral("Acme:DisplayA:1001");
        const QString next = QStringLiteral("Acme:DisplayB:2002");
        auto* const layouts = fixture.runtime->layoutService();
        for (const QString& name : {screen, next}) {
            const bool scrolls = name == next && step == QLatin1String("next screen scrolls");
            const bool snaps = name == next && step == QLatin1String("floats on a screen with zones");
            layouts->setAssignmentEntry(name, 1, QString(), scrolls ? 2 : (snaps ? 0 : 1), QString(),
                                        scrolls || snaps ? QString() : QStringLiteral("master-stack"));
        }
        layouts->applyAssignmentChanges();
        QCoreApplication::processEvents();
        auto* const tiling = fixture.runtime->tilingService();
        auto* const engine = fixture.runtime->autotileEngine();
        const auto has = [&tiling](const QString& name, const QString& window) {
            return tiling->currentTilesJson(name).contains(window);
        };
        const QString window = QStringLiteral("win-last-%1").arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
        tiling->windowOpened(window, screen, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(has(screen, window));

        if (step == QLatin1String("next screen")) {
            QVERIFY(engine->beginDragInsertPreview(window, next));
            engine->commitDragInsertPreview();
        } else if (step == QLatin1String("next screen scrolls")) {
            PhosphorEngine::IPlacementEngine::HandoffContext handoff;
            handoff.windowId = window;
            handoff.toScreenId = next;
            engine->handoffRelease(window);
            fixture.runtime->scrollEngine()->handoffReceive(handoff);
        } else if (step == QLatin1String("floats on a screen with zones")) {
            fixture.runtime->windowTracker()->setWindowFloatingForScreen(window, next, true);
        } else {
            engine->setWindowFloat(window, true);
        }
        QCoreApplication::processEvents();
        QCOMPARE(has(next, window), step.startsWith(QLatin1String("next screen")));
        QCOMPARE(tiling->currentTilesJson(screen), QStringLiteral("[]"));
    }

    /// Scrolling takes the held column out of its strip until the drop. A picture that is drawn again keeps its cell.
    void aHeldColumnStaysInTheListOfTiles()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        const QString screen = QStringLiteral("Acme:DisplayA:1001");
        auto* const layouts = fixture.runtime->layoutService();
        layouts->setAssignmentEntry(screen, 1, QString(), 2, QString(), QString());
        layouts->applyAssignmentChanges();
        QCoreApplication::processEvents();
        auto* const tiling = fixture.runtime->tilingService();
        auto* const engine = fixture.runtime->scrollEngine();
        const QString tag = QUuid::createUuid().toString(QUuid::Id128).left(8);
        const QString first = QStringLiteral("win-column-%1-a").arg(tag);
        const QString held = QStringLiteral("win-column-%1-b").arg(tag);
        for (const QString& window : {first, held}) {
            tiling->windowOpened(window, screen, 0, 0);
        }
        QCoreApplication::processEvents();
        QVERIFY(tiling->currentTilesJson(screen).contains(held));

        QSignalSpy batches(tiling, &PhosphorEngineRuntime::TilingService::windowsTileRequested);
        engine->setInteractiveDragWindow(held);
        fixture.runtime->windowTracker()->setInteractiveDragWindow(held);
        QVERIFY(engine->beginDragInsertPreview(held, screen));
        QCoreApplication::processEvents();
        QVERIFY(batches.isEmpty());
        QVERIFY(tiling->currentTilesJson(screen).contains(held));
        engine->setInteractiveDragWindow(QString());
        fixture.runtime->windowTracker()->setInteractiveDragWindow(QString());
        engine->cancelDragInsertPreview();
    }

    /// The release gives the last position. The report before it can be missing or be from another place.
    void dropUsesThePositionOfTheRelease_data()
    {
        QTest::addColumn<bool>("isAlwaysActive"); ///< Each drag shows the zones, without a key
        QTest::addColumn<bool>("spans"); ///< The left button paints zones
        QTest::addColumn<bool>("isFromTiling"); ///< The drag starts on the other screen, which tiles
        QTest::addColumn<QPoint>("reported"); ///< The last position before the release, or a null point for none
        QTest::addColumn<QPoint>("released");
        QTest::addColumn<bool>("isCancelled");
        QTest::addColumn<int>("zone"); ///< -1 for no zone
        QTest::addColumn<QString>("escape"); ///< What the user presses before the release. The zones then need a key.
        const QString none;
        const QPoint left(20, 25);
        const QPoint right(75, 25);
        const QPoint gap(50, 25);
        const QPoint outside(400, 400);
        QTest::newRow("picture, no report") << false << false << false << QPoint() << right << false << 1 << none;
        QTest::newRow("picture, report outside") << false << false << false << outside << right << false << 1 << none;
        QTest::newRow("picture, report in another cell")
            << false << false << false << left << right << false << 1 << none;
        QTest::newRow("picture, report in the same cell")
            << false << false << false << right << right << false << 1 << none;
        QTest::newRow("picture, released between the cells")
            << false << false << false << right << gap << false << -1 << none;
        QTest::newRow("picture, released outside")
            << false << false << false << right << outside << false << -1 << none;
        QTest::newRow("picture, canceled") << false << false << false << outside << right << true << -1 << none;
        QTest::newRow("zone, report in another zone")
            << true << false << false << QPoint(300, 700) << QPoint(2300, 700) << false << 1 << none;
        QTest::newRow("picture, report in a zone")
            << true << false << false << QPoint(300, 700) << right << false << 1 << none;
        // A painted zone goes before the picture, as in a report.
        QTest::newRow("painted zone, released on the picture")
            << true << true << false << QPoint(300, 700) << right << false << 0 << none;
        const QPoint tiled(2800, 500);
        QTest::newRow("from tiling to the picture, no report")
            << false << false << true << QPoint() << right << false << 1 << none;
        QTest::newRow("from tiling to the picture") << false << false << true << tiled << right << false << 1 << none;
        QTest::newRow("from tiling to a zone")
            << true << false << true << tiled << QPoint(2300, 700) << false << 1 << none;
        // The window lies across both screens.
        QTest::newRow("from tiling, a click on the part in a zone")
            << true << false << true << QPoint() << QPoint(2400, 700) << false << -1 << none;
        QTest::newRow("from tiling to no zone") << false << false << true << tiled << outside << false << -1 << none;
        QTest::newRow("from tiling to a zone, after Escape")
            << true << false << true << tiled << QPoint(2300, 700) << false << -1 << QStringLiteral("Escape");
        QTest::newRow("from tiling to a zone, after Escape and the key again")
            << true << false << true << tiled << QPoint(2300, 700) << false << 1 << QStringLiteral("key again");
        // The key then starts the insert on the tiling screen again.
        QTest::newRow("from tiling to a zone, after Escape and the key of both again")
            << true << false << true << tiled << QPoint(2300, 700) << false << 1 << QStringLiteral("key of both again");
        QTest::newRow("from tiling to a zone, after Escape and the key up")
            << true << false << true << tiled << QPoint(2300, 700) << false << -1 << QStringLiteral("key up");
    }
    void dropUsesThePositionOfTheRelease()
    {
        QFETCH(const bool, isAlwaysActive);
        QFETCH(const bool, spans);
        QFETCH(const bool, isFromTiling);
        QFETCH(const QPoint, reported);
        QFETCH(const QPoint, released);
        QFETCH(const bool, isCancelled);
        QFETCH(const int, zone);
        QFETCH(const QString, escape);
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        EnginePlacementTransport transport(fixture.runtime.get());
        const QString screen = QStringLiteral("Acme:DisplayA:1001");
        const auto drag = [&](const QString& method, const QVariantList& args) {
            TransportReply reply;
            transport.callAsync(this, QString(Interface::WindowDrag), method, args, [&reply](const TransportReply& r) {
                reply = r;
            });
            QCoreApplication::processEvents();
            return reply;
        };
        QVariantList triggers;
        if (isAlwaysActive) {
            triggers.append(QVariantMap{{QStringLiteral("modifier"),
                                         int(escape.isEmpty() ? PhosphorEngineRuntime::DragModifier::AlwaysActive
                                                              : PhosphorEngineRuntime::DragModifier::Shift)},
                                        {QStringLiteral("mouseButton"), 0}});
        }
        fixture.runtime->settings()->setDragActivationTriggers(triggers);
        if (escape == QStringLiteral("key of both again")) {
            fixture.runtime->settings()->setAutotileDragInsertTriggers(triggers);
        }
        if (spans) {
            fixture.runtime->settings()->setZoneSpanEnabled(true);
            fixture.runtime->settings()->setZoneSpanTriggers(
                {QVariantMap{{QStringLiteral("modifier"), 0}, {QStringLiteral("mouseButton"), int(Qt::LeftButton)}}});
        }
        auto* const layouts = fixture.runtime->layoutService();
        const QString layout = layouts->createLayout(QStringLiteral("ReleaseColumns"), QStringLiteral("columns"));
        QVERIFY(!layout.isEmpty());
        layouts->setAssignmentEntry(screen, 1, QString(), 0, layout, QString());
        const QString other = QStringLiteral("Acme:DisplayB:2002");
        if (isFromTiling) {
            layouts->setAssignmentEntry(other, 1, QString(), 1, QString(), QStringLiteral("master-stack"));
        }
        layouts->applyAssignmentChanges();
        QCoreApplication::processEvents();
        const QJsonArray zones = QJsonDocument::fromJson(layouts->getLayout(layout).toUtf8())
                                     .object()
                                     .value(QStringLiteral("zones"))
                                     .toArray();
        // The first and the last column
        QCOMPARE(zones.size(), 3);
        const QStringList ids{zones.at(0).toObject().value(QStringLiteral("id")).toString(),
                              zones.at(2).toObject().value(QStringLiteral("id")).toString()};
        const auto cell = [&](int index) {
            return QJsonObject{{QStringLiteral("id"), ids.at(index)},
                               {QStringLiteral("rect"), QJsonArray{index * 55, 0, 45, 50}}};
        };
        const QJsonObject picture{{QStringLiteral("rect"), QJsonArray{0, 0, 100, 50}},
                                  {QStringLiteral("cells"), QJsonArray{cell(0), cell(1)}}};
        QVERIFY(drag(QStringLiteral("registerDropProxy"),
                     {screen, QString::fromUtf8(QJsonDocument(picture).toJson(QJsonDocument::Compact))})
                    .ok);

        const QString window = QStringLiteral("win-release-") + QUuid::createUuid().toString(QUuid::Id128).left(8);
        const int button = int(Qt::LeftButton);
        if (isFromTiling) {
            const auto begun = drag(QStringLiteral("beginDrag"), {window, 2300, 400, 1200, 800, other, button});
            QCOMPARE(begun.argAt<PhosphorProtocol::DragPolicy>(0).bypassReason,
                     PhosphorProtocol::DragBypassReason::EngineOwnedScreen);
        } else {
            QVERIFY(drag(QStringLiteral("beginDrag"), {window, 400, 400, 600, 400, screen, button}).ok);
        }
        if (!reported.isNull()) {
            QVERIFY(drag(QStringLiteral("updateDragCursor"), {window, reported.x(), reported.y(), 0, button}).ok);
        }
        int keys = 0;
        if (!escape.isEmpty()) {
            const auto report = [&](int modifiers) {
                keys = modifiers;
                return drag(QStringLiteral("updateDragCursor"), {window, reported.x(), reported.y(), modifiers, button})
                    .ok;
            };
            QVERIFY(report(int(Qt::ShiftModifier)));
            QVERIFY(drag(QStringLiteral("cancelSnap"), {}).ok);
            QVERIFY(report(escape == QStringLiteral("Escape") ? int(Qt::ShiftModifier) : 0));
            if (escape != QStringLiteral("key up")) {
                QVERIFY(report(int(Qt::ShiftModifier)));
            }
        }
        const auto outcome = drag(QStringLiteral("endDrag"), {window, released.x(), released.y(), keys, 0, isCancelled})
                                 .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(outcome.action == PhosphorProtocol::DragOutcome::ApplySnap, zone >= 0);
        if (isCancelled) {
            // The release does not start the snap of a drag that never had one.
            QCOMPARE(outcome.action, PhosphorProtocol::DragOutcome::NoOp);
        }
        if (zone >= 0) {
            QCOMPARE(outcome.zoneId, ids.at(zone));
        } else if (isFromTiling) {
            // A click stays on the tiling screen.
            QCOMPARE(outcome.action,
                     reported.isNull() ? PhosphorProtocol::DragOutcome::ApplyFloat
                                       : PhosphorProtocol::DragOutcome::NoOp);
        }
    }

    /// A quick drag to another screen can end before a report comes from there. The window then gets the same place as
    /// after a slow drag, which gives a report there.
    void dropOnAnotherTilingScreen_data()
    {
        QTest::addColumn<int>("from"); ///< The mode of the screen where the drag starts
        QTest::addColumn<int>("to");
        QTest::addColumn<QString>("insert"); ///< What inserts a dragged window
        QTest::addColumn<QString>("activate"); ///< What shows the zones for a dragged window
        QTest::addColumn<bool>("isSnapped"); ///< The window has a zone at the start
        QTest::addColumn<QString>("before"); ///< What the screen of the start reports
        QTest::addColumn<int>("keys"); ///< The keys of these reports
        QTest::addColumn<bool>("isInserted");
        const int snapping = 0;
        const int tiling = 1;
        const int scrolling = 2;
        const int shift = int(Qt::ShiftModifier);
        const QString always = QStringLiteral("always");
        const QString key = QStringLiteral("key");
        const QString toggle = QStringLiteral("toggle");
        const QString reorder = QStringLiteral("reorder");
        const QString none;
        const QString report = QStringLiteral("report");
        const QString escape = QStringLiteral("Escape");
        const QString click = QStringLiteral("click");
        const QString back = QStringLiteral("back");
        const QString proxy = QStringLiteral("proxy");
        const auto row = [](const QByteArray& name, int from, int to, const QString& insert, const QString& activate,
                            bool isSnapped, const QString& before, int keys, bool isInserted) {
            QTest::newRow(name.constData())
                << from << to << insert << activate << isSnapped << before << keys << isInserted;
        };
        row("tiling to tiling", tiling, tiling, always, none, false, report, 0, true);
        row("tiling to tiling, no report", tiling, tiling, always, none, false, none, 0, true);
        row("tiling to tiling, reorder", tiling, tiling, reorder, none, false, report, 0, true);
        row("tiling to tiling, with the key", tiling, tiling, key, none, false, report, shift, true);
        row("tiling to scrolling", tiling, scrolling, always, none, false, report, 0, true);
        row("scrolling to tiling", scrolling, tiling, always, none, false, report, 0, true);
        row("snapping to tiling", snapping, tiling, always, none, false, report, 0, true);
        row("snapping to tiling, no report", snapping, tiling, always, none, false, none, 0, true);
        row("snapping to tiling, with the key", snapping, tiling, key, none, false, report, shift, true);
        row("snapping to tiling, with zones", snapping, tiling, always, always, false, report, 0, true);
        row("snapping to tiling, from a zone", snapping, tiling, always, none, true, report, 0, true);
        row("snapping to scrolling", snapping, scrolling, always, none, false, report, 0, true);
        row("tiling and back over snapping", tiling, tiling, always, none, false, back, 0, true);
        // The proxy has a cell for the main window.
        row("snapping to tiling, on a proxy", snapping, tiling, none, none, true, proxy, 0, true);
        // These float.
        // The drag reports from a snapping screen, and ends on the screen where it began.
        row("tiling and back over snapping, no trigger", tiling, tiling, none, none, false, back, 0, false);
        row("snapping to tiling, from a zone, with zones, after Escape", snapping, tiling, always, always, true, escape,
            0, false);
        row("tiling to tiling, no trigger", tiling, tiling, none, none, false, report, 0, false);
        row("tiling to tiling, without the key", tiling, tiling, key, none, false, report, 0, false);
        row("tiling to tiling, kept out", tiling, tiling, always, none, false, report, shift, false);
        row("tiling to tiling, after Escape", tiling, tiling, always, none, false, escape, 0, false);
        row("tiling to tiling, a click", tiling, tiling, always, none, false, click, 0, false);
        row("snapping to tiling, no trigger", snapping, tiling, none, none, false, report, 0, false);
        row("snapping to tiling, after Escape", snapping, tiling, always, none, false, escape, 0, false);
        row("snapping to tiling, a click", snapping, tiling, always, none, false, click, 0, false);
        for (const bool isSnapped : {false, true}) {
            const QByteArray from = isSnapped ? "snapping to tiling, from a zone, " : "snapping to tiling, free, ";
            row(from + "kept out", snapping, tiling, always, none, isSnapped, report, shift, false);
            row(from + "zones without a report", snapping, tiling, none, always, isSnapped, none, 0, false);
            row(from + "zones", snapping, tiling, none, always, isSnapped, report, 0, false);
            row(from + "toggled zones", snapping, tiling, none, toggle, isSnapped, none, 0, false);
        }
    }
    void dropOnAnotherTilingScreen()
    {
        QFETCH(const int, from);
        QFETCH(const int, to);
        QFETCH(const QString, insert);
        QFETCH(const QString, activate);
        QFETCH(const bool, isSnapped);
        QFETCH(const QString, before);
        QFETCH(const int, keys);
        QFETCH(const bool, isInserted);
        const bool isClick = before == QStringLiteral("click");
        const bool isBack = before == QStringLiteral("back");

        struct Result
        {
            QStringList order; ///< The tiles of the target screen, from the left or from the main window
            int action = -1;
            bool isFloating = false;
            QString zone;
            QSize restoredSize; ///< What the end of the drag asks the compositor for
        };
        const auto drag = [&](bool isSlow) -> std::optional<Result> {
            auto fixture = createHeadlessRuntime();
            if (!fixture.runtime->init()) {
                return std::nullopt;
            }
            fixture.runtime->start();
            const auto stopGuard = qScopeGuard([&fixture]() {
                fixture.runtime->stop();
            });
            EnginePlacementTransport transport(fixture.runtime.get());
            bool isOk = true;
            const auto call = [&](const QString& iface, const QString& method, const QVariantList& args) {
                TransportReply reply;
                transport.callAsync(this, iface, method, args, [&reply](const TransportReply& r) {
                    reply = r;
                });
                QCoreApplication::processEvents();
                if (!reply.ok) {
                    qWarning() << method << reply.errorName;
                    isOk = false;
                }
                return reply;
            };
            using PhosphorEngineRuntime::DragModifier;
            const auto triggers = [](const QString& what) {
                const auto trigger = [](DragModifier modifier) {
                    return QVariantMap{{QStringLiteral("modifier"), int(modifier)}, {QStringLiteral("mouseButton"), 0}};
                };
                QVariantList list;
                if (what == QStringLiteral("always")) {
                    // The key then turns it off.
                    list.append(trigger(DragModifier::AlwaysActive));
                }
                if (!what.isEmpty() && what != QStringLiteral("reorder")) {
                    list.append(trigger(DragModifier::Shift));
                }
                return list;
            };
            auto* const settings = fixture.runtime->settings();
            settings->setDragActivationTriggers(triggers(activate));
            settings->setToggleActivation(activate == QStringLiteral("toggle"));
            settings->setAutotileDragInsertTriggers(triggers(insert));
            settings->setScrollingDragInsertTriggers(triggers(insert));
            settings->setAutotileDragBehavior(insert == QStringLiteral("reorder")
                                                  ? PhosphorTiles::AutotileDragBehavior::Reorder
                                                  : PhosphorTiles::AutotileDragBehavior::Float);
            const QString start = QStringLiteral("Acme:DisplayA:1001");
            const QString other = QStringLiteral("Acme:DisplayB:2002");
            const QString target = isBack ? start : other;
            auto* const layouts = fixture.runtime->layoutService();
            const QString layout = layouts->createLayout(QStringLiteral("OtherColumns"), QStringLiteral("columns"));
            const auto assign = [&](const QString& screen, int mode) {
                layouts->setAssignmentEntry(screen, 1, QString(), mode, mode == 0 ? layout : QString(),
                                            mode == 1 ? QStringLiteral("master-stack") : QString());
            };
            assign(start, from);
            assign(other, isBack ? 0 : to);
            layouts->applyAssignmentChanges();
            QCoreApplication::processEvents();

            // Each run has windows of its own, because the engine remembers a window.
            const QString prefix =
                QStringLiteral("win-other-%1-").arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
            const auto open = [&](const QString& name, const QString& screen) {
                (void)call(QString(Interface::Tiling), QStringLiteral("windowOpened"),
                           {QString(prefix + name), screen, 0, 0});
            };
            open(QStringLiteral("a"), target);
            open(QStringLiteral("b"), target);
            const QString window = prefix + QStringLiteral("w");
            if (from != 0) {
                open(QStringLiteral("w"), start);
            } else if (isSnapped) {
                const QString zone = QJsonDocument::fromJson(layouts->getLayout(layout).toUtf8())
                                         .object()
                                         .value(QStringLiteral("zones"))
                                         .toArray()
                                         .at(0)
                                         .toObject()
                                         .value(QStringLiteral("id"))
                                         .toString();
                // The engine snaps only a window that it knows, and gives it its size from before the zone again.
                (void)call(QString(Interface::WindowTracking), QStringLiteral("setWindowMetadata"),
                           {window, QStringLiteral("app"), QStringLiteral("app"), QStringLiteral("App"), QString(), 0,
                            1, QString(), 0, QVariantMap()});
                fixture.runtime->windowTracker()->service()->recordFreeGeometry(window, start,
                                                                                QRect(300, 300, 640, 480), true);
                (void)call(QString(Interface::Snap), QStringLiteral("windowSnapped"), {window, zone, start});
                if (call(QString(Interface::WindowTracking), QStringLiteral("getZoneForWindow"), {window})
                        .argAt<QString>(0)
                    != zone) {
                    qWarning() << "the window has no zone before the drag";
                    return std::nullopt;
                }
            }
            const auto order = [&] {
                QStringList ids;
                const auto append = [&](const QJsonArray& tiles) {
                    for (const QJsonValue& value : tiles) {
                        const QJsonObject tile = value.toObject();
                        if (!tile.value(QStringLiteral("floating")).toBool()) {
                            // A window with metadata has the name of its app before the ID.
                            ids.append(tile.value(QStringLiteral("windowId")).toString().section(prefix, -1));
                        }
                    }
                };
                if (to == 2) {
                    const QJsonArray columns =
                        QJsonDocument::fromJson(fixture.runtime->scrollingService()->stripModelJson(target).toUtf8())
                            .object()
                            .value(QStringLiteral("columns"))
                            .toArray();
                    for (const QJsonValue& column : columns) {
                        append(column.toObject().value(QStringLiteral("tiles")).toArray());
                    }
                } else {
                    append(QJsonDocument::fromJson(
                               call(QString(Interface::Tiling), QStringLiteral("currentTilesJson"), {target})
                                   .argAt<QString>(0)
                                   .toUtf8())
                               .array());
                }
                return ids;
            };
            QStringList others = order();
            others.removeAll(QStringLiteral("w"));
            if (others != QStringList{QStringLiteral("a"), QStringLiteral("b")}) {
                qWarning() << "the tiles before the drag" << order();
                return std::nullopt;
            }

            const int button = int(Qt::LeftButton);
            const auto report = [&](const QPoint& at) {
                (void)call(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                           {window, at.x(), at.y(), keys, button});
            };
            // On the main window, or on the first column
            const QPoint there(isBack ? 240 : 2800, 450);
            const QPoint here(isBack ? 3760 : 1200, 700);
            if (before == QStringLiteral("proxy")) {
                // The coordinates are those of the screen.
                const QJsonArray rect{200, 400, 100, 100};
                const QJsonObject cell{{QStringLiteral("id"), QString(prefix + QStringLiteral("a"))},
                                       {QStringLiteral("rect"), rect}};
                const QJsonObject json{{QStringLiteral("rect"), rect}, {QStringLiteral("cells"), QJsonArray{cell}}};
                (void)call(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"),
                           {target, QString::fromUtf8(QJsonDocument(json).toJson(QJsonDocument::Compact))});
            }
            // For a click, the window lies across both screens.
            (void)call(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                       {window, isClick ? 2000 : 400, 400, 900, 700, start, button});
            if (!before.isEmpty() && !isClick) {
                report(here);
            }
            if (before == QStringLiteral("Escape")) {
                (void)call(QString(Interface::WindowDrag), QStringLiteral("cancelSnap"), {});
                report(here);
            }
            if (isSlow) {
                report(there);
            }
            QSize restoredSize;
            connect(fixture.runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested,
                    this,
                    [&restoredSize, window](const QString& id, int, int, int width, int height, const QString&,
                                            const QString&, bool sizeOnly) {
                        if (id == window && sizeOnly) {
                            restoredSize = QSize(width, height);
                        }
                    });
            // The key goes up just before the button.
            const auto outcome = call(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                                      {window, there.x(), there.y(), 0, 0, false})
                                     .argAt<PhosphorProtocol::DragOutcome>(0);
            if (outcome.action == PhosphorProtocol::DragOutcome::ApplyFloat) {
                // The compositor does this.
                (void)call(QString(Interface::WindowTracking), QStringLiteral("setWindowFloatingForScreen"),
                           {window, target, true});
            }
            QCoreApplication::processEvents();
            Result result;
            result.order = order();
            result.action = int(outcome.action);
            result.restoredSize = restoredSize;
            result.isFloating =
                call(QString(Interface::WindowTracking), QStringLiteral("isWindowFloating"), {window}).argAt<bool>(0);
            result.zone = call(QString(Interface::WindowTracking), QStringLiteral("getZoneForWindow"), {window})
                              .argAt<QString>(0);
            return isOk ? std::optional(result) : std::nullopt;
        };

        const auto quick = drag(false);
        QVERIFY(quick);
        QCOMPARE(quick->order.contains(QStringLiteral("w")), isInserted);
        QCOMPARE(quick->isFloating, !isInserted);
        QCOMPARE(quick->zone, QString());
        if (isInserted) {
            // The engine adds a window at the end first. The release then moves it.
            QVERIFY2(quick->order.last() != QStringLiteral("w"), qPrintable(quick->order.join(u' ')));
        } else if (isSnapped) {
            // After a slow drag, the compositor has this size already.
            QCOMPARE(quick->restoredSize, QSize(640, 480));
        }
        if (!isClick) {
            const auto slow = drag(true);
            QVERIFY(slow);
            QCOMPARE(quick->order, slow->order);
            if (isInserted || from != 0) {
                QCOMPARE(quick->action, slow->action);
            }
            QCOMPARE(quick->isFloating, slow->isFloating);
            QCOMPARE(quick->zone, slow->zone);
        }
    }

    /// A quick drag to another screen ends before a report comes from there. The end is the same as after a slow drag,
    /// which gives a report there, also where the target tiles nothing.
    void quickDropEndsAsASlowOne_data()
    {
        QTest::addColumn<int>("from"); ///< The mode of the screen where the drag starts
        QTest::addColumn<QString>("drag"); ///< "trigger": zones and drag insert have one, "reorder": the tiling setting
        QTest::addColumn<QString>("state"); ///< "zone", "floating", and "old zone" or "old float" from before
        QTest::addColumn<QString>("target");
        const auto rows = [](const QByteArray& name, int from, const char* drag, const char* state) {
            for (const char* const target : {"tiling off", "snapping off", "no snapping", "no layout", "snapping"}) {
                if (from == 0 && qstrcmp(target, "no snapping") == 0) {
                    continue; // A drag cannot start on a snapping screen then.
                }
                QTest::newRow(QByteArray(name + " to " + target).constData())
                    << from << QString::fromLatin1(drag) << QString::fromLatin1(state) << QString::fromLatin1(target);
            }
        };
        rows("tiling", 1, "", "");
        rows("tiling, trigger", 1, "trigger", "");
        rows("tiling, reorder", 1, "reorder", "");
        rows("tiling, floating", 1, "", "floating");
        rows("tiling, old zone", 1, "", "old zone");
        rows("tiling, floating, old zone", 1, "", "floating, old zone");
        rows("tiling, old float", 1, "", "old float");
        rows("tiling, floating, old float", 1, "", "floating, old float");
        rows("scrolling", 2, "", "");
        rows("scrolling, trigger", 2, "trigger", "");
        rows("scrolling, floating", 2, "", "floating");
        rows("scrolling, old zone", 2, "", "old zone");
        rows("scrolling, floating, old zone", 2, "", "floating, old zone");
        rows("scrolling, old float", 2, "", "old float");
        rows("scrolling, floating, old float", 2, "", "floating, old float");
        rows("snapping, free", 0, "", "");
        rows("snapping, free, trigger", 0, "trigger", "");
        rows("snapping, zone", 0, "", "zone");
        rows("snapping, zone, trigger", 0, "trigger", "zone");
    }

    void quickDropEndsAsASlowOne()
    {
        QFETCH(const int, from);
        QFETCH(const QString, drag);
        QFETCH(const QString, state);
        QFETCH(const QString, target);
        const bool hasTrigger = drag == QStringLiteral("trigger");
        const bool isOldZone = state.contains(QStringLiteral("old zone"));
        const bool isOldFloat = state.contains(QStringLiteral("old float"));
        const bool isFloatingAtStart = state.contains(QStringLiteral("floating"));

        struct Result
        {
            QStringList order; ///< The tiles that stay on the first screen
            int action = -1;
            bool isFloating = false;
            bool isAnnouncedFloating = false; ///< What a compositor heard last
            int zone = -1;
            QSize restoredSize;
            int sizeRequests = 0;
            bool isZoneEndTold = false; ///< Both messages: the rules hear one, and a shell the other
            bool isToldFloating = false; ///< The float state in the message for the shell
            bool isSizeAfterAnswer = false; ///< The compositor first ends its own state of the tile.
        };
        // The start of an engine takes most of the time, so all drags of a row use the same one.
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        EnginePlacementTransport transport(fixture.runtime.get());
        auto* const settings = fixture.runtime->settings();
        auto* const layouts = fixture.runtime->layoutService();
        const QString layout = layouts->createLayout(QStringLiteral("SameEnd"), QStringLiteral("columns"));
        settings->setDefaultLayoutId(layout);
        settings->setAutotileDragBehavior(drag == QStringLiteral("reorder")
                                              ? PhosphorTiles::AutotileDragBehavior::Reorder
                                              : PhosphorTiles::AutotileDragBehavior::Float);

        QStringList problems; ///< Each kind of report, with what is wrong after it
        QString problem; ///< In the setup. Qt Test drops the messages of a long run.
        const auto run = [&](const QString& before, bool isSlow) -> std::optional<Result> {
            auto receiver = std::make_unique<QObject>(); // The connections of this drag end with it.
            bool isOk = true;
            bool isAnswered = false;
            const auto call = [&](const QString& iface, const QString& method, const QVariantList& args) {
                TransportReply reply;
                transport.callAsync(this, iface, method, args, [&](const TransportReply& r) {
                    reply = r;
                });
                QCoreApplication::processEvents();
                if (!reply.ok) {
                    problem = method + u' ' + reply.errorName;
                    isOk = false;
                }
                return reply;
            };
            using Mode = PhosphorZones::AssignmentEntry::Mode;
            using Reason = PhosphorProtocol::DragBypassReason;
            const QString start = QStringLiteral("Acme:DisplayA:1001");
            const QString other = QStringLiteral("Acme:DisplayB:2002");
            const bool isEscape = before.startsWith(QStringLiteral("Escape"));
            const auto modifier = isEscape ? PhosphorEngineRuntime::DragModifier::Shift
                                           : PhosphorEngineRuntime::DragModifier::AlwaysActive;
            QVariantList triggers;
            if (hasTrigger) {
                triggers.append(
                    QVariantMap{{QStringLiteral("modifier"), int(modifier)}, {QStringLiteral("mouseButton"), 0}});
            }
            settings->setDragActivationTriggers(triggers);
            settings->setAutotileDragInsertTriggers(triggers);
            settings->setScrollingDragInsertTriggers(triggers);
            // The drag before this one can have changed these.
            settings->setSnappingEnabled(true);
            for (const Mode mode : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
                settings->setDisabledMonitors(mode, {});
            }
            const QString algorithm = QStringLiteral("master-stack");
            const auto assignStart = [&](int mode) {
                layouts->setAssignmentEntry(start, 1, QString(), mode, mode == 0 ? layout : QString(),
                                            mode == 1 ? algorithm : QString());
            };
            assignStart(isOldZone || isOldFloat ? 0 : from);
            Reason reason = Reason::None;
            if (target == QStringLiteral("tiling off")) {
                layouts->setAssignmentEntry(other, 1, QString(), 1, QString(), algorithm);
                // The engine snaps there, because the mode of the screen cannot run.
                settings->setDisabledMonitors(Mode::Autotile, {other});
            } else if (target == QStringLiteral("no layout")) {
                settings->setSuppressDefaultLayoutAssignment(true);
                reason = Reason::LayoutSuppressed;
            } else {
                layouts->setAssignmentEntry(other, 1, QString(), 0, layout, QString());
                if (target == QStringLiteral("snapping off")) {
                    settings->setDisabledMonitors(Mode::Snapping, {other});
                    reason = Reason::ContextDisabled;
                }
            }
            layouts->applyAssignmentChanges();
            QCoreApplication::processEvents();

            const QString prefix =
                QStringLiteral("win-same-%1-").arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
            const QString window = prefix + QStringLiteral("w");
            const std::array<QString, 3> opened{prefix + QStringLiteral("a"), window, prefix + QStringLiteral("b")};
            const auto closeGuard = qScopeGuard([&]() {
                receiver.reset();
                for (const QString& id : opened) {
                    if (!call(QString(Interface::Tiling), QStringLiteral("windowClosed"), {id}).ok) {
                        problems.append(before + QStringLiteral(": a window did not close"));
                    }
                    fixture.runtime->windowTracker()->windowClosed(id, other);
                }
                QCoreApplication::processEvents();
            });
            const QJsonArray zones = QJsonDocument::fromJson(layouts->getLayout(layout).toUtf8())
                                         .object()
                                         .value(QStringLiteral("zones"))
                                         .toArray();
            const auto zoneOf = [&]() {
                const QString id =
                    call(QString(Interface::WindowTracking), QStringLiteral("getZoneForWindow"), {window})
                        .argAt<QString>(0);
                for (int i = 0; i < zones.size(); ++i) {
                    if (zones.at(i).toObject().value(QStringLiteral("id")).toString() == id) {
                        return i;
                    }
                }
                return -1;
            };
            Result result;
            connect(fixture.runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::windowFloatingChanged,
                    receiver.get(), [&result, window](const QString& id, bool isFloating) {
                        // A window with metadata has the name of its app before the ID.
                        if (id.endsWith(window)) {
                            result.isAnnouncedFloating = isFloating;
                        }
                    });
            const QSize ownSize(640, 480);
            // The engine keeps the place of a closed window for the next window of its application.
            const QString app = prefix + QStringLiteral("app");
            const auto storeOwnSize = [&]() {
                (void)call(QString(Interface::WindowTracking), QStringLiteral("setWindowMetadata"),
                           {window, app, app, QStringLiteral("App"), QString(), 0, 1, QString(), 0, QVariantMap()});
                fixture.runtime->windowTracker()->service()->recordFreeGeometry(window, start,
                                                                                QRect(QPoint(300, 300), ownSize), true);
            };
            const auto snapToFirstZone = [&]() {
                (void)call(QString(Interface::Snap), QStringLiteral("windowSnapped"),
                           {window, zones.at(0).toObject().value(QStringLiteral("id")).toString(), start});
            };
            if (from != 0) {
                storeOwnSize();
                if (isOldZone || isOldFloat) {
                    if (isOldZone) {
                        snapToFirstZone();
                    } else {
                        (void)call(QString(Interface::WindowTracking), QStringLiteral("setWindowFloatingForScreen"),
                                   {window, start, true});
                    }
                    assignStart(from);
                    layouts->applyAssignmentChanges();
                    QCoreApplication::processEvents();
                }
                for (const QString& id : opened) {
                    (void)call(QString(Interface::Tiling), QStringLiteral("windowOpened"), {id, start, 0, 0});
                }
                if (isFloatingAtStart) {
                    (void)call(QString(Interface::WindowTracking), QStringLiteral("setWindowFloatingForScreen"),
                               {window, start, true});
                    if (!result.isAnnouncedFloating) {
                        problem = QStringLiteral("the window does not float before the drag");
                        return std::nullopt;
                    }
                }
            } else if (state == QStringLiteral("zone")) {
                storeOwnSize();
                snapToFirstZone();
                if (zoneOf() != 0) {
                    problem = QStringLiteral("the window has no zone before the drag");
                    return std::nullopt;
                }
            }
            if (target == QStringLiteral("no snapping")) {
                // Without snapping, a tiling mode can take the screen, so these are off there.
                settings->setDisabledMonitors(Mode::Autotile, {other});
                settings->setDisabledMonitors(Mode::Scrolling, {other});
                settings->setSnappingEnabled(false);
                reason = Reason::SnappingDisabled;
                QCoreApplication::processEvents();
            }
            if (isOldZone && zoneOf() != 0) {
                problem = QStringLiteral("the window has no zone from before the tiling");
                return std::nullopt;
            }
            if (isOldFloat
                && !PhosphorEngineRuntime::WindowTrackingInternal::snapHoldsOffScreen(
                    fixture.runtime->windowTracker()->snapEngine(), window, other)) {
                problem = QStringLiteral("snapping has no float from before the tiling");
                return std::nullopt;
            }
            const auto order = [&] {
                QStringList ids;
                const auto append = [&](const QJsonArray& tiles) {
                    for (const QJsonValue& value : tiles) {
                        const QJsonObject tile = value.toObject();
                        if (!tile.value(QStringLiteral("floating")).toBool()) {
                            ids.append(tile.value(QStringLiteral("windowId")).toString().section(prefix, -1));
                        }
                    }
                };
                if (from == 1) {
                    append(QJsonDocument::fromJson(
                               call(QString(Interface::Tiling), QStringLiteral("currentTilesJson"), {start})
                                   .argAt<QString>(0)
                                   .toUtf8())
                               .array());
                } else if (from == 2) {
                    const QJsonArray columns =
                        QJsonDocument::fromJson(fixture.runtime->scrollingService()->stripModelJson(start).toUtf8())
                            .object()
                            .value(QStringLiteral("columns"))
                            .toArray();
                    for (const QJsonValue& column : columns) {
                        append(column.toObject().value(QStringLiteral("tiles")).toArray());
                    }
                }
                ids.sort();
                return ids;
            };
            const int count = from == 0 ? 0 : isFloatingAtStart ? 2 : 3;
            if (order().size() != count) {
                problem = QStringLiteral("the tiles before the drag: ") + order().join(u' ');
                return std::nullopt;
            }

            const int button = int(Qt::LeftButton);
            const int shift = int(Qt::ShiftModifier);
            const auto dragCall = [&](const QString& method, const QVariantList& args) {
                return call(QString(Interface::WindowDrag), method, args);
            };
            // The setup gives the target the wanted reason.
            const QString probe = prefix + QStringLiteral("probe");
            const auto policy = dragCall(QStringLiteral("beginDrag"), {probe, 2700, 100, 300, 300, other, button})
                                    .argAt<PhosphorProtocol::DragPolicy>(0);
            (void)dragCall(QStringLiteral("endDrag"), {probe, 2800, 200, 0, 0, true});
            if (policy.bypassReason != reason) {
                problem = QStringLiteral("the reason of the target: %1").arg(int(policy.bypassReason));
                return std::nullopt;
            }

            const auto report = [&](int x, int y, int keys) {
                (void)dragCall(QStringLiteral("updateDragCursor"), {window, x, y, keys, button});
            };
            (void)dragCall(QStringLiteral("beginDrag"), {window, 400, 400, 900, 700, start, button});
            int keys = 0;
            if (before == QStringLiteral("report")) {
                report(1200, 700, 0);
            } else if (isEscape) {
                report(1200, 700, shift);
                (void)dragCall(QStringLiteral("cancelSnap"), {});
                keys = before == QStringLiteral("Escape") ? shift : 0;
                report(1200, 700, keys);
            }
            if (isSlow) {
                report(2800, 450, keys);
            }
            connect(fixture.runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested,
                    receiver.get(),
                    [&result, &isAnswered, window, other](const QString& id, int, int, int width, int height,
                                                          const QString&, const QString& on, bool sizeOnly) {
                        if (id.endsWith(window) && sizeOnly && on == other) {
                            ++result.sizeRequests;
                            result.isSizeAfterAnswer = isAnswered;
                            result.restoredSize = QSize(width, height);
                        }
                    });
            bool isZoneGone = false;
            connect(fixture.runtime->windowTracker()->service(),
                    &PhosphorPlacement::WindowTrackingService::windowZoneChanged, receiver.get(),
                    [&isZoneGone, window](const QString& id, const QString& zone) {
                        isZoneGone = isZoneGone || (id.endsWith(window) && zone.isEmpty());
                    });
            connect(fixture.runtime->windowTracker(), &PhosphorEngineRuntime::WindowTracker::windowStateChanged,
                    receiver.get(), [&](const QString& id, const PhosphorProtocol::WindowStateEntry& entry) {
                        if (id.endsWith(window) && entry.zoneId.isEmpty() && entry.screenId == other) {
                            result.isZoneEndTold = isZoneGone;
                            result.isToldFloating = entry.isFloating;
                        }
                    });
            // A server for another process sends the answer when this returns.
            const PhosphorProtocol::DragOutcome outcome =
                fixture.runtime->dragResolver()->endDrag(window, 2800, 450, 0, 0, false);
            isAnswered = true;
            QCoreApplication::processEvents();
            // The compositor does these.
            if (outcome.action == PhosphorProtocol::DragOutcome::ApplyFloat) {
                (void)call(QString(Interface::WindowTracking), QStringLiteral("setWindowFloatingForScreen"),
                           {window, other, true});
            } else if (outcome.action == PhosphorProtocol::DragOutcome::ApplySnap) {
                (void)call(QString(Interface::Snap), QStringLiteral("windowSnapped"), {window, outcome.zoneId, other});
            } else if (outcome.action == PhosphorProtocol::DragOutcome::RestoreSize) {
                result.restoredSize = QSize(outcome.width, outcome.height);
            }
            QCoreApplication::processEvents();
            result.order = order();
            result.action = int(outcome.action);
            result.isFloating =
                call(QString(Interface::WindowTracking), QStringLiteral("isWindowFloating"), {window}).argAt<bool>(0);
            result.zone = zoneOf();
            return isOk ? std::optional(result) : std::nullopt;
        };

        const std::array<QString, 4> reports{QStringLiteral("report"), QStringLiteral("nothing"),
                                             QStringLiteral("Escape"), QStringLiteral("Escape and the key up")};
        for (const QString& before : reports) {
            problem.clear();
            const auto quick = run(before, false);
            const auto slow = run(before, true);
            if (!quick || !slow) {
                problems.append(before + QStringLiteral(": no drag, ") + problem);
                continue;
            }
            QStringList wrong;
            const auto check = [&wrong](bool isRight, const char* what) {
                if (!isRight) {
                    wrong.append(QString::fromLatin1(what));
                }
            };
            check(quick->action == slow->action, "the action differs");
            check(quick->order == slow->order, "the tiles differ");
            check(quick->isFloating == slow->isFloating, "the float differs");
            check(quick->isAnnouncedFloating == slow->isAnnouncedFloating, "the announced float differs");
            check(quick->zone == slow->zone, "the zone differs");
            check(quick->restoredSize == slow->restoredSize, "the size differs");
            check(quick->sizeRequests <= 1 && slow->sizeRequests <= 1, "more than one size");
            const bool isZone = quick->action == int(PhosphorProtocol::DragOutcome::ApplySnap);
            check(isZone || quick->zone == -1, "a zone without a snap");
            if (isOldZone && !isZone) {
                check(quick->isZoneEndTold && slow->isZoneEndTold, "no message for the end of the zone");
                check(quick->isToldFloating == quick->isFloating && slow->isToldFloating == slow->isFloating,
                      "the float in the message");
            }
            if (state == QStringLiteral("zone") && !isZone) {
                check(quick->restoredSize == QSize(640, 480), "the own size after the zone");
            }
            if (target == QStringLiteral("snapping")) {
                check(isZone == (hasTrigger && !before.startsWith(QStringLiteral("Escape"))), "the snap");
                check(quick->zone == (isZone ? 0 : -1), "the zone");
            }
            if (from != 0) {
                // The window leaves its screen. On the other one, only a window that floated goes on floating, where
                // the zones run.
                check(quick->order == QStringList({QStringLiteral("a"), QStringLiteral("b")}), "the tiles that stay");
                const bool isSnapping = target == QStringLiteral("snapping") || target == QStringLiteral("tiling off");
                check(quick->isFloating == (isFloatingAtStart && isSnapping), "the float");
                check(quick->isAnnouncedFloating == quick->isFloating, "the announced float");
                // A tile without a zone gets its own size again. A window that floats has it already.
                const bool getsSize = !isZone && !isFloatingAtStart;
                check(quick->restoredSize == (getsSize ? QSize(640, 480) : QSize()), "the own size");
                check(quick->isSizeAfterAnswer == getsSize && slow->isSizeAfterAnswer == getsSize,
                      "the time of the size");
            }
            if (!wrong.isEmpty()) {
                problems.append(before + QStringLiteral(": ") + wrong.join(QStringLiteral(", ")));
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("; "))));
    }

    /// The messages of a drop that wait for its return do not come for a window that closed before.
    void noMessageOfADropAfterTheClose_data()
    {
        QTest::addColumn<bool>("closes");
        QTest::newRow("the window stays") << false;
        QTest::newRow("the window closes") << true;
    }

    void noMessageOfADropAfterTheClose()
    {
        QFETCH(const bool, closes);
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        const QString start = QStringLiteral("Acme:DisplayA:1001");
        const QString other = QStringLiteral("Acme:DisplayB:2002");
        const QString window = QStringLiteral("win-closes-") + QUuid::createUuid().toString(QUuid::Id128).left(8);
        EnginePlacementTransport transport(fixture.runtime.get());
        const auto call = [&](const QString& iface, const QString& method, const QVariantList& args) {
            bool isOk = false;
            transport.callAsync(this, iface, method, args, [&isOk](const TransportReply& reply) {
                isOk = reply.ok;
            });
            QCoreApplication::processEvents();
            return isOk;
        };
        fixture.runtime->settings()->setDragActivationTriggers({});
        auto* const layouts = fixture.runtime->layoutService();
        const QString layout = layouts->createLayout(QStringLiteral("Closes"), QStringLiteral("columns"));
        layouts->setAssignmentEntry(start, 1, QString(), 0, layout, QString());
        layouts->setAssignmentEntry(other, 1, QString(), 0, layout, QString());
        layouts->applyAssignmentChanges();
        const QString zone = QJsonDocument::fromJson(layouts->getLayout(layout).toUtf8())
                                 .object()
                                 .value(QStringLiteral("zones"))
                                 .toArray()
                                 .at(0)
                                 .toObject()
                                 .value(QStringLiteral("id"))
                                 .toString();
        QVERIFY(call(QString(Interface::WindowTracking), QStringLiteral("setWindowMetadata"),
                     {window, QStringLiteral("app"), QStringLiteral("app"), QStringLiteral("App"), QString(), 0, 1,
                      QString(), 0, QVariantMap()}));
        auto* const tracker = fixture.runtime->windowTracker();
        tracker->service()->recordFreeGeometry(window, start, QRect(300, 300, 640, 480), true);
        QVERIFY(call(QString(Interface::Snap), QStringLiteral("windowSnapped"), {window, zone, start}));
        layouts->setAssignmentEntry(start, 1, QString(), 1, QString(), QStringLiteral("master-stack"));
        layouts->applyAssignmentChanges();
        QCoreApplication::processEvents();
        QVERIFY(call(QString(Interface::Tiling), QStringLiteral("windowOpened"), {window, start, 0, 0}));
        QVERIFY(call(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                     {window, 400, 400, 900, 700, start, int(Qt::LeftButton)}));

        (void)fixture.runtime->dragResolver()->endDrag(window, 2800, 450, 0, 0, false);
        if (closes) {
            tracker->windowClosed(window, other);
        }
        int sizes = 0;
        int states = 0;
        connect(tracker, &PhosphorEngineRuntime::WindowTracker::applyGeometryRequested, this,
                [&sizes, window](const QString& id) {
                    sizes += id.endsWith(window) ? 1 : 0;
                });
        connect(tracker, &PhosphorEngineRuntime::WindowTracker::windowStateChanged, this,
                [&states, window](const QString& id, const PhosphorProtocol::WindowStateEntry& entry) {
                    states += id.endsWith(window) && entry.changeType == QLatin1String("screen_changed") ? 1 : 0;
                });
        QCoreApplication::processEvents();
        QCOMPARE(sizes, closes ? 0 : 1);
        QCOMPARE(states, closes ? 0 : 1);
    }

    void aLayoutFileChangesDuringADrag_data()
    {
        QTest::addColumn<bool>("isOther");
        QTest::newRow("the file of another layout") << true;
        QTest::newRow("the layout below the pointer loses the zone") << false;
    }

    /// The pointer does not move between the change and the release. The active layout is the one of another screen.
    void aLayoutFileChangesDuringADrag()
    {
        QFETCH(const bool, isOther);
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });
        const QString screen = QStringLiteral("Acme:DisplayA:1001");
        const QString window = QStringLiteral("win-reload-") + QUuid::createUuid().toString(QUuid::Id128).left(8);
        fixture.runtime->settings()->setDragActivationTriggers(
            {QVariantMap{{QStringLiteral("modifier"), int(PhosphorEngineRuntime::DragModifier::AlwaysActive)},
                         {QStringLiteral("mouseButton"), 0}}});
        auto* const layouts = fixture.runtime->layoutService();
        const QString shown = layouts->createLayout(QStringLiteral("Shown"), QStringLiteral("columns"));
        const QString other = layouts->createLayout(QStringLiteral("Other"), QStringLiteral("columns"));
        layouts->setAssignmentEntry(screen, 1, QString(), 0, shown, QString());
        layouts->applyAssignmentChanges();
        QCoreApplication::processEvents();
        auto* const registry = fixture.runtime->layoutManager();
        const auto layoutOf = [registry](const QString& id) {
            return registry->layoutById(QUuid::fromString(id));
        };
        registry->setActiveLayout(layoutOf(other));
        registry->reloadChangedFiles();
        const QString zone = layoutOf(shown)->zones().at(1)->id().toString();

        auto* const drag = fixture.runtime->dragResolver();
        (void)drag->beginDrag(window, 400, 400, 600, 400, screen, int(Qt::LeftButton));
        drag->updateDragCursor(window, 1500, 500, 0, int(Qt::LeftButton));
        QCoreApplication::processEvents();

        QCOMPARE(registry->activeLayout(), layoutOf(other));
        const QString path = layoutOf(isOther ? other : shown)->sourcePath();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonObject content = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        if (isOther) {
            content.insert(QStringLiteral("name"), QStringLiteral("Changed"));
        } else {
            QJsonArray zones = content.value(QStringLiteral("zones")).toArray();
            zones.removeAt(1);
            content.insert(QStringLiteral("zones"), zones);
        }
        const QByteArray bytes = QJsonDocument(content).toJson();
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        registry->reloadChangedFiles();
        QCOMPARE(layoutOf(isOther ? other : shown)->toJson().value(QStringLiteral("name")),
                 content.value(QStringLiteral("name")));
        QCOMPARE(layoutOf(shown)->zones().size(), content.value(QStringLiteral("zones")).toArray().size());

        const PhosphorProtocol::DragOutcome outcome = drag->endDrag(window, 1500, 500, 0, int(Qt::LeftButton), false);
        QCOMPARE(outcome.action == PhosphorProtocol::DragOutcome::ApplySnap, isOther);
        QCOMPARE(outcome.zoneId, isOther ? zone : QString());
    }

    void dropProxyAcrossSnappingTilingScrollingAndShiftTab()
    {
        auto fixture = createHeadlessRuntime();
        QVERIFY(fixture.runtime->init());
        fixture.runtime->start();
        const auto stopGuard = qScopeGuard([&fixture]() {
            fixture.runtime->stop();
        });

        EnginePlacementTransport transport(fixture.runtime.get());
        const QString screenA = QStringLiteral("Acme:DisplayA:1001");
        const auto callSync = [&](const QString& iface, const QString& method, const QVariantList& args) {
            TransportReply reply;
            transport.callAsync(this, iface, method, args, [&reply](const TransportReply& r) {
                reply = r;
            });
            QCoreApplication::processEvents();
            return reply;
        };
        const auto makeProxyJson = [](const QRect& rect, const QVector<QPair<QString, QRect>>& cells) {
            QJsonObject root;
            root.insert(QStringLiteral("rect"), QJsonArray{rect.x(), rect.y(), rect.width(), rect.height()});
            QJsonArray arr;
            for (const auto& [id, r] : cells) {
                arr.append(QJsonObject{{QStringLiteral("id"), id},
                                       {QStringLiteral("rect"), QJsonArray{r.x(), r.y(), r.width(), r.height()}}});
            }
            root.insert(QStringLiteral("cells"), arr);
            return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
        };

        // Ensure snappy drag activation triggers do not block drop-proxy targeting.
        fixture.runtime->settings()->setDragActivationTriggers({});

        // 1. Snapping mode drop proxy
        const QString snapLayoutId =
            fixture.runtime->layoutService()->createLayout(QStringLiteral("ProxyTwoCol"), QStringLiteral("columns"));
        QVERIFY(!snapLayoutId.isEmpty());
        fixture.runtime->layoutService()->setAssignmentEntry(screenA, 1, QString(), 0, snapLayoutId, QString());
        fixture.runtime->layoutService()->applyAssignmentChanges();
        QCoreApplication::processEvents();

        const QJsonArray snapZones =
            QJsonDocument::fromJson(fixture.runtime->layoutService()->getLayout(snapLayoutId).toUtf8())
                .object()
                .value(QStringLiteral("zones"))
                .toArray();
        QVERIFY(snapZones.size() >= 2);
        const QString snapZone1 = snapZones.at(0).toObject().value(QStringLiteral("id")).toString();
        const QString snapZone2 = snapZones.at(1).toObject().value(QStringLiteral("id")).toString();
        QVERIFY(!snapZone1.isEmpty());
        QVERIFY(!snapZone2.isEmpty());
        const QString snapProxyJson =
            makeProxyJson(QRect(0, 0, 100, 50), {{snapZone1, QRect(0, 0, 45, 50)}, {snapZone2, QRect(55, 0, 45, 50)}});
        QVERIFY(
            callSync(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"), {screenA, snapProxyJson}).ok);

        const QString runTag = QUuid::createUuid().toString(QUuid::Id128).left(8);
        const QString snapWin = QStringLiteral("win-snap-%1").arg(runTag);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {snapWin, 400, 400, 600, 400, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {snapWin, 75, 25, 0, int(Qt::LeftButton)})
                    .ok);
        const auto snapOutcome = callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                                          {snapWin, 75, 25, 0, int(Qt::LeftButton), false})
                                     .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(snapOutcome.action, PhosphorProtocol::DragOutcome::ApplySnap);
        QCOMPARE(snapOutcome.zoneId, snapZone2);
        QVERIFY(snapOutcome.toRect().x() > 0);

        // Gutter inside proxy snaps nowhere.
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {snapWin, 400, 400, 600, 400, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {snapWin, 50, 25, 0, int(Qt::LeftButton)})
                    .ok);
        const auto gutterSnap = callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                                         {snapWin, 50, 25, 0, int(Qt::LeftButton), false})
                                    .argAt<PhosphorProtocol::DragOutcome>(0);
        QVERIFY(gutterSnap.action != PhosphorProtocol::DragOutcome::ApplySnap);

        // Unregistering withdraws the proxy.
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("unregisterDropProxy"), {screenA}).ok);

        // 2. Tiling mode drop proxy
        fixture.runtime->layoutService()->setAssignmentEntry(screenA, 1, QString(), 1, QString(),
                                                             QStringLiteral("master-stack"));
        fixture.runtime->layoutService()->applyAssignmentChanges();
        QCoreApplication::processEvents();

        const QString t1 = QStringLiteral("win-tile-%1-1").arg(runTag);
        const QString t2 = QStringLiteral("win-tile-%1-2").arg(runTag);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowOpened"), {t1, screenA, 0, 0}).ok);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowOpened"), {t2, screenA, 0, 0}).ok);

        const auto tileOrder = [&]() {
            const auto reply = callSync(QString(Interface::Tiling), QStringLiteral("currentTilesJson"), {screenA});
            QStringList ids;
            const QJsonArray arr = QJsonDocument::fromJson(reply.argAt<QString>(0).toUtf8()).array();
            for (const QJsonValue& v : arr) {
                ids.append(v.toObject().value(QStringLiteral("windowId")).toString());
            }
            return ids;
        };
        const QStringList initialTiles = tileOrder();
        QCOMPARE(initialTiles.size(), 2);
        const QString firstTile = initialTiles.at(0);
        const QString secondTile = initialTiles.at(1);

        const QString tileProxyJson =
            makeProxyJson(QRect(0, 0, 100, 50), {{firstTile, QRect(0, 0, 45, 50)}, {secondTile, QRect(55, 0, 45, 50)}});
        QVERIFY(
            callSync(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"), {screenA, tileProxyJson}).ok);

        // Canceled drag over proxy cell restores original order.
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {firstTile, 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {firstTile, 75, 25, 0, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                         {firstTile, 75, 25, 0, int(Qt::LeftButton), true})
                    .ok);
        QCOMPARE(tileOrder(), initialTiles);

        // Dropping firstTile onto secondTile proxy cell reorders the tiles.
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {firstTile, 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {firstTile, 75, 25, 0, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                         {firstTile, 75, 25, 0, int(Qt::LeftButton), false})
                    .ok);
        QCOMPARE(tileOrder(), (QStringList{secondTile, firstTile}));

        // Gutter drop inside proxy refuses re-insert and floats the dragged window.
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {secondTile, 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {secondTile, 50, 25, 0, int(Qt::LeftButton)})
                    .ok);
        const auto tileGutterOutcome = callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                                                {secondTile, 50, 25, 0, int(Qt::LeftButton), false})
                                           .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(tileGutterOutcome.action, PhosphorProtocol::DragOutcome::ApplyFloat);
        QCOMPARE(tileOrder(), (QStringList{secondTile, firstTile}));

        // Float secondTile (as the compositor does on ApplyFloat), then re-drop onto firstTile's proxy cell to adopt.
        QVERIFY(callSync(QString(Interface::WindowTracking), QStringLiteral("setWindowFloatingForScreen"),
                         {secondTile, screenA, true})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowTracking), QStringLiteral("isWindowFloating"), {secondTile})
                    .argAt<bool>(0));

        const QString tileAdoptProxy = makeProxyJson(QRect(0, 0, 100, 50), {{firstTile, QRect(0, 0, 100, 50)}});
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"), {screenA, tileAdoptProxy})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {secondTile, 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {secondTile, 50, 25, 0, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                         {secondTile, 50, 25, 0, int(Qt::LeftButton), false})
                    .ok);
        QVERIFY(!callSync(QString(Interface::WindowTracking), QStringLiteral("isWindowFloating"), {secondTile})
                     .argAt<bool>(0));

        // Escape (cancelSnap) mid-drag over a proxy cell prevents endDrag(..., cancelled=false) from committing.
        const QStringList orderBeforeCancelSnap = tileOrder();
        QCOMPARE(orderBeforeCancelSnap.size(), 2);
        const QString cancelTileProxy = makeProxyJson(
            QRect(0, 0, 100, 50),
            {{orderBeforeCancelSnap.at(0), QRect(0, 0, 45, 50)}, {orderBeforeCancelSnap.at(1), QRect(55, 0, 45, 50)}});
        QVERIFY(
            callSync(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"), {screenA, cancelTileProxy})
                .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {orderBeforeCancelSnap.at(0), 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {orderBeforeCancelSnap.at(0), 75, 25, 0, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("cancelSnap"), {}).ok);
        const auto afterCancelSnapEnd = callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                                                 {orderBeforeCancelSnap.at(0), 75, 25, 0, int(Qt::LeftButton), false})
                                            .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(afterCancelSnapEnd.action, PhosphorProtocol::DragOutcome::ApplyFloat);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("retile"), {screenA}).ok);
        QCOMPARE(tileOrder(), orderBeforeCancelSnap);

        // Retiring a drop proxy mid-drag cancels the active proxy preview cleanly.
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {orderBeforeCancelSnap.at(0), 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {orderBeforeCancelSnap.at(0), 75, 25, 0, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("unregisterDropProxy"), {screenA}).ok);
        const auto afterUnregEnd = callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                                            {orderBeforeCancelSnap.at(0), 75, 25, 0, int(Qt::LeftButton), false})
                                       .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(afterUnregEnd.action, PhosphorProtocol::DragOutcome::ApplyFloat);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("retile"), {screenA}).ok);
        QCOMPARE(tileOrder(), orderBeforeCancelSnap);

        // Full maxWindows screen: adopting a 3rd window onto the evicted last window's proxy cell lands cleanly.
        fixture.runtime->settings()->setAutotileMaxWindows(2);
        const QString t3 = QStringLiteral("win-tile-%1-3").arg(runTag);
        const QStringList fullOrder = tileOrder();
        QCOMPARE(fullOrder.size(), 2);
        const QString fullProxy = makeProxyJson(
            QRect(0, 0, 100, 50), {{fullOrder.at(0), QRect(0, 0, 45, 50)}, {fullOrder.at(1), QRect(55, 0, 45, 50)}});
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"), {screenA, fullProxy}).ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {t3, 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {t3, 75, 25, 0, int(Qt::LeftButton)})
                    .ok);
        // Second tick on the evicted window's cell must stay valid rather than canceling the preview.
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {t3, 76, 25, 0, int(Qt::LeftButton)})
                    .ok);
        const auto adoptEvictedOutcome = callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                                                  {t3, 76, 25, 0, int(Qt::LeftButton), false})
                                             .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(adoptEvictedOutcome.action, PhosphorProtocol::DragOutcome::NoOp);
        QVERIFY(tileOrder().contains(t3));
        fixture.runtime->settings()->setAutotileMaxWindows(6);

        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowClosed"), {t3}).ok);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowClosed"), {t1}).ok);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowClosed"), {t2}).ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("unregisterDropProxy"), {screenA}).ok);

        // 3. Scrolling mode drop proxy + Shift-drop tab creation + Scrolling.moveWindowToColumnAsTab
        fixture.runtime->layoutService()->setAssignmentEntry(screenA, 1, QString(), 2, QString(), QString());
        fixture.runtime->layoutService()->applyAssignmentChanges();
        QCoreApplication::processEvents();

        const QString s1 = QStringLiteral("win-scroll-%1-1").arg(runTag);
        const QString s2 = QStringLiteral("win-scroll-%1-2").arg(runTag);
        const QString s3 = QStringLiteral("win-scroll-%1-3").arg(runTag);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowOpened"), {s1, screenA, 0, 0}).ok);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowOpened"), {s2, screenA, 0, 0}).ok);
        QVERIFY(callSync(QString(Interface::Tiling), QStringLiteral("windowOpened"), {s3, screenA, 0, 0}).ok);

        const auto readStripColumns = [&]() {
            const QString json = fixture.runtime->scrollingService()->stripModelJson(screenA);
            return QJsonDocument::fromJson(json.toUtf8()).object().value(QStringLiteral("columns")).toArray();
        };
        const auto columnWindows = [](const QJsonObject& col) {
            QStringList ids;
            for (const QJsonValue& tileVal : col.value(QStringLiteral("tiles")).toArray()) {
                ids.append(tileVal.toObject().value(QStringLiteral("windowId")).toString());
            }
            return ids;
        };

        QCOMPARE(readStripColumns().size(), 3);

        // Non-Shift drop onto s3 reorders without tabbing.
        const QString scrollProxy1 = makeProxyJson(
            QRect(0, 0, 100, 50), {{s1, QRect(0, 0, 30, 50)}, {s2, QRect(35, 0, 30, 50)}, {s3, QRect(70, 0, 30, 50)}});
        QVERIFY(
            callSync(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"), {screenA, scrollProxy1}).ok);

        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {s1, 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {s1, 85, 25, 0, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                         {s1, 85, 25, 0, int(Qt::LeftButton), false})
                    .ok);

        const QJsonArray afterReorder = readStripColumns();
        QCOMPARE(afterReorder.size(), 3);
        QCOMPARE(columnWindows(afterReorder.at(0).toObject()), QStringList{s2});
        QCOMPARE(columnWindows(afterReorder.at(1).toObject()), QStringList{s3});
        QCOMPARE(columnWindows(afterReorder.at(2).toObject()), QStringList{s1});
        QCOMPARE(afterReorder.at(2).toObject().value(QStringLiteral("display")).toInt(), 0);

        // Shift-drop s1 onto s2 creates a tabbed column containing both windows.
        const QString scrollProxy2 = makeProxyJson(
            QRect(0, 0, 100, 50), {{s2, QRect(0, 0, 30, 50)}, {s3, QRect(35, 0, 30, 50)}, {s1, QRect(70, 0, 30, 50)}});
        QVERIFY(
            callSync(QString(Interface::WindowDrag), QStringLiteral("registerDropProxy"), {screenA, scrollProxy2}).ok);

        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("beginDrag"),
                         {s1, 100, 100, 800, 600, screenA, int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("updateDragCursor"),
                         {s1, 15, 25, int(Qt::ShiftModifier), int(Qt::LeftButton)})
                    .ok);
        QVERIFY(callSync(QString(Interface::WindowDrag), QStringLiteral("endDrag"),
                         {s1, 15, 25, int(Qt::ShiftModifier), int(Qt::LeftButton), false})
                    .ok);

        const QJsonArray afterShiftTab = readStripColumns();
        QCOMPARE(afterShiftTab.size(), 2);
        QCOMPARE(afterShiftTab.at(0).toObject().value(QStringLiteral("display")).toInt(), 1);
        const QStringList col0Wins = columnWindows(afterShiftTab.at(0).toObject());
        QCOMPARE(col0Wins.size(), 2);
        QVERIFY(col0Wins.contains(s2));
        QVERIFY(col0Wins.contains(s1));

        // Direct Scrolling.moveWindowToColumnAsTab joins s3 into column 0, and rejects same-column / OOB.
        const auto tabOk =
            callSync(QString(Interface::Scrolling), QStringLiteral("moveWindowToColumnAsTab"), {screenA, s3, 0});
        QVERIFY(tabOk.ok);
        QVERIFY(tabOk.argAt<bool>(0));
        const QJsonArray afterDirectTab = readStripColumns();
        QCOMPARE(afterDirectTab.size(), 1);
        QCOMPARE(afterDirectTab.at(0).toObject().value(QStringLiteral("display")).toInt(), 1);
        QCOMPARE(columnWindows(afterDirectTab.at(0).toObject()).size(), 3);

        const auto sameCol =
            callSync(QString(Interface::Scrolling), QStringLiteral("moveWindowToColumnAsTab"), {screenA, s3, 0});
        QVERIFY(sameCol.ok);
        QVERIFY(!sameCol.argAt<bool>(0));

        const auto oobCol =
            callSync(QString(Interface::Scrolling), QStringLiteral("moveWindowToColumnAsTab"), {screenA, s3, 5});
        QVERIFY(oobCol.ok);
        QVERIFY(!oobCol.argAt<bool>(0));
    }
};

QTEST_MAIN(TestEnginePlacementTransport)
#include "test_engine_placement_transport.moc"
