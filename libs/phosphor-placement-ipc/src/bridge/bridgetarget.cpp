// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "bridgetarget.h"

#include <PhosphorPlacementIpc/BridgeSignals.h>
#include <PhosphorPlacementIpc/BridgeValues.h>
#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorCompositor/IPlacementTransport.h>
#include <PhosphorEngineRuntime/EnginePlacementTransport.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorIpc/IpcDescriptorChannel.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorIpc/UniqueFd.h>
#include <PhosphorProtocol/BridgeMarshalling.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QDBusUnixFileDescriptor>
#include <QJsonValue>
#include <QLatin1StringView>
#include <QLoggingCategory>
#include <QPointer>
#include <QStringList>
#include <QVariant>
#include <QVariantList>

#include <expected>
#include <optional>
#include <utility>
#include <vector>

namespace PhosphorPlacementIpc {

using namespace PhosphorIpc;
using PhosphorCompositor::TransportReply;
namespace Interface = PhosphorProtocol::Service::Interface;

namespace {
Q_LOGGING_CATEGORY(lcBridge, "org.phosphor.placementipc.bridge")

constexpr QLatin1StringView kName("name");
constexpr QLatin1StringView kApiVersion("apiVersion");
constexpr QLatin1StringView kCapabilities("capabilities");

/// The code for an error of the engine.
const char* codeOf(const QString& error)
{
    if (error == QLatin1StringView("org.freedesktop.DBus.Error.InvalidArgs")) {
        return ErrorCode::InvalidArg;
    }
    if (error == QLatin1StringView("org.freedesktop.DBus.Error.UnknownMethod")
        || error == QLatin1StringView("org.freedesktop.DBus.Error.UnknownProperty")) {
        return ErrorCode::NotSupported;
    }
    if (error == QLatin1StringView("org.freedesktop.DBus.Error.ServiceUnknown")) {
        return ErrorCode::Unavailable;
    }
    return ErrorCode::CallFailed;
}
} // namespace

BridgeTarget::BridgeTarget(PhosphorEngineRuntime::EngineRuntime* runtime, const HostOptions& options)
    : EngineTarget(runtime)
    , m_isCompositor(options.isCompositor)
    , m_descriptorSocket(options.descriptorSocket)
    , m_transport(std::make_unique<PhosphorEngineRuntime::EnginePlacementTransport>(runtime))
{
    if (!m_isCompositor) {
        qCWarning(lcBridge) << "no compositor can connect, because the host has no HostOptions::isCompositor";
    }
    for (const BridgeSignal& declared : bridgeSignals()) {
        const bool isObserved = m_transport->observeSignal(
            QString(declared.interface), QString(declared.name), [this, declared](const QVariantList& args) {
                if (m_connection == 0) {
                    return;
                }
                const std::expected<QJsonArray, int> values = bridgeValuesToJson(args);
                if (!values) {
                    qCWarning(lcBridge) << "cannot send" << declared.name << "because of argument" << values.error();
                    return;
                }
                Q_EMIT signal({{QStringLiteral("interface"), QString(declared.interface)},
                               {QStringLiteral("name"), QString(declared.name)},
                               {QStringLiteral("args"), *values}});
            });
        if (!isObserved) {
            qCWarning(lcBridge) << "the engine does not send" << declared.interface << declared.name;
        }
    }
}

BridgeTarget::~BridgeTarget() = default;

QJsonObject BridgeTarget::open(const QJsonObject& bridge)
{
    // The access check of the host says so too. A router can be without it.
    if (connectionId() == 0 || !m_isCompositor || !m_isCompositor(connectionPid())) {
        return fail(Error::NotCompositor.data(), QStringLiteral("only the compositor can be the bridge"));
    }
    const QString argument = QStringLiteral("bridge");
    const QString name = bridge.value(kName).toString();
    if (name.isEmpty()) {
        return failArgument(argument, QStringLiteral("no name"), -1, QString(kName));
    }
    const std::optional<QVariant> version = bridgeValueFromJson(bridge.value(kApiVersion));
    if (!version || version->typeId() != QMetaType::Int) {
        return failArgument(argument, QStringLiteral("not a whole number"), -1, QString(kApiVersion));
    }
    QStringList capabilities;
    const QJsonValue list = bridge.value(kCapabilities);
    if (!list.isUndefined() && !list.isArray()) {
        return failArgument(argument, QStringLiteral("not a list"), -1, QString(kCapabilities));
    }
    for (const QJsonValue& capability : list.toArray()) {
        if (!capability.isString()) {
            return failArgument(argument, QStringLiteral("not a text"), static_cast<int>(capabilities.size()),
                                QString(kCapabilities));
        }
        capabilities.append(capability.toString());
    }

    // The engine sends its first signals to the new bridge inside this call.
    const quint64 before = std::exchange(m_connection, connectionId());
    const QString versionString = QString::number(version->toInt());
    const TransportReply reply = m_transport->call(
        QString(Interface::CompositorBridge), QStringLiteral("registerBridge"), {name, versionString, capabilities});
    const auto result = reply.argAt<PhosphorProtocol::BridgeRegistrationResult>(0);
    if (!reply.ok || result.sessionId == QLatin1StringView("REJECTED")) {
        m_connection = before;
        return fail(Error::Version.data(),
                    QStringLiteral("the engine needs version %1 of the bridge, and this one has %2")
                        .arg(PhosphorProtocol::Service::MinPeerApiVersion)
                        .arg(version->toInt()),
                    {{kApiVersion, PhosphorProtocol::Service::ApiVersion}});
    }
    qCInfo(lcBridge) << "the compositor is" << name << "with version" << version->toInt() << "of the bridge";
    m_bridgeInfo = {.registered = true, .name = name, .version = versionString, .capabilities = capabilities};
    QJsonObject answer{{kApiVersion, PhosphorProtocol::Service::ApiVersion}};
    if (const QString socket = listenForDescriptors(); !socket.isEmpty()) {
        answer.insert(QStringLiteral("descriptorSocket"), socket);
    }
    if (const RegisteredCallback callback = m_onRegistered) {
        const QPointer<BridgeTarget> self(this);
        callback(name, versionString, capabilities);
        if (!self) {
            return {};
        }
        if (m_connection != connectionId()) {
            return fail(ErrorCode::Unavailable, QStringLiteral("the bridge closed during registration"));
        }
    }
    return answer;
}

QString BridgeTarget::listenForDescriptors()
{
    // The router listens now, because this call came from it.
    if (!m_descriptors && !m_descriptorSocket.isEmpty()) {
        auto server = std::make_unique<IpcDescriptorServer>();
        if (server->listen(m_descriptorSocket)) {
            m_descriptors = std::move(server);
        }
    }
    return m_descriptors ? m_descriptorSocket : QString();
}

QJsonObject BridgeTarget::call(const QString& interface, const QString& method, const QJsonArray& args)
{
    if (m_connection == 0 || connectionId() != m_connection) {
        return fail(Error::NotCompositor.data(), QStringLiteral("this connection is not the bridge. Call open()"));
    }
    if (interface == Interface::CompositorBridge && method == QLatin1StringView("registerBridge")) {
        return fail(ErrorCode::NotSupported, QStringLiteral("call open()"));
    }

    // The engine borrows the descriptors for the call.
    std::vector<UniqueFd> descriptors;
    QString token;
    QVariantList values;
    for (int i = 0; i < args.size(); ++i) {
        if (const std::optional<BridgeDescriptor> place = BridgeDescriptor::fromJson(args.at(i))) {
            if (token.isEmpty() && m_descriptors) {
                token = place->token;
                descriptors = m_descriptors->take(token, connectionPid());
            }
            const auto index = static_cast<std::size_t>(place->index);
            if (place->token != token || index >= descriptors.size() || !descriptors.at(index).isValid()) {
                return failArgument(QStringLiteral("args"), QStringLiteral("no such descriptor"), i);
            }
            QDBusUnixFileDescriptor descriptor;
            descriptor.giveFileDescriptor(descriptors.at(index).release());
            values.append(QVariant::fromValue(descriptor));
            continue;
        }
        const std::optional<QVariant> value = bridgeValueFromJson(args.at(i));
        if (!value) {
            return failArgument(QStringLiteral("args"), QStringLiteral("not a value of the bridge"), i);
        }
        values.append(*value);
    }
    // The engine also takes a number for a descriptor, which would name one of this
    // program. -1 is none.
    if (interface == Interface::Overlay && method == QLatin1StringView("setWindowThumbnailDmabuf")) {
        for (int i = 7; i < values.size(); ++i) {
            if (values.at(i).metaType() != QMetaType::fromType<QDBusUnixFileDescriptor>() && values.at(i) != -1) {
                return failArgument(QStringLiteral("args"), QStringLiteral("a number is no descriptor"), i);
            }
        }
    }

    const TransportReply reply = m_transport->call(interface, method, values);
    if (!reply.ok) {
        return fail(codeOf(reply.errorName), reply.errorMessage, {{Error::EngineName, reply.errorName}});
    }
    const std::expected<QJsonArray, int> results = bridgeValuesToJson(reply.values);
    if (!results) {
        return fail(ErrorCode::CallFailed,
                    QStringLiteral("the bridge does not carry the type of result %1").arg(results.error()));
    }
    return {{QStringLiteral("values"), *results}};
}

void BridgeTarget::connectionClosed(quint64 connection)
{
    if (connection != 0 && m_connection == connection) {
        releaseAll();
    }
}

void BridgeTarget::releaseAll()
{
    // Close and unlink the descriptor socket synchronously instead of waiting for deleteLater().
    m_descriptors.reset();
    m_bridgeInfo = {};
    if (std::exchange(m_connection, 0) != 0) {
        const QPointer<BridgeTarget> self(this);
        if (engine()) {
            qCInfo(lcBridge) << "the compositor is gone";
            engine()->compositorDisconnected();
        }
        if (!self) {
            return;
        }
        if (const DisconnectedCallback callback = m_onDisconnected) {
            callback();
        }
    }
}

QList<IpcFunctionInfo> BridgeTarget::functionInfo()
{
    const IpcErrorInfo notCompositor{QString(Error::NotCompositor),
                                     QStringLiteral("The caller is not the compositor, or it is not the bridge.")};
    const IpcErrorInfo denied{QString::fromLatin1(ErrorCode::AccessDenied),
                              QStringLiteral("The caller is not the compositor.")};
    return {
        {.name = QStringLiteral("open"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "Makes the connection the bridge, in place of another one of the compositor. The bridge ends when the "
             "connection closes. While the session is locked, the bridge can call each function."),
         .arguments =
             {{.name = QStringLiteral("bridge"),
               .description = QStringLiteral(
                   "The compositor: its `name`, the `apiVersion` of the bridge as a number, and its `capabilities`, a "
                   "list of texts, which can be left out.")}},
         .result =
             {.description = QStringLiteral("The host."),
              .fields = {{.name = QString(kApiVersion),
                          .description = QStringLiteral("The version of the bridge that the host has."),
                          .type = QStringLiteral("integer")},
                         {.name = QStringLiteral("descriptorSocket"),
                          .description = QStringLiteral(
                              "The path of the socket for the descriptors of call(). The host can be without it."),
                          .type = QStringLiteral("string")}}},
         .errors = {denied,
                    notCompositor,
                    {QString(Error::Version),
                     QStringLiteral("The version is too old. The detail has the `apiVersion` of the host.")},
                    {QString::fromLatin1(ErrorCode::InvalidArg), QStringLiteral("A member is missing or wrong.")}}},
        {.name = QStringLiteral("call"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "Runs one method of the placement transport. The events of the call come before its answer."),
         .arguments = {{.name = QStringLiteral("interface"), .description = QStringLiteral("The interface.")},
                       {.name = QStringLiteral("method"), .description = QStringLiteral("The method.")},
                       {.name = QStringLiteral("args"),
                        .description = QStringLiteral("Its arguments, each in the form of BridgeValues.h.")}},
         .result = {.description = QStringLiteral("The answer."),
                    .fields = {{.name = QStringLiteral("values"),
                                .description = QStringLiteral("The values, each in the form of BridgeValues.h."),
                                .type = QStringLiteral("array")}}},
         .errors = {denied,
                    notCompositor,
                    {QString::fromLatin1(ErrorCode::NotSupported), QStringLiteral("There is no such method.")},
                    {QString::fromLatin1(ErrorCode::InvalidArg),
                     QStringLiteral("The method does not take the arguments. The detail can have the `index` of one.")},
                    {QString::fromLatin1(ErrorCode::Unavailable),
                     QStringLiteral("The engine does not have this part.")},
                    {QString::fromLatin1(ErrorCode::CallFailed), QStringLiteral("The method failed.")}}},
    };
}

QList<IpcEventInfo> BridgeTarget::eventInfo()
{
    return {
        {.name = QString(Event::Signal),
         .description = QStringLiteral("A signal of the engine. It goes only to the bridge, which does not subscribe. "
                                       "A subscriber gets nothing."),
         .arguments = {{.name = QStringLiteral("event"),
                        .description = QStringLiteral(
                            "The `interface` and the `name` of the signal, and its `args`, each in the form of "
                            "BridgeValues.h.")}}},
    };
}

} // namespace PhosphorPlacementIpc
