// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/CompositorBridgeAdaptor.h>
#include <PhosphorPlacementDBus/ControlAdaptor.h>
#include <PhosphorPlacementDBus/DBusHelpers.h>
#include <PhosphorPlacementDBus/DBusVariantUtils.h>
#include <PhosphorPlacementDBus/LayoutAdaptor.h>
#include <PhosphorPlacementDBus/OverlayAdaptor.h>
#include <PhosphorPlacementDBus/PlacementDBusHost.h>
#include <PhosphorPlacementDBus/RuleAdaptor.h>

#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/IOverlayService.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/OverlayControlService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorProtocol/BridgeMarshalling.h>
#include <PhosphorProtocol/Registration.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorProtocol/ZoneMarshalling.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ZoneDetector.h>

#include <QDBusAbstractAdaptor>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QFile>
#include <QPromise>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <memory>

using namespace PhosphorPlacementDBus;

namespace {

class TestBusHost : public QObject, protected QDBusContext
{
    Q_OBJECT

public:
    explicit TestBusHost(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
};

class VariantEchoAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.phosphor_works.Placement.TestEcho")

public:
    explicit VariantEchoAdaptor(QObject* parent)
        : QDBusAbstractAdaptor(parent)
    {
    }

    QVariant lastConverted;

public Q_SLOTS:
    bool acceptVariant(const QDBusVariant& payload)
    {
        lastConverted = DBusVariantUtils::convertDbusArgument(payload.variant());
        return lastConverted.isValid();
    }
};

class StubOverlayService final : public PhosphorEngineRuntime::IOverlayService
{
public:
    int thumbnailCalls = 0;
    PhosphorEngineRuntime::DmabufThumbnailResult dmabufResult = PhosphorEngineRuntime::DmabufThumbnailResult::Accepted;

    bool isVisible() const override
    {
        return false;
    }
    void show() override
    {
    }
    void showAtPosition(int, int) override
    {
    }
    void hide() override
    {
    }
    void toggle() override
    {
    }
    void updateLayout(PhosphorZones::Layout*) override
    {
    }
    void updateSettings(PhosphorEngineRuntime::ISettings*) override
    {
    }
    void updateGeometries() override
    {
    }
    void highlightZone(const QString&) override
    {
    }
    void highlightZones(const QStringList&) override
    {
    }
    void clearHighlight() override
    {
    }
    void setIdleForDragPause() override
    {
    }
    void forgetCurrentScreen() override
    {
    }
    void refreshFromIdle() override
    {
    }
    void updateScrollDropIndicator(const QString&, const QRect&, bool) override
    {
    }
    void setScrollDropIndicatorWindowOverrides(const QVariantMap&) override
    {
    }
    bool isZoneSelectorVisible() const override
    {
        return false;
    }
    void showZoneSelector(const QString&) override
    {
    }
    void hideZoneSelector() override
    {
    }
    void updateSelectorPosition(int, int) override
    {
    }
    void scrollZoneSelector(int) override
    {
    }
    void updateMousePosition(int, int) override
    {
    }
    int visibleLayoutCount(const QString&) const override
    {
        return 0;
    }
    bool screenResolvesToTemplates(const QString&) const override
    {
        return false;
    }
    int selectorCardCount(const QString&) const override
    {
        return 0;
    }
    QList<qreal> selectorStripFractions(const QString&) const override
    {
        return {};
    }
    bool hasSelectedZone() const override
    {
        return false;
    }
    QString selectedLayoutId() const override
    {
        return {};
    }
    int selectedZoneIndex() const override
    {
        return -1;
    }
    QRect getSelectedZoneGeometry(QScreen*) const override
    {
        return {};
    }
    QRect getSelectedZoneGeometry(const QString&) const override
    {
        return {};
    }
    void clearSelectedZone() override
    {
    }
    void showSnapAssist(const QString&, const PhosphorProtocol::EmptyZoneList&,
                        const PhosphorProtocol::SnapAssistCandidateList&) override
    {
    }
    void hideSnapAssist() override
    {
    }
    bool isSnapAssistVisible() const override
    {
        return false;
    }
    bool setSnapAssistThumbnail(const QString&, int, int, const QByteArray&) override
    {
        ++thumbnailCalls;
        return true;
    }
    PhosphorEngineRuntime::DmabufThumbnailResult
    setWindowThumbnailDmabuf(const QString&, const PhosphorEngineRuntime::DmabufThumbnailDesc&) override
    {
        ++thumbnailCalls;
        return dmabufResult;
    }
    void hideLayoutPicker() override
    {
    }
    bool isLayoutPickerVisible() const override
    {
        return false;
    }
    void hideCheatsheet() override
    {
    }
    bool isCheatsheetVisible() const override
    {
        return false;
    }
};

} // namespace

class TestPlacementDBus : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-placement-dbus"));
        PhosphorProtocol::registerWireTypes();
    }

    // The Rules binding passes the daemon's answer through, so the settings
    // app holds the window rules of a renumber when the daemon held them.
    void ruleAdaptorPassesWindowRulesHeldThrough()
    {
        QObject host;
        PhosphorEngineRuntime::RuleService service(nullptr);
        RuleAdaptor adaptor(&service, &host);
        QVERIFY(!adaptor.windowRulesHeldOnRenumber());
        service.setWindowRulesHeldSource([] {
            return true;
        });
        QVERIFY(adaptor.windowRulesHeldOnRenumber());
    }

    void variantUtilsUnwrapsNestedVariantsAndWireArguments()
    {
        QVariantMap inner;
        inner.insert(QStringLiteral("count"), QVariant::fromValue(QDBusVariant(42)));
        inner.insert(QStringLiteral("name"), QStringLiteral("zone-a"));

        QVariantList list;
        list.append(QVariant::fromValue(QDBusVariant(QStringLiteral("alpha"))));
        list.append(inner);

        const QVariant converted = DBusVariantUtils::convertDbusArgument(list);
        const QVariantList outList = converted.toList();
        QCOMPARE(outList.size(), 2);
        QCOMPARE(outList[0].toString(), QStringLiteral("alpha"));
        const QVariantMap outMap = outList[1].toMap();
        QCOMPARE(outMap.value(QStringLiteral("count")).toInt(), 42);
        QCOMPARE(outMap.value(QStringLiteral("name")).toString(), QStringLiteral("zone-a"));

        // Exercise real QDBusArgument demarshalling over the private session bus.
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            return;
        }
        TestBusHost host;
        auto* echo = new VariantEchoAdaptor(&host);
        const QString path = QStringLiteral("/TestPlacementDBusVariantEcho");
        QVERIFY(bus.registerObject(path, &host, QDBusConnection::ExportAdaptors));
        auto cleanupObj = qScopeGuard([&]() {
            bus.unregisterObject(path);
        });

        QDBusConnection peerBus =
            QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("peer-variant"));
        auto cleanupPeer = qScopeGuard([]() {
            QDBusConnection::disconnectFromBus(QStringLiteral("peer-variant"));
        });
        QVERIFY(peerBus.isConnected());

        QVariantMap wireMap;
        wireMap.insert(QStringLiteral("tags"), QStringList{QStringLiteral("one"), QStringLiteral("two")});
        wireMap.insert(QStringLiteral("nested"), QVariantMap{{QStringLiteral("depth"), 3}});

        QDBusMessage msg = QDBusMessage::createMethodCall(bus.baseService(), path,
                                                          QStringLiteral("org.phosphor_works.Placement.TestEcho"),
                                                          QStringLiteral("acceptVariant"));
        msg << QVariant::fromValue(QDBusVariant(wireMap));
        QDBusPendingCall call = peerBus.asyncCall(msg);
        QTRY_VERIFY(call.isFinished());
        QDBusPendingReply<bool> reply(call);
        QVERIFY2(reply.isValid(), qPrintable(reply.error().message()));
        QVERIFY(reply.value());

        const QVariantMap decoded = echo->lastConverted.toMap();
        QCOMPARE(decoded.value(QStringLiteral("tags")).toStringList(),
                 (QStringList{QStringLiteral("one"), QStringLiteral("two")}));
        QCOMPARE(decoded.value(QStringLiteral("nested")).toMap().value(QStringLiteral("depth")).toInt(), 3);
    }

    void compositorBridgeExternalAndInProcessModes()
    {
        TestBusHost host;
        auto* bridge = new CompositorBridgeAdaptor(&host);
        QVERIFY(!bridge->isBridgeRegistered());
        QVERIFY(!bridge->isInProcessCompositor());

        // Empty name is rejected.
        const auto emptyRes =
            bridge->registerBridge(QString(), QString::number(PhosphorProtocol::Service::ApiVersion), {});
        QCOMPARE(emptyRes.sessionId, QStringLiteral("REJECTED"));
        QVERIFY(!bridge->isBridgeRegistered());

        // Too-old protocol version is rejected.
        const auto oldRes = bridge->registerBridge(QStringLiteral("test-comp"), QStringLiteral("0"), {});
        QCOMPARE(oldRes.sessionId, QStringLiteral("REJECTED"));
        QVERIFY(!bridge->isBridgeRegistered());

        // Direct valid registration succeeds in ExternalBridge mode.
        const auto okRes =
            bridge->registerBridge(QStringLiteral("test-comp"), QString::number(PhosphorProtocol::Service::ApiVersion),
                                   {QStringLiteral("borderless")});
        QVERIFY(!okRes.sessionId.isEmpty());
        QVERIFY(okRes.sessionId != QLatin1String("REJECTED"));
        QVERIFY(!QUuid::fromString(okRes.sessionId).isNull());
        QVERIFY(bridge->isBridgeRegistered());
        QCOMPARE(bridge->bridgeName(), QStringLiteral("test-comp"));
        QVERIFY(bridge->hasCapability(QStringLiteral("borderless")));
        QVERIFY(!bridge->isBridgeService(QStringLiteral(":1.42")));

        // Empty compositor name defaults to "in-process" and preserves isBridgeRegistered().
        bridge->setInProcessCompositor(QString(), QString(), {QStringLiteral("animation")});
        QVERIFY(bridge->isInProcessCompositor());
        QVERIFY(bridge->isBridgeRegistered());
        QCOMPARE(bridge->bridgeName(), QStringLiteral("in-process"));
        QCOMPARE(bridge->bridgeVersion(), QString::number(PhosphorProtocol::Service::ApiVersion));
        QVERIFY(bridge->hasCapability(QStringLiteral("animation")));
        QVERIFY(!bridge->isBridgeService(QStringLiteral(":1.42")));
        QVERIFY(!DbusHelpers::isBridgeCaller(bridge, QStringLiteral(":1.42")));

        const auto blockedRes =
            bridge->registerBridge(QStringLiteral("other"), QString::number(PhosphorProtocol::Service::ApiVersion), {});
        QCOMPARE(blockedRes.sessionId, QStringLiteral("REJECTED"));
        QCOMPARE(bridge->bridgeName(), QStringLiteral("in-process"));

        // Direct C++ call to compositor-only slot succeeds without bus context.
        QSignalSpy modSpy(bridge, &CompositorBridgeAdaptor::modifierStateChanged);
        bridge->reportModifierState(1, 2);
        QCOMPARE(modSpy.size(), 1);
    }

    void externalBridgeIdentityCheckAdmitsAndRefusesOverDBus()
    {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            QSKIP("No private session D-Bus available");
        }

        TestBusHost host;
        auto* bridge = new CompositorBridgeAdaptor(&host);
        const QString path = QStringLiteral("/TestPlacementDBusExternalBridge");
        QVERIFY(bus.registerObject(path, &host, QDBusConnection::ExportAdaptors));
        auto cleanupObj = qScopeGuard([&]() {
            bus.unregisterObject(path);
        });

        QDBusConnection trustedPeer =
            QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("peer-trusted"));
        QDBusConnection roguePeer =
            QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("peer-rogue"));
        auto cleanupPeers = qScopeGuard([]() {
            QDBusConnection::disconnectFromBus(QStringLiteral("peer-trusted"));
            QDBusConnection::disconnectFromBus(QStringLiteral("peer-rogue"));
        });
        QVERIFY(trustedPeer.isConnected());
        QVERIFY(roguePeer.isConnected());

        const QString trustedName = trustedPeer.baseService();
        bridge->setCompositorIdentityCheck([trustedName](const QString& caller) {
            return caller == trustedName;
        });

        const auto callRegister = [&](QDBusConnection& conn, const QString& name) {
            QDBusMessage msg = QDBusMessage::createMethodCall(
                bus.baseService(), path, QStringLiteral("org.phosphor_works.Placement.CompositorBridge"),
                QStringLiteral("registerBridge"));
            msg << name << QString::number(PhosphorProtocol::Service::ApiVersion) << QStringList{};
            return conn.asyncCall(msg);
        };

        // Untrusted peer is rejected.
        QDBusPendingCall rogueReg = callRegister(roguePeer, QStringLiteral("rogue"));
        QTRY_VERIFY(rogueReg.isFinished());
        QDBusPendingReply<PhosphorProtocol::BridgeRegistrationResult> rogueReply(rogueReg);
        QVERIFY(rogueReply.isValid());
        QCOMPARE(rogueReply.value().sessionId, QStringLiteral("REJECTED"));

        // Trusted peer is admitted and can invoke compositor-only slots.
        QDBusPendingCall okReg = callRegister(trustedPeer, QStringLiteral("trusted-comp"));
        QTRY_VERIFY(okReg.isFinished());
        QDBusPendingReply<PhosphorProtocol::BridgeRegistrationResult> okReply(okReg);
        QVERIFY(okReply.isValid());
        QVERIFY(!okReply.value().sessionId.isEmpty());
        QVERIFY(okReply.value().sessionId != QLatin1String("REJECTED"));
        QVERIFY(!QUuid::fromString(okReply.value().sessionId).isNull());
        QVERIFY(bridge->isBridgeService(trustedName));

        QSignalSpy modSpy(bridge, &CompositorBridgeAdaptor::modifierStateChanged);
        QDBusMessage okMod = QDBusMessage::createMethodCall(
            bus.baseService(), path, QStringLiteral("org.phosphor_works.Placement.CompositorBridge"),
            QStringLiteral("reportModifierState"));
        okMod << 1 << 2;
        QDBusPendingCall okModCall = trustedPeer.asyncCall(okMod);
        QTRY_VERIFY(okModCall.isFinished());
        QCOMPARE(okModCall.reply().type(), QDBusMessage::ReplyMessage);
        QCOMPARE(modSpy.size(), 1);

        // Untrusted peer is still refused on compositor-only slots.
        QDBusPendingCall rogueModCall = roguePeer.asyncCall(okMod);
        QTRY_VERIFY(rogueModCall.isFinished());
        QCOMPARE(rogueModCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(rogueModCall.reply().errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
    }

    void inProcessModeRejectsExternalBusCallsOverDBus()
    {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            QSKIP("No private session D-Bus available");
        }

        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        StubOverlayService stubOverlay;
        TestBusHost host;
        auto* bridge = new CompositorBridgeAdaptor(&host);
        bridge->setInProcessCompositor(QStringLiteral("embedded-compositor"),
                                       QString::number(PhosphorProtocol::Service::ApiVersion),
                                       {QStringLiteral("borderless")});

        PhosphorZones::ZoneDetector detector(&host);
        PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")), &host);
        PhosphorZones::LayoutRegistry layouts(&ruleStore, QStringLiteral("test-layouts"), &host);
        PhosphorEngineRuntime::Settings settings(&host);
        PhosphorEngineRuntime::OverlayControlService overlayControl(&stubOverlay, &detector, &layouts, nullptr,
                                                                    &settings, &host);
        auto* overlay = new OverlayAdaptor(&overlayControl, &stubOverlay, &host, false);
        QVERIFY(!overlay->isCompositorPeer(bus.baseService()));

        const QString objectPath = QStringLiteral("/TestPlacementDBusInProcess");
        QVERIFY(bus.registerObject(objectPath, &host, QDBusConnection::ExportAdaptors));
        auto cleanupObj = qScopeGuard([&]() {
            bus.unregisterObject(objectPath);
        });

        QDBusConnection peerBus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("peer"));
        auto cleanupPeer = qScopeGuard([]() {
            QDBusConnection::disconnectFromBus(QStringLiteral("peer"));
        });
        QVERIFY(peerBus.isConnected());

        // External registerBridge() must be rejected in in-process mode.
        QDBusMessage regMsg = QDBusMessage::createMethodCall(
            bus.baseService(), objectPath, QStringLiteral("org.phosphor_works.Placement.CompositorBridge"),
            QStringLiteral("registerBridge"));
        regMsg << QStringLiteral("rogue") << QString::number(PhosphorProtocol::Service::ApiVersion) << QStringList{};
        QDBusPendingCall regCall = peerBus.asyncCall(regMsg);
        QTRY_VERIFY(regCall.isFinished());
        QDBusPendingReply<PhosphorProtocol::BridgeRegistrationResult> regReply(regCall);
        QVERIFY2(regReply.isValid(), qPrintable(regReply.error().message()));
        QCOMPARE(regReply.value().sessionId, QStringLiteral("REJECTED"));

        // External reportModifierState() must be denied with AccessDenied.
        QSignalSpy modSpy(bridge, &CompositorBridgeAdaptor::modifierStateChanged);
        QDBusMessage modMsg = QDBusMessage::createMethodCall(
            bus.baseService(), objectPath, QStringLiteral("org.phosphor_works.Placement.CompositorBridge"),
            QStringLiteral("reportModifierState"));
        modMsg << 4 << 1;
        QDBusPendingCall modCall = peerBus.asyncCall(modMsg);
        QTRY_VERIFY(modCall.isFinished());
        QCOMPARE(modCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(modCall.reply().errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
        QCOMPARE(modSpy.size(), 0);

        // External setSnapAssistThumbnail() must be denied with AccessDenied in in-process mode.
        QDBusMessage thumbMsg = QDBusMessage::createMethodCall(bus.baseService(), objectPath,
                                                               QStringLiteral("org.phosphor_works.Placement.Overlay"),
                                                               QStringLiteral("setSnapAssistThumbnail"));
        thumbMsg << QUuid::createUuid().toString() << 4 << 4 << QByteArray(64, '\0');
        QDBusPendingCall thumbCall = peerBus.asyncCall(thumbMsg);
        QTRY_VERIFY(thumbCall.isFinished());
        QCOMPARE(thumbCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(thumbCall.reply().errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
        QCOMPARE(stubOverlay.thumbnailCalls, 0);

        // External showSnapAssist() must also be denied with AccessDenied in in-process mode.
        QDBusMessage snapAssistMsg = QDBusMessage::createMethodCall(
            bus.baseService(), objectPath, QStringLiteral("org.phosphor_works.Placement.Overlay"),
            QStringLiteral("showSnapAssist"));
        snapAssistMsg << QStringLiteral("DP-1") << QVariant::fromValue(PhosphorProtocol::EmptyZoneList{})
                      << QVariant::fromValue(PhosphorProtocol::SnapAssistCandidateList{});
        QDBusPendingCall snapAssistCall = peerBus.asyncCall(snapAssistMsg);
        QTRY_VERIFY(snapAssistCall.isFinished());
        QCOMPARE(snapAssistCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(snapAssistCall.reply().errorName(), QStringLiteral("org.freedesktop.DBus.Error.AccessDenied"));
    }

    /// The dma-buf verb answers twice: accepted, and notReady. Only an
    /// importer that does not know yet whether it can import sets notReady,
    /// so the producer does not count that refusal as a capability verdict.
    void dmabufThumbnailAnswersNotReadyApart()
    {
        using PhosphorEngineRuntime::DmabufThumbnailResult;
        QTemporaryDir tmpDir;
        QVERIFY(tmpDir.isValid());
        StubOverlayService stubOverlay;
        TestBusHost host;
        PhosphorZones::ZoneDetector detector(&host);
        PhosphorRules::RuleStore ruleStore(tmpDir.filePath(QStringLiteral("rules.json")), &host);
        PhosphorZones::LayoutRegistry layouts(&ruleStore, QStringLiteral("test-layouts"), &host);
        PhosphorEngineRuntime::Settings settings(&host);
        PhosphorEngineRuntime::OverlayControlService overlayControl(&stubOverlay, &detector, &layouts, nullptr,
                                                                    &settings, &host);
        auto* overlay = new OverlayAdaptor(&overlayControl, &stubOverlay, &host);

        QFile buffer(QStringLiteral("/dev/null"));
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        const QDBusUnixFileDescriptor fd(buffer.handle());
        const QDBusUnixFileDescriptor fence(buffer.handle());
        const QString handle = QUuid::createUuid().toString();
        const auto push = [&](bool& notReady) {
            notReady = true;
            return overlay->setWindowThumbnailDmabuf(handle, 64, 64, 0x34325241, 0, 256, 0, fd, fence, notReady);
        };

        bool notReady = true;
        stubOverlay.dmabufResult = DmabufThumbnailResult::Accepted;
        QVERIFY(push(notReady));
        QVERIFY(!notReady);
        stubOverlay.dmabufResult = DmabufThumbnailResult::Refused;
        QVERIFY(!push(notReady));
        QVERIFY(!notReady);
        stubOverlay.dmabufResult = DmabufThumbnailResult::NotReady;
        QVERIFY(!push(notReady));
        QVERIFY(notReady);
        QCOMPARE(stubOverlay.thumbnailCalls, 3);

        // A buffer that the adaptor refuses itself is a refusal, never
        // notReady, whatever the importer would answer.
        QVERIFY(!overlay->setWindowThumbnailDmabuf(handle, 0, 64, 0x34325241, 0, 256, 0, fd, fence, notReady));
        QVERIFY(!notReady);
        QCOMPARE(stubOverlay.thumbnailCalls, 3);
    }

    /// The answer is empty when the mode is chosen. Else it is the name of the reason.
    void chooseModeAnswersWithTheReason()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        TestBusHost host;
        PhosphorRules::RuleStore ruleStore(folder.filePath(QStringLiteral("rules.json")));
        PhosphorZones::LayoutRegistry layouts(&ruleStore, QStringLiteral("test-layouts"), &host);
        PhosphorEngineRuntime::Settings settings(&ruleStore, &host);
        PhosphorEngineRuntime::LayoutService service(&layouts, &host);
        service.setSettings(&settings);
        LayoutAdaptor adaptor(&service, &host);
        const QString screen = QStringLiteral("Vendor:Model:1");
        QCOMPARE(adaptor.chooseMode(QString(), 1, QString(), 1, QString()), QStringLiteral("wrong_value"));
        QCOMPARE(adaptor.chooseMode(screen, 1, QString(), 1, QString()), QString());
        QCOMPARE(int(layouts.modeForScreen(screen, 1, QString())), 1);
        QVERIFY(settings.setDisabledMonitors(PhosphorZones::AssignmentEntry::Snapping, {screen}));
        QCOMPARE(adaptor.chooseMode(screen, 1, QString(), 0, QString()), QStringLiteral("screen_off"));
        QCOMPARE(int(layouts.modeForScreen(screen, 1, QString())), 1);
    }

    void controlAdaptorCallbacksAndLifecycle()
    {
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            QSKIP("No private session D-Bus available");
        }

        // Declare promises before host so they outlive ControlAdaptor on early failure.
        QPromise<QString> okPromise;
        QPromise<QString> cancelPromise;
        QPromise<QString> detachPromise;

        TestBusHost host;
        PhosphorEngineRuntime::ControlService service(nullptr, nullptr, nullptr, nullptr, &host);
        auto* control = new ControlAdaptor(&service, &host);

        int quitCalls = 0;
        control->setQuitHandler([&quitCalls]() {
            ++quitCalls;
        });
        control->quit();
        QCOMPARE(quitCalls, 1);

        const QString objectPath = QStringLiteral("/TestPlacementDBusControl");
        QVERIFY(bus.registerObject(objectPath, &host, QDBusConnection::ExportAdaptors));
        auto cleanupObj = qScopeGuard([&]() {
            bus.unregisterObject(objectPath);
        });

        QDBusConnection peerBus =
            QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("peer-control"));
        auto cleanupPeer = qScopeGuard([]() {
            QDBusConnection::disconnectFromBus(QStringLiteral("peer-control"));
        });
        QVERIFY(peerBus.isConnected());

        const auto callReport = [&]() {
            QDBusMessage msg = QDBusMessage::createMethodCall(bus.baseService(), objectPath,
                                                              QStringLiteral("org.phosphor_works.Placement.Control"),
                                                              QStringLiteral("generateSupportReport"));
            msg << 15;
            return peerBus.asyncCall(msg);
        };

        // Unconfigured provider returns NotSupported.
        QDBusPendingCall unsupportedCall = callReport();
        QTRY_VERIFY(unsupportedCall.isFinished());
        QCOMPARE(unsupportedCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(unsupportedCall.reply().errorName(), QStringLiteral("org.freedesktop.DBus.Error.NotSupported"));

        // Configured provider returns delayed reply; concurrent call returns Busy.
        okPromise.start();
        bool providerCalled = false;
        control->setSupportReportProvider([&okPromise, &providerCalled](int) {
            providerCalled = true;
            return okPromise.future();
        });

        QDBusPendingCall firstCall = callReport();
        QTRY_VERIFY(providerCalled);
        QDBusPendingCall secondCall = callReport();
        QTRY_VERIFY(secondCall.isFinished());
        QCOMPARE(secondCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(secondCall.reply().errorName(), QString(PhosphorProtocol::Service::Error::Busy));

        okPromise.addResult(QStringLiteral("report-body"));
        okPromise.finish();
        QTRY_VERIFY(firstCall.isFinished());
        QDBusPendingReply<QString> firstReply(firstCall);
        QVERIFY2(firstReply.isValid(), qPrintable(firstReply.error().message()));
        QCOMPARE(firstReply.value(), QStringLiteral("report-body"));

        // Canceled future replies with Failed and clears busy state.
        cancelPromise.start();
        providerCalled = false;
        control->setSupportReportProvider([&cancelPromise, &providerCalled](int) {
            providerCalled = true;
            return cancelPromise.future();
        });
        QDBusPendingCall canceledCall = callReport();
        QTRY_VERIFY(providerCalled);
        cancelPromise.future().cancel();
        cancelPromise.finish();
        QTRY_VERIFY(canceledCall.isFinished());
        QCOMPARE(canceledCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(canceledCall.reply().errorName(), QStringLiteral("org.freedesktop.DBus.Error.Failed"));

        // Detaching while a report is in-flight replies Shutdown immediately, and
        // late calls (including quit()) after detach do not invoke handlers.
        detachPromise.start();
        providerCalled = false;
        control->setSupportReportProvider([&detachPromise, &providerCalled](int) {
            providerCalled = true;
            return detachPromise.future();
        });
        QDBusPendingCall inFlightCall = callReport();
        QTRY_VERIFY(providerCalled);

        control->detach();
        QTRY_VERIFY(inFlightCall.isFinished());
        QCOMPARE(inFlightCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(inFlightCall.reply().errorName(), QString(PhosphorProtocol::Service::Error::Shutdown));
        detachPromise.finish();

        QDBusPendingCall detachedCall = callReport();
        QTRY_VERIFY(detachedCall.isFinished());
        QCOMPARE(detachedCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(detachedCall.reply().errorName(), QString(PhosphorProtocol::Service::Error::Shutdown));

        control->quit();
        QCOMPARE(quitCalls, 1);

        // Destroying ControlAdaptor while a report is in-flight replies Shutdown.
        QPromise<QString> destroyPromise;
        destroyPromise.start();
        PhosphorEngineRuntime::ControlService tempService(nullptr, nullptr, nullptr, nullptr, nullptr);
        auto tempHost = std::make_unique<TestBusHost>();
        auto* tempControl = new ControlAdaptor(&tempService, tempHost.get());
        bool tempCalled = false;
        tempControl->setSupportReportProvider([&destroyPromise, &tempCalled](int) {
            tempCalled = true;
            return destroyPromise.future();
        });
        const QString tempPath = QStringLiteral("/TestPlacementDBusControlDestroy");
        QVERIFY(bus.registerObject(tempPath, tempHost.get(), QDBusConnection::ExportAdaptors));
        QDBusMessage tempMsg = QDBusMessage::createMethodCall(bus.baseService(), tempPath,
                                                              QStringLiteral("org.phosphor_works.Placement.Control"),
                                                              QStringLiteral("generateSupportReport"));
        tempMsg << 5;
        QDBusPendingCall destroyCall = peerBus.asyncCall(tempMsg);
        QTRY_VERIFY(tempCalled);
        bus.unregisterObject(tempPath);
        tempHost.reset();
        QTRY_VERIFY(destroyCall.isFinished());
        QCOMPARE(destroyCall.reply().type(), QDBusMessage::ErrorMessage);
        QCOMPARE(destroyCall.reply().errorName(), QString(PhosphorProtocol::Service::Error::Shutdown));
        destroyPromise.finish();
    }
};

QTEST_GUILESS_MAIN(TestPlacementDBus)
#include "test_placement_dbus.moc"
