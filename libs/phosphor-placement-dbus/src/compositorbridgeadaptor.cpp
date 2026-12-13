// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementDBus/CompositorBridgeAdaptor.h>
#include <PhosphorPlacementDBus/DBusHelpers.h>

#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorProtocol/BridgeMarshalling.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QDBusConnection>
#include <QDBusContext>
#include <QDBusMessage>
#include <QUuid>

#include <optional>

namespace PhosphorPlacementDBus {

using namespace PhosphorEngineRuntime;

namespace {
constexpr int DaemonApiVersion = PhosphorProtocol::Service::ApiVersion;
constexpr int DaemonMinPeerApiVersion = PhosphorProtocol::Service::MinPeerApiVersion;
} // namespace

CompositorBridgeAdaptor::CompositorBridgeAdaptor(QObject* parent)
    : QDBusAbstractAdaptor(parent)
{
}

void CompositorBridgeAdaptor::setInProcessCompositor(const QString& compositorName, const QString& version,
                                                     const QStringList& capabilities)
{
    m_inProcessCompositor = true;
    m_bridgeName = compositorName.isEmpty() ? QStringLiteral("in-process") : compositorName;
    m_bridgeVersion = version.isEmpty() ? QString::number(DaemonApiVersion) : version;
    m_capabilities = capabilities;
    m_bridgeService.clear();
    m_compositorIdentityCheck = {};
    m_identityRefusalLogged = false;
    m_occupiedRefusalLogged = false;
}

PhosphorProtocol::BridgeRegistrationResult CompositorBridgeAdaptor::registerBridge(const QString& compositorName,
                                                                                   const QString& version,
                                                                                   const QStringList& capabilities)
{
    const auto rejected = [&compositorName] {
        PhosphorProtocol::BridgeRegistrationResult result;
        result.apiVersion = QString::number(DaemonApiVersion);
        result.bridgeName = compositorName;
        result.sessionId = QStringLiteral("REJECTED");
        return result;
    };

    if (m_inProcessCompositor) {
        if (!m_occupiedRefusalLogged) {
            m_occupiedRefusalLogged = true;
            qCWarning(lcDbusWindow) << "Compositor bridge REJECTED: host uses an in-process compositor ("
                                    << m_bridgeName << ")";
        } else {
            qCDebug(lcDbusWindow) << "Compositor bridge REJECTED: host uses an in-process compositor";
        }
        return rejected();
    }

    if (compositorName.isEmpty()) {
        qCWarning(lcDbusWindow) << "Compositor bridge REJECTED: empty compositorName";
        return rejected();
    }

    const int peerApiVersion = version.toInt();
    if (peerApiVersion < DaemonMinPeerApiVersion) {
        qCWarning(lcDbusWindow) << "Compositor bridge REJECTED: peer apiVersion" << peerApiVersion << "is below minimum"
                                << DaemonMinPeerApiVersion << "(compositor:" << compositorName << ").";
        return rejected();
    }

    const std::optional<QString> served = DbusHelpers::busCallerOf(this, QLatin1StringView("registerBridge"));
    const QString caller = served.value_or(QString());

    if (served && !(m_compositorIdentityCheck && m_compositorIdentityCheck(caller))) {
        if (!m_identityRefusalLogged) {
            m_identityRefusalLogged = true;
            qCWarning(lcDbusWindow) << "Compositor bridge REJECTED:" << caller
                                    << "is not the compositor (further refusals log at debug)";
        } else {
            qCDebug(lcDbusWindow) << "Compositor bridge REJECTED:" << caller << "is not the compositor";
        }
        return rejected();
    }

    if (served && !m_bridgeService.isEmpty() && caller != m_bridgeService
        && !bridgeServiceGone(DbusHelpers::busContext(this))) {
        if (!m_occupiedRefusalLogged) {
            m_occupiedRefusalLogged = true;
            qCWarning(lcDbusWindow) << "Compositor bridge REJECTED:" << caller << "tried to register while"
                                    << m_bridgeService << "is still registered (further refusals log at debug)";
        } else {
            qCDebug(lcDbusWindow) << "Compositor bridge REJECTED:" << caller << "while" << m_bridgeService
                                  << "is still registered";
        }
        return rejected();
    }

    if (!m_bridgeName.isEmpty()) {
        qCWarning(lcDbusWindow) << "Compositor bridge re-registration: replacing" << m_bridgeName << m_bridgeVersion
                                << "with" << compositorName << version;
    }

    m_bridgeName = compositorName;
    m_bridgeVersion = version;
    m_capabilities = capabilities;
    m_bridgeService = caller;
    m_identityRefusalLogged = false;
    m_occupiedRefusalLogged = false;

    qCInfo(lcDbusWindow) << "Compositor bridge registered:" << compositorName << "apiVersion=" << version
                         << "capabilities:" << capabilities;

    Q_EMIT bridgeRegistered(compositorName, version, capabilities);

    PhosphorProtocol::BridgeRegistrationResult result;
    result.apiVersion = QString::number(DaemonApiVersion);
    result.bridgeName = compositorName;
    result.sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return result;
}

bool CompositorBridgeAdaptor::bridgeServiceGone(const QDBusContext* context) const
{
    if (!context) {
        return false;
    }
    QDBusMessage query =
        QDBusMessage::createMethodCall(QStringLiteral("org.freedesktop.DBus"), QStringLiteral("/org/freedesktop/DBus"),
                                       QStringLiteral("org.freedesktop.DBus"), QStringLiteral("NameHasOwner"));
    query << m_bridgeService;
    const QDBusMessage answer =
        context->connection().call(query, QDBus::Block, PhosphorProtocol::Service::SyncCallTimeoutMs);
    return answer.type() == QDBusMessage::ReplyMessage && !answer.arguments().isEmpty()
        && !answer.arguments().constFirst().toBool();
}

void CompositorBridgeAdaptor::reportModifierState(int modifiers, int mouseButtons)
{
    if (!DbusHelpers::admitCompositorReport(this, QLatin1StringView(__func__))) {
        return;
    }
    Q_EMIT modifierStateChanged(modifiers, mouseButtons);
}

} // namespace PhosphorPlacementDBus
