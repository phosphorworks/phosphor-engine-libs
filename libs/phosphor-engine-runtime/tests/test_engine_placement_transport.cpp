// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorCompositor/IPlacementTransport.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/EnginePlacementTransport.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/BridgeMarshalling.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/DragMarshalling.h>
#include <PhosphorProtocol/DragTypes.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorScreens/Manager.h>

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRect>
#include <QScopeGuard>
#include <QStringList>
#include <QtTest/QtTest>

#ifdef QT_DBUS_LIB
#include <QDBusUnixFileDescriptor>
#endif

#include <memory>

namespace EngineTransportTest {

using PhosphorCompositor::IPlacementTransport;
using PhosphorCompositor::TransportReply;
using PhosphorEngineRuntime::EnginePlacementTransport;
using PhosphorEngineRuntime::EngineRuntime;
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

HeadlessRuntimeFixture createHeadlessRuntime()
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

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-engine-placement-transport"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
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
};

QTEST_MAIN(TestEnginePlacementTransport)
#include "test_engine_placement_transport.moc"
