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
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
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
        transport.callAsync(this, QString(Interface::Tiling), QStringLiteral("noSuchMethod"), {},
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
        QVERIFY(!scrollingScreens.ok);
        QVERIFY(!autotileAlgo.ok);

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

    /// The release gives the last position. The report before it can be missing or be from another place.
    void dropUsesThePositionOfTheRelease_data()
    {
        QTest::addColumn<bool>("isAlwaysActive"); ///< Each drag shows the zones, without a key
        QTest::addColumn<bool>("spans"); ///< The left button paints zones
        QTest::addColumn<QPoint>("reported"); ///< The last position before the release, or a null point for none
        QTest::addColumn<QPoint>("released");
        QTest::addColumn<bool>("isCancelled");
        QTest::addColumn<int>("zone"); ///< -1 for no zone
        const QPoint left(20, 25);
        const QPoint right(75, 25);
        const QPoint gap(50, 25);
        const QPoint outside(400, 400);
        QTest::newRow("picture, no report") << false << false << QPoint() << right << false << 1;
        QTest::newRow("picture, report outside") << false << false << outside << right << false << 1;
        QTest::newRow("picture, report in another cell") << false << false << left << right << false << 1;
        QTest::newRow("picture, report in the same cell") << false << false << right << right << false << 1;
        QTest::newRow("picture, released between the cells") << false << false << right << gap << false << -1;
        QTest::newRow("picture, released outside") << false << false << right << outside << false << -1;
        QTest::newRow("picture, canceled") << false << false << outside << right << true << -1;
        QTest::newRow("zone, report in another zone")
            << true << false << QPoint(300, 700) << QPoint(2300, 700) << false << 1;
        QTest::newRow("picture, report in a zone") << true << false << QPoint(300, 700) << right << false << 1;
        // A painted zone goes before the picture, as in a report.
        QTest::newRow("painted zone, released on the picture")
            << true << true << QPoint(300, 700) << right << false << 0;
    }
    void dropUsesThePositionOfTheRelease()
    {
        QFETCH(const bool, isAlwaysActive);
        QFETCH(const bool, spans);
        QFETCH(const QPoint, reported);
        QFETCH(const QPoint, released);
        QFETCH(const bool, isCancelled);
        QFETCH(const int, zone);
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
            triggers.append(
                QVariantMap{{QStringLiteral("modifier"), int(PhosphorEngineRuntime::DragModifier::AlwaysActive)},
                            {QStringLiteral("mouseButton"), 0}});
        }
        fixture.runtime->settings()->setDragActivationTriggers(triggers);
        if (spans) {
            fixture.runtime->settings()->setZoneSpanEnabled(true);
            fixture.runtime->settings()->setZoneSpanTriggers(
                {QVariantMap{{QStringLiteral("modifier"), 0}, {QStringLiteral("mouseButton"), int(Qt::LeftButton)}}});
        }
        auto* const layouts = fixture.runtime->layoutService();
        const QString layout = layouts->createLayout(QStringLiteral("ReleaseColumns"), QStringLiteral("columns"));
        QVERIFY(!layout.isEmpty());
        layouts->setAssignmentEntry(screen, 1, QString(), 0, layout, QString());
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
        QVERIFY(drag(QStringLiteral("beginDrag"), {window, 400, 400, 600, 400, screen, button}).ok);
        if (!reported.isNull()) {
            QVERIFY(drag(QStringLiteral("updateDragCursor"), {window, reported.x(), reported.y(), 0, button}).ok);
        }
        const auto outcome = drag(QStringLiteral("endDrag"), {window, released.x(), released.y(), 0, 0, isCancelled})
                                 .argAt<PhosphorProtocol::DragOutcome>(0);
        QCOMPARE(outcome.action == PhosphorProtocol::DragOutcome::ApplySnap, zone >= 0);
        if (isCancelled) {
            // The release does not start the snap of a drag that never had one.
            QCOMPARE(outcome.action, PhosphorProtocol::DragOutcome::NoOp);
        }
        if (zone >= 0) {
            QCOMPARE(outcome.zoneId, ids.at(zone));
        }
    }

    /// A quick drag to another screen ends before a report comes from there. The end is the same as after a slow drag,
    /// which gives a report there, also where the target tiles nothing.
    void quickDropEndsAsASlowOne_data()
    {
        QTest::addColumn<QString>("drag"); ///< "trigger": zones have one
        QTest::addColumn<QString>("state"); ///< "" or "zone"
        QTest::addColumn<QString>("target");
        const auto rows = [](const QByteArray& name, const char* drag, const char* state) {
            for (const char* const target : {"tiling off", "snapping off", "no layout", "snapping"}) {
                QTest::newRow(QByteArray(name + " to " + target).constData())
                    << QString::fromLatin1(drag) << QString::fromLatin1(state) << QString::fromLatin1(target);
            }
        };
        rows("snapping, free", "", "");
        rows("snapping, free, trigger", "trigger", "");
        rows("snapping, zone", "", "zone");
        rows("snapping, zone, trigger", "trigger", "zone");
    }

    void quickDropEndsAsASlowOne()
    {
        QFETCH(const QString, drag);
        QFETCH(const QString, state);
        QFETCH(const QString, target);
        const bool hasTrigger = drag == QStringLiteral("trigger");

        struct Result
        {
            int action = -1;
            bool isFloating = false;
            bool isAnnouncedFloating = false; ///< What a compositor heard last
            int zone = -1;
            QSize restoredSize;
            int sizeRequests = 0;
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

        QStringList problems; ///< Each kind of report, with what is wrong after it
        QString problem; ///< In the setup. Qt Test drops the messages of a long run.
        const auto run = [&](const QString& before, bool isSlow) -> std::optional<Result> {
            auto receiver = std::make_unique<QObject>(); // The connections of this drag end with it.
            bool isOk = true;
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
            // The drag before this one can have changed these.
            settings->setSnappingEnabled(true);
            for (const Mode mode : {Mode::Snapping, Mode::Autotile, Mode::Scrolling}) {
                settings->setDisabledMonitors(mode, {});
            }
            const QString algorithm = QStringLiteral("master-stack");
            layouts->setAssignmentEntry(start, 1, QString(), 0, layout, QString());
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
            const auto closeGuard = qScopeGuard([&]() {
                receiver.reset();
                fixture.runtime->windowTracker()->windowClosed(window, other);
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
            if (state == QStringLiteral("zone")) {
                (void)call(QString(Interface::WindowTracking), QStringLiteral("setWindowMetadata"),
                           {window, app, app, QStringLiteral("App"), QString(), 0, 1, QString(), 0, QVariantMap()});
                fixture.runtime->windowTracker()->service()->recordFreeGeometry(window, start,
                                                                                QRect(QPoint(300, 300), ownSize), true);
                (void)call(QString(Interface::Snap), QStringLiteral("windowSnapped"),
                           {window, zones.at(0).toObject().value(QStringLiteral("id")).toString(), start});
                if (zoneOf() != 0) {
                    problem = QStringLiteral("the window has no zone before the drag");
                    return std::nullopt;
                }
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
                    [&result, window, other](const QString& id, int, int, int width, int height, const QString&,
                                             const QString& on, bool sizeOnly) {
                        if (id.endsWith(window) && sizeOnly && on == other) {
                            ++result.sizeRequests;
                            result.restoredSize = QSize(width, height);
                        }
                    });
            // A server for another process sends the answer when this returns.
            const PhosphorProtocol::DragOutcome outcome =
                fixture.runtime->dragResolver()->endDrag(window, 2800, 450, 0, 0, false);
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
            check(quick->isFloating == slow->isFloating, "the float differs");
            check(quick->isAnnouncedFloating == slow->isAnnouncedFloating, "the announced float differs");
            check(quick->zone == slow->zone, "the zone differs");
            check(quick->restoredSize == slow->restoredSize, "the size differs");
            check(quick->sizeRequests <= 1 && slow->sizeRequests <= 1, "more than one size");
            const bool isZone = quick->action == int(PhosphorProtocol::DragOutcome::ApplySnap);
            check(isZone || quick->zone == -1, "a zone without a snap");
            if (state == QStringLiteral("zone") && !isZone) {
                check(quick->restoredSize == QSize(640, 480), "the own size after the zone");
            }
            if (target == QStringLiteral("snapping")) {
                check(isZone == (hasTrigger && !before.startsWith(QStringLiteral("Escape"))), "the snap");
                check(quick->zone == (isZone ? 0 : -1), "the zone");
            }
            if (!wrong.isEmpty()) {
                problems.append(before + QStringLiteral(": ") + wrong.join(QStringLiteral(", ")));
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QStringLiteral("; "))));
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

    void dropProxyAcrossSnapping()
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
    }
};

QTEST_MAIN(TestEnginePlacementTransport)
#include "test_engine_placement_transport.moc"
