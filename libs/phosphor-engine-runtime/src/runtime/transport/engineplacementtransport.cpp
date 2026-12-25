// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRuntime/EnginePlacementTransport.h>

#include "engineplacementtransport_internal.h"

#include <PhosphorEngineRuntime/AutotileService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/OverlayControlService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>

#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/Registration.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorScreens/PhysicalScreen.h>
#include <PhosphorScreens/VirtualScreen.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLatin1String>
#include <QMetaMethod>
#include <QPoint>
#include <QRect>
#include <QSize>
#include <QUuid>

#include <algorithm>
#include <memory>
#include <utility>

namespace PhosphorEngineRuntime {

using namespace EngineTransportDetail;
namespace Interface = PhosphorProtocol::Service::Interface;

namespace {

constexpr int kMaxReportedPixelExtent = 65535;
constexpr QLatin1String kKeyPhysicalScreenId{"physicalScreenId"};
constexpr QLatin1String kKeyScreens{"screens"};
constexpr QLatin1String kKeyId{"id"};
constexpr QLatin1String kKeyIndex{"index"};
constexpr QLatin1String kKeyDisplayName{"displayName"};
constexpr QLatin1String kKeyRegion{"region"};
constexpr QLatin1String kKeyX{"x"};
constexpr QLatin1String kKeyY{"y"};
constexpr QLatin1String kKeyWidth{"width"};
constexpr QLatin1String kKeyHeight{"height"};

QByteArray normalizeSlotName(const char* slot)
{
    if (!slot || slot[0] == '\0') {
        return {};
    }
    // Strip the leading code added by Qt's SLOT() / SIGNAL() macros ('1' / '2').
    if (slot[0] == '1' || slot[0] == '2') {
        ++slot;
    }
    return QMetaObject::normalizedSignature(slot);
}

QString serializeVirtualScreenConfig(const QString& physicalScreenId, const PhosphorScreens::VirtualScreenConfig& cfg)
{
    QJsonObject root;
    root[kKeyPhysicalScreenId] = physicalScreenId;

    QJsonArray screensArr;
    for (const auto& vs : cfg.screens) {
        QJsonObject screenObj;
        screenObj[kKeyId] = vs.id;
        screenObj[kKeyIndex] = vs.index;
        screenObj[kKeyDisplayName] = vs.displayName;
        screenObj[kKeyRegion] = QJsonObject{
            {kKeyX, vs.region.x()},
            {kKeyY, vs.region.y()},
            {kKeyWidth, vs.region.width()},
            {kKeyHeight, vs.region.height()},
        };
        screensArr.append(screenObj);
    }
    root[kKeyScreens] = screensArr;
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

bool isRelayedScreenSignal(const QString& signalName)
{
    return signalName == QLatin1String("virtualScreensChanged") || signalName == QLatin1String("screenAdded")
        || signalName == QLatin1String("screenRemoved") || signalName == QLatin1String("screenGeometryChanged")
        || signalName == QLatin1String("availableGeometryChanged");
}

} // namespace

/// Takes a signal with any arguments. It has no Q_OBJECT, so the signal arrives
/// as the first method after the ones of QObject, as in QSignalSpy.
class EnginePlacementTransport::SignalObserver final : public QObject
{
public:
    SignalObserver(const QMetaMethod& signal, SignalHandler handler)
        : m_signal(signal)
        , m_handler(std::move(handler))
    {
    }

    int qt_metacall(QMetaObject::Call call, int id, void** arguments) override
    {
        id = QObject::qt_metacall(call, id, arguments);
        if (id < 0 || call != QMetaObject::InvokeMetaMethod) {
            return id;
        }
        if (id == 0) {
            QVariantList values;
            values.reserve(m_signal.parameterCount());
            for (int i = 0; i < m_signal.parameterCount(); ++i) {
                const QMetaType type = m_signal.parameterMetaType(i);
                const void* const value = arguments[i + 1];
                values.append(type == QMetaType::fromType<QVariant>() ? *static_cast<const QVariant*>(value)
                                                                      : QVariant(type, value));
            }
            // The handler can end the engine, and this object with it.
            const SignalHandler handler = m_handler;
            handler(values);
        }
        return -1;
    }

private:
    const QMetaMethod m_signal;
    const SignalHandler m_handler;
};

EnginePlacementTransport::EnginePlacementTransport(EngineRuntime* runtime, QObject* parent)
    : QObject(parent)
    , m_runtime(runtime)
{
    PhosphorProtocol::registerWireTypes();

    if (m_runtime) {
        m_servicesClosingConn = connect(m_runtime, &EngineRuntime::servicesClosing, this,
                                        &EnginePlacementTransport::detach, Qt::DirectConnection);
        ensureScreenSignalRelay();
    } else {
        m_detached = true;
    }
}

EnginePlacementTransport::~EnginePlacementTransport()
{
    detach();
}

void EnginePlacementTransport::detach()
{
    if (m_detached) {
        return;
    }
    m_detached = true;

    if (m_servicesClosingConn) {
        disconnect(m_servicesClosingConn);
        m_servicesClosingConn = {};
    }
    disconnectScreenSignalRelay();

    for (const TrackedConnection& entry : std::as_const(m_signalConnections)) {
        if (entry.connection) {
            QObject::disconnect(entry.connection);
        }
    }
    m_signalConnections.clear();
    m_observers.clear();
    m_runtime.clear();
}

bool EnginePlacementTransport::isDetached() const noexcept
{
    return m_detached || m_runtime.isNull();
}

void EnginePlacementTransport::disconnectScreenSignalRelay()
{
    for (const QMetaObject::Connection& conn : std::as_const(m_screenRelayConns)) {
        if (conn) {
            disconnect(conn);
        }
    }
    m_screenRelayConns.clear();
    m_relayedScreenManager.clear();
}

void EnginePlacementTransport::emitForEffectiveScreens(const QString& physicalScreenId,
                                                       const std::function<void(const QString&)>& emitFn)
{
    if (physicalScreenId.isEmpty() || !emitFn) {
        return;
    }
    PhosphorScreens::ScreenManager* mgr = isDetached() ? nullptr : m_runtime->screenManager();
    if (mgr && mgr->hasVirtualScreens(physicalScreenId)) {
        const QStringList ids = mgr->virtualScreenIdsFor(physicalScreenId);
        for (const QString& id : ids) {
            emitFn(id);
        }
        return;
    }
    emitFn(physicalScreenId);
}

void EnginePlacementTransport::ensureScreenSignalRelay()
{
    if (isDetached()) {
        return;
    }
    PhosphorScreens::ScreenManager* mgr = m_runtime->screenManager();
    if (!mgr || m_relayedScreenManager == mgr) {
        return;
    }
    disconnectScreenSignalRelay();
    m_relayedScreenManager = mgr;

    m_screenRelayConns.push_back(connect(mgr, &PhosphorScreens::ScreenManager::virtualScreensChanged, this,
                                         &EnginePlacementTransport::virtualScreensChanged));
    m_screenRelayConns.push_back(connect(mgr, &PhosphorScreens::ScreenManager::virtualScreenRegionsChanged, this,
                                         &EnginePlacementTransport::virtualScreensChanged));
    m_screenRelayConns.push_back(connect(mgr, &PhosphorScreens::ScreenManager::screenAdded, this,
                                         [this](const PhosphorScreens::PhysicalScreen& s) {
                                             emitForEffectiveScreens(s.identifier, [this](const QString& id) {
                                                 Q_EMIT screenAdded(id);
                                             });
                                         }));
    m_screenRelayConns.push_back(connect(mgr, &PhosphorScreens::ScreenManager::screenRemoved, this,
                                         [this](const PhosphorScreens::PhysicalScreen& s) {
                                             emitForEffectiveScreens(s.identifier, [this](const QString& id) {
                                                 Q_EMIT screenRemoved(id);
                                             });
                                         }));
    m_screenRelayConns.push_back(connect(mgr, &PhosphorScreens::ScreenManager::screenGeometryChanged, this,
                                         [this](const PhosphorScreens::PhysicalScreen& s) {
                                             emitForEffectiveScreens(s.identifier, [this](const QString& id) {
                                                 Q_EMIT screenGeometryChanged(id);
                                             });
                                         }));
    m_screenRelayConns.push_back(connect(mgr, &PhosphorScreens::ScreenManager::availableGeometryChanged, this,
                                         [this](const PhosphorScreens::PhysicalScreen& s, const QRect& /*available*/) {
                                             emitForEffectiveScreens(s.identifier, [this](const QString& id) {
                                                 Q_EMIT availableGeometryChanged(id);
                                             });
                                         }));
}

void EnginePlacementTransport::pruneDeadConnections()
{
    m_signalConnections.erase(std::remove_if(m_signalConnections.begin(), m_signalConnections.end(),
                                             [](const TrackedConnection& entry) {
                                                 return !entry.connection || entry.sender.isNull()
                                                     || entry.receiver.isNull();
                                             }),
                              m_signalConnections.end());
}

QObject* EnginePlacementTransport::signalSenderForInterface(const QString& interface, const QString& signalName)
{
    if (isDetached()) {
        return nullptr;
    }
    if (interface == Interface::CompositorBridge) {
        return this;
    }
    if (interface == Interface::Screen) {
        ensureScreenSignalRelay();
        return isRelayedScreenSignal(signalName) ? this : nullptr;
    }
    if (interface == Interface::WindowTracking) {
        return m_runtime->windowTracker();
    }
    if (interface == Interface::WindowDrag) {
        return m_runtime->dragResolver();
    }
    if (interface == Interface::Tiling) {
        return m_runtime->tilingService();
    }
    if (interface == Interface::Autotile) {
        return m_runtime->autotileService();
    }
    if (interface == Interface::Scrolling) {
        return m_runtime->scrollingService();
    }
    if (interface == Interface::Settings) {
        return m_runtime->settingsService();
    }
    if (interface == Interface::Rules) {
        return m_runtime->ruleService();
    }
    if (interface == Interface::Overlay) {
        return m_runtime->overlayControlService();
    }
    if (interface == Interface::LayoutRegistry) {
        return m_runtime->layoutService();
    }
    return nullptr;
}

PhosphorCompositor::TransportReply EnginePlacementTransport::call(const QString& interface, const QString& method,
                                                                  const QVariantList& args)
{
    return dispatchCall(interface, method, args);
}

bool EnginePlacementTransport::observeSignal(const QString& interface, const QString& signalName, SignalHandler handler)
{
    QObject* const sender = signalSenderForInterface(interface, signalName);
    if (!sender || !handler) {
        return false;
    }
    const QMetaObject* const meta = sender->metaObject();
    for (int i = 0; i < meta->methodCount(); ++i) {
        const QMetaMethod signal = meta->method(i);
        if (signal.methodType() != QMetaMethod::Signal || signal.name() != signalName.toUtf8()) {
            continue;
        }
        auto observer = std::make_unique<SignalObserver>(signal, std::move(handler));
        if (!QMetaObject::connect(sender, i, observer.get(), QObject::staticMetaObject.methodCount(),
                                  Qt::DirectConnection)) {
            return false;
        }
        m_observers.push_back(std::move(observer));
        return true;
    }
    return false;
}

void EnginePlacementTransport::callAsync(QObject* context, const QString& interface, const QString& method,
                                         const QVariantList& args, ReplyCallback onReply, int /*timeoutMs*/)
{
    const bool detachedBeforeCall = isDetached();
    QPointer<EnginePlacementTransport> self(this);

    PhosphorCompositor::TransportReply reply = dispatchCall(interface, method, args);
    if (!self || !onReply) {
        return;
    }

    QPointer<QObject> guard(context);
    const bool hasContext = (context != nullptr);

    // Queue the reply after dispatchCall() returns. Any queued signal emitted
    // during the service call is already ahead of this callback in the FIFO
    // event queue.
    QMetaObject::invokeMethod(
        this,
        [this, detachedBeforeCall, guard, hasContext, cb = std::move(onReply), reply = std::move(reply)]() mutable {
            if (!detachedBeforeCall && isDetached()) {
                return;
            }
            if (hasContext && guard.isNull()) {
                return;
            }
            cb(reply);
        },
        Qt::QueuedConnection);
}

void EnginePlacementTransport::getPropertyAsync(QObject* context, const QString& interface, const QString& property,
                                                ReplyCallback onReply, int timeoutMs)
{
    callAsync(
        context, QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Get"), {interface, property},
        [onReply = std::move(onReply)](const PhosphorCompositor::TransportReply& reply) {
            if (!onReply) {
                return;
            }
            if (reply.ok && reply.count() < 1) {
                onReply(makeError(QString(kErrUnknownProperty), QStringLiteral("Empty property reply")));
                return;
            }
            onReply(reply);
        },
        timeoutMs);
}

void EnginePlacementTransport::callFireAndForget(QObject* /*context*/, const QString& interface, const QString& method,
                                                 const QVariantList& args, const QString& logContext)
{
    const PhosphorCompositor::TransportReply reply = dispatchCall(interface, method, args);
    if (!reply.ok) {
        qCWarning(lcDbus) << "EnginePlacementTransport:" << (logContext.isEmpty() ? method : logContext) << "failed on"
                          << interface << ":" << reply.errorMessage;
    }
}

void EnginePlacementTransport::sendOneWay(const QString& interface, const QString& method, const QVariantList& args)
{
    const PhosphorCompositor::TransportReply reply = dispatchCall(interface, method, args);
    if (!reply.ok) {
        qCDebug(lcDbus) << "EnginePlacementTransport: sendOneWay" << interface << method
                        << "failed:" << reply.errorMessage;
    }
}

bool EnginePlacementTransport::connectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                                             const char* slot)
{
    if (!receiver || isDetached()) {
        return false;
    }
    const QByteArray normalizedSlot = normalizeSlotName(slot);
    if (normalizedSlot.isEmpty()) {
        return false;
    }

    QObject* sender = signalSenderForInterface(interface, signalName);
    if (!sender) {
        qCWarning(lcDbus) << "EnginePlacementTransport: no signal sender for" << interface << signalName;
        return false;
    }

    const QMetaObject* recvMeta = receiver->metaObject();
    const int slotIndex = recvMeta->indexOfMethod(normalizedSlot.constData());
    if (slotIndex < 0) {
        qCWarning(lcDbus) << "EnginePlacementTransport: slot not found:" << normalizedSlot << "on"
                          << recvMeta->className();
        return false;
    }
    const QMetaMethod slotMethod = recvMeta->method(slotIndex);

    const QByteArray wantedSignal = signalName.toUtf8();
    const QMetaObject* senderMeta = sender->metaObject();
    QMetaMethod matchedSignal;
    for (int i = 0; i < senderMeta->methodCount(); ++i) {
        const QMetaMethod candidate = senderMeta->method(i);
        if (candidate.methodType() != QMetaMethod::Signal) {
            continue;
        }
        if (candidate.name() != wantedSignal) {
            continue;
        }
        if (QMetaObject::checkConnectArgs(candidate, slotMethod)) {
            matchedSignal = candidate;
            break;
        }
    }

    if (!matchedSignal.isValid()) {
        qCWarning(lcDbus) << "EnginePlacementTransport: signal" << signalName << "compatible with" << normalizedSlot
                          << "not found on" << senderMeta->className();
        return false;
    }

    pruneDeadConnections();

    for (const TrackedConnection& existing : std::as_const(m_signalConnections)) {
        if (existing.sender == sender && existing.receiver == receiver
            && existing.interface == interface && existing.signalName == signalName
            && existing.normalizedSlot == normalizedSlot && existing.connection) {
            return true;
        }
    }

    const QMetaObject::Connection conn =
        QObject::connect(sender, matchedSignal, receiver, slotMethod, Qt::QueuedConnection);
    if (!conn) {
        return false;
    }

    m_signalConnections.push_back(TrackedConnection{
        .sender = sender,
        .receiver = receiver,
        .interface = interface,
        .signalName = signalName,
        .normalizedSlot = normalizedSlot,
        .connection = conn,
    });
    return true;
}

void EnginePlacementTransport::disconnectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                                                const char* slot)
{
    if (!receiver) {
        return;
    }
    const QByteArray normalizedSlot = normalizeSlotName(slot);
    if (normalizedSlot.isEmpty()) {
        return;
    }

    for (auto it = m_signalConnections.begin(); it != m_signalConnections.end();) {
        const bool match = (it->receiver == receiver && it->interface == interface && it->signalName == signalName
                            && it->normalizedSlot == normalizedSlot);
        if (match) {
            if (it->connection) {
                QObject::disconnect(it->connection);
            }
            it = m_signalConnections.erase(it);
        } else {
            ++it;
        }
    }
}

void EnginePlacementTransport::loadSettingAsync(QObject* context, const QString& name,
                                                std::function<void(const QVariant&)> onValue)
{
    if (!onValue) {
        return;
    }
    callAsync(context, QString(Interface::Settings), QStringLiteral("getSetting"), {name},
              [onValue = std::move(onValue)](const PhosphorCompositor::TransportReply& reply) {
                  if (!reply.ok || !onValue) {
                      return;
                  }
                  const QVariant val = reply.unwrappedAt(0);
                  if (val.isValid()) {
                      onValue(val);
                  }
              });
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchPropertyGet(const QString& interface,
                                                                                 const QString& property)
{
    if (isDetached()) {
        return makeUnavailable(QStringLiteral("EnginePlacementTransport is detached"));
    }

    if (interface == Interface::Tiling) {
        TilingService* svc = m_runtime->tilingService();
        if (!svc) {
            return makeUnavailable(QStringLiteral("TilingService is not initialized"));
        }
        if (property == QLatin1String("enabled")) {
            return makeOk({svc->enabled()});
        }
        if (property == QLatin1String("managedScreens")) {
            return makeOk({svc->managedScreens()});
        }
        if (property == QLatin1String("activeLayouts")) {
            return makeOk({svc->activeLayouts()});
        }
    } else if (interface == Interface::Scrolling) {
        ScrollingService* svc = m_runtime->scrollingService();
        if (!svc) {
            return makeUnavailable(QStringLiteral("ScrollingService is not initialized"));
        }
        if (property == QLatin1String("scrollingScreens")) {
            return makeOk({svc->scrollingScreens()});
        }
        if (property == QLatin1String("scrollEffectBehaviour")) {
            return makeOk({svc->scrollEffectBehaviour()});
        }
        if (property == QLatin1String("scrollFocusScrollBlockedWindows")) {
            return makeOk({svc->scrollFocusScrollBlockedWindows()});
        }
        if (property == QLatin1String("stripEpochs")) {
            return makeOk({svc->stripEpochs()});
        }
    } else if (interface == Interface::Autotile) {
        AutotileService* svc = m_runtime->autotileService();
        if (!svc) {
            return makeUnavailable(QStringLiteral("AutotileService is not initialized"));
        }
        if (property == QLatin1String("algorithm")) {
            return makeOk({svc->algorithm()});
        }
        if (property == QLatin1String("masterRatio")) {
            return makeOk({svc->masterRatio()});
        }
        if (property == QLatin1String("masterCount")) {
            return makeOk({svc->masterCount()});
        }
        if (property == QLatin1String("innerGap")) {
            return makeOk({svc->innerGap()});
        }
        if (property == QLatin1String("outerGap")) {
            return makeOk({svc->outerGap()});
        }
        if (property == QLatin1String("smartGaps")) {
            return makeOk({svc->smartGaps()});
        }
        if (property == QLatin1String("focusNewWindows")) {
            return makeOk({svc->focusNewWindows()});
        }
    }

    return makeError(QString(kErrUnknownProperty),
                     QStringLiteral("Unknown property %1 on interface %2").arg(property, interface));
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchCompositorBridge(const QString& method,
                                                                                      const QVariantList& args)
{
    if (method == QLatin1String("registerBridge")) {
        QString compositorName;
        QString version;
        QStringList capabilities;
        if (!checkArity(args, 3) || !readArg(args, 0, compositorName) || !readArg(args, 1, version)
            || !readArg(args, 2, capabilities)) {
            return makeInvalidArgs(QString(Interface::CompositorBridge), method);
        }

        const auto makeRejected = [&compositorName]() {
            PhosphorProtocol::BridgeRegistrationResult result;
            result.apiVersion = QString::number(PhosphorProtocol::Service::ApiVersion);
            result.bridgeName = compositorName;
            result.sessionId = QStringLiteral("REJECTED");
            return makeOk({QVariant::fromValue(result)});
        };

        if (compositorName.isEmpty()) {
            qCWarning(lcDbusWindow) << "EnginePlacementTransport: compositor bridge REJECTED: empty compositorName";
            return makeRejected();
        }

        bool parsedOk = false;
        const int peerApiVersion = version.toInt(&parsedOk);
        if (!parsedOk || peerApiVersion < PhosphorProtocol::Service::MinPeerApiVersion) {
            qCWarning(lcDbusWindow) << "EnginePlacementTransport: compositor bridge REJECTED: peer apiVersion"
                                    << version << "is below minimum" << PhosphorProtocol::Service::MinPeerApiVersion
                                    << "(compositor:" << compositorName << ")";
            return makeRejected();
        }

        m_bridgeName = compositorName;
        m_bridgeVersion = version;
        m_capabilities = capabilities;

        m_runtime->compositorConnected(compositorName);
        Q_EMIT bridgeRegistered(compositorName, version, capabilities);

        PhosphorProtocol::BridgeRegistrationResult result;
        result.apiVersion = QString::number(PhosphorProtocol::Service::ApiVersion);
        result.bridgeName = compositorName;
        result.sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        return makeOk({QVariant::fromValue(result)});
    }

    if (method == QLatin1String("reportModifierState")) {
        int modifiers = 0;
        int mouseButtons = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, modifiers) || !readArg(args, 1, mouseButtons)) {
            return makeInvalidArgs(QString(Interface::CompositorBridge), method);
        }
        Q_EMIT modifierStateChanged(modifiers, mouseButtons);
        return makeOk();
    }

    return makeUnknownMethod(QString(Interface::CompositorBridge), method);
}

PhosphorCompositor::TransportReply EnginePlacementTransport::dispatchScreen(const QString& method,
                                                                            const QVariantList& args)
{
    PhosphorScreens::ScreenManager* mgr = m_runtime->screenManager();
    if (!mgr) {
        return makeUnavailable(QStringLiteral("ScreenManager is not initialized"));
    }

    if (method == QLatin1String("getVirtualScreenConfig")) {
        QString physicalScreenId;
        if (!checkArity(args, 1) || !readArg(args, 0, physicalScreenId)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        if (physicalScreenId.isEmpty() || PhosphorIdentity::VirtualScreenId::isVirtual(physicalScreenId)) {
            return makeOk({QString()});
        }
        return makeOk({serializeVirtualScreenConfig(physicalScreenId, mgr->virtualScreenConfig(physicalScreenId))});
    }

    if (method == QLatin1String("setAvailableGeometryFromKWin")) {
        QString screenName;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        if (!checkArity(args, 5) || !readArg(args, 0, screenName) || !readArg(args, 1, x) || !readArg(args, 2, y)
            || !readArg(args, 3, width) || !readArg(args, 4, height)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        mgr->setCompositorAvailableGeometry(screenName, QRect(x, y, width, height));
        return makeOk();
    }

    if (method == QLatin1String("setPixelSizeFromKWin")) {
        QString screenName;
        int width = 0;
        int height = 0;
        if (!checkArity(args, 3) || !readArg(args, 0, screenName) || !readArg(args, 1, width)
            || !readArg(args, 2, height)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        if (width == 0 && height == 0) {
            mgr->setCompositorPixelSize(screenName, QSize());
            return makeOk();
        }
        if (width <= 0 || height <= 0 || width > kMaxReportedPixelExtent || height > kMaxReportedPixelExtent) {
            qCWarning(lcDbus) << "EnginePlacementTransport: ignoring implausible pixel size" << width << "x" << height
                              << "for" << screenName;
            return makeOk();
        }
        mgr->setCompositorPixelSize(screenName, QSize(width, height));
        return makeOk();
    }

    if (method == QLatin1String("setPrimaryScreenFromKWin")) {
        QString connectorName;
        if (!checkArity(args, 1) || !readArg(args, 0, connectorName)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        m_primaryScreenOverride = connectorName;
        return makeOk();
    }

    if (method == QLatin1String("getScreens")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        return makeOk({mgr->effectiveScreenIds()});
    }

    if (method == QLatin1String("getPhysicalScreens")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        QStringList ids;
        const auto screens = mgr->screens();
        ids.reserve(screens.size());
        for (const auto& s : screens) {
            ids.append(s.identifier);
        }
        return makeOk({ids});
    }

    if (method == QLatin1String("getPrimaryScreen")) {
        if (!checkArity(args, 0)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        QString physId;
        if (!m_primaryScreenOverride.isEmpty()) {
            const auto screens = mgr->screens();
            for (const auto& s : screens) {
                if (s.name == m_primaryScreenOverride || s.identifier == m_primaryScreenOverride) {
                    physId = s.identifier;
                    break;
                }
            }
        }
        if (physId.isEmpty()) {
            physId = mgr->primaryScreen().identifier;
        }
        if (!physId.isEmpty() && mgr->hasVirtualScreens(physId)) {
            const QStringList vsIds = mgr->virtualScreenIdsFor(physId);
            if (!vsIds.isEmpty()) {
                return makeOk({vsIds.first()});
            }
        }
        return makeOk({physId});
    }

    if (method == QLatin1String("getAvailableGeometry")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        if (screenId.isEmpty()) {
            const auto primary = mgr->primaryScreen();
            return makeOk({primary.isValid() ? mgr->actualAvailableGeometry(primary) : QRect()});
        }
        return makeOk({mgr->screenAvailableGeometry(screenId)});
    }

    if (method == QLatin1String("getScreenGeometry")) {
        QString screenId;
        if (!checkArity(args, 1) || !readArg(args, 0, screenId)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        if (screenId.isEmpty()) {
            return makeOk({mgr->primaryScreen().geometry});
        }
        return makeOk({mgr->screenGeometry(screenId)});
    }

    if (method == QLatin1String("getEffectiveScreenAt")) {
        int x = 0;
        int y = 0;
        if (!checkArity(args, 2) || !readArg(args, 0, x) || !readArg(args, 1, y)) {
            return makeInvalidArgs(QString(Interface::Screen), method);
        }
        return makeOk({mgr->effectiveScreenAt(QPoint(x, y))});
    }

    return makeUnknownMethod(QString(Interface::Screen), method);
}

} // namespace PhosphorEngineRuntime
