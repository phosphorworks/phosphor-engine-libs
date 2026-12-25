// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementIpc/IpcPlacementTransport.h>

#include <PhosphorPlacementIpc/BridgeSignals.h>
#include <PhosphorPlacementIpc/BridgeValues.h>

#include <PhosphorIpc/IpcClient.h>
#include <PhosphorIpc/IpcDescriptorChannel.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorIpc/IpcReconnectingClient.h>
#include <PhosphorProtocol/BridgeTypes.h>
#include <PhosphorProtocol/Registration.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QByteArray>
#include <QCoreApplication>
#include <QDBusUnixFileDescriptor>
#include <QEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QLatin1StringView>
#include <QList>
#include <QLoggingCategory>
#include <QMetaMethod>
#include <QMetaObject>
#include <QPointer>
#include <QStringList>
#include <QUuid>

#include <algorithm>
#include <expected>
#include <optional>
#include <utility>
#include <vector>

namespace PhosphorPlacementIpc {

using namespace PhosphorIpc;
using PhosphorCompositor::TransportReply;
namespace Interface = PhosphorProtocol::Service::Interface;

namespace {
Q_LOGGING_CATEGORY(lcTransport, "org.phosphor.placementipc.transport")

constexpr QLatin1StringView kUnknownMethod("org.freedesktop.DBus.Error.UnknownMethod");
constexpr QLatin1StringView kInvalidArgs("org.freedesktop.DBus.Error.InvalidArgs");
constexpr QLatin1StringView kServiceUnknown("org.freedesktop.DBus.Error.ServiceUnknown");
constexpr QLatin1StringView kNoReply("org.freedesktop.DBus.Error.NoReply");
constexpr QLatin1StringView kAccessDenied("org.freedesktop.DBus.Error.AccessDenied");
constexpr QLatin1StringView kFailed("org.freedesktop.DBus.Error.Failed");
constexpr QLatin1StringView kIntrospectable("org.freedesktop.DBus.Introspectable");
constexpr QLatin1StringView kDaemonReady("daemonReady");
constexpr QLatin1StringView kApiVersion("apiVersion");

/// The transport sends this one itself: a host opens its socket when its engine is
/// ready.
constexpr BridgeSignal kReadySignal{Interface::LayoutRegistry, kDaemonReady, "daemonReady()"};

TransportReply failure(QLatin1StringView name, const QString& message)
{
    TransportReply reply;
    reply.errorName = QString(name);
    reply.errorMessage = message;
    return reply;
}

TransportReply failure(const IpcReply& reply)
{
    const QString name = reply.errorDetail.value(Error::EngineName).toString();
    if (!name.isEmpty()) {
        TransportReply result = failure(kFailed, reply.errorMessage);
        result.errorName = name;
        return result;
    }
    const auto is = [&reply](const char* code) {
        return reply.errorCode == QLatin1StringView(code);
    };
    QLatin1StringView error = kFailed;
    if (reply.fromClient ? is(ClientErrorCode::NotConnected) || is(ClientErrorCode::ConnectionClosed)
                         : is(ErrorCode::NoSuchTarget) || is(ErrorCode::Unavailable)) {
        error = kServiceUnknown;
    } else if (reply.fromClient && is(ClientErrorCode::Timeout)) {
        error = kNoReply;
    } else if (is(ErrorCode::AccessDenied) || reply.errorCode == Error::NotCompositor) {
        error = kAccessDenied;
    } else if (is(ErrorCode::InvalidArg)) {
        error = kInvalidArgs;
    } else if (is(ErrorCode::NotSupported)) {
        error = kUnknownMethod;
    }
    return failure(error, reply.errorMessage);
}

QByteArray signatureOf(const char* slot)
{
    // SLOT() puts a digit before the signature.
    return slot && *slot ? QMetaObject::normalizedSignature(*slot == '1' || *slot == '2' ? slot + 1 : slot)
                         : QByteArray();
}

const BridgeSignal* findSignal(const QString& interface, const QString& name)
{
    const auto isIt = [&](const BridgeSignal& declared) {
        return interface == declared.interface && name == declared.name;
    };
    if (isIt(kReadySignal)) {
        return &kReadySignal;
    }
    const std::span<const BridgeSignal> all = bridgeSignals();
    const auto found = std::find_if(all.begin(), all.end(), isIt);
    return found == all.end() ? nullptr : &*found;
}
} // namespace

struct IpcPlacementTransport::Private
{
    struct Connection
    {
        // One of bridgeSignals(), or kReadySignal
        const BridgeSignal* signal = nullptr;
        QPointer<QObject> receiver;
        QMetaMethod slot;

        bool operator==(const Connection&) const = default;
    };
    using ReplyHandler = std::function<void(const TransportReply&)>;

    Private(IpcPlacementTransport* transport, const QString& socketPath)
        : q(transport)
        , client(std::make_unique<IpcReconnectingClient>(socketPath))
    {
        client->setMaxRequestLineBytes(BridgeRequestLineBytes);
    }

    void onReady()
    {
        isConnected = true;
        const QPointer<IpcPlacementTransport> self(q);
        Q_EMIT q->connected();
        // A slot can end the connection.
        if (self && isConnected) {
            deliver(kReadySignal, {});
        }
    }
    void onDisconnected(const QString& reason)
    {
        descriptors.reset();
        if (std::exchange(isConnected, false)) {
            Q_EMIT q->disconnected(reason);
        }
    }
    void onEvent(const QString& target, const QString& name, const QJsonArray& args);
    void deliver(const BridgeSignal& signal, const QVariantList& args);

    /// Calls the handler from the event loop, as the client does it.
    void answerLater(ReplyHandler handler, TransportReply reply)
    {
        if (handler && !isDestroying) {
            QMetaObject::invokeMethod(
                q,
                [handler = std::move(handler), reply = std::move(reply)] {
                    handler(reply);
                },
                Qt::QueuedConnection);
        }
    }
    void openBridge(const QVariantList& args, ReplyHandler handler, int timeoutMs);
    /// The arguments of bridge.call(). It sends the descriptors, so the call must
    /// follow at once.
    std::expected<QJsonArray, QString> encode(const QString& interface, const QString& method,
                                              const QVariantList& args);

    IpcPlacementTransport* const q;
    // After bridge.open(), when the host has the socket
    std::unique_ptr<IpcDescriptorClient> descriptors;
    QList<Connection> connections;
    bool isConnected = false;
    bool isDestroying = false;
    // Null only while the transport ends.
    std::unique_ptr<IpcReconnectingClient> client;
};

void IpcPlacementTransport::Private::onEvent(const QString& target, const QString& name, const QJsonArray& args)
{
    if (target != Target::Bridge || name != Event::Signal) {
        return;
    }
    const QJsonObject event = args.at(0).toObject();
    const BridgeSignal* const signal = findSignal(event.value(QLatin1StringView("interface")).toString(),
                                                  event.value(QLatin1StringView("name")).toString());
    if (!signal || signal == &kReadySignal) {
        return;
    }
    const std::expected<QVariantList, int> values =
        bridgeValuesFromJson(event.value(QLatin1StringView("args")).toArray());
    if (!values) {
        qCWarning(lcTransport) << "cannot read argument" << values.error() << "of the signal" << signal->name;
        return;
    }
    deliver(*signal, *values);
}

void IpcPlacementTransport::Private::deliver(const BridgeSignal& signal, const QVariantList& args)
{
    connections.removeIf([](const Connection& connection) {
        return connection.receiver.isNull();
    });
    // A slot can connect, disconnect and destroy receivers.
    const QList<Connection> before = connections;
    const QPointer<IpcPlacementTransport> self(q);
    for (const Connection& connection : before) {
        if (connection.signal != &signal || !connection.receiver || !connections.contains(connection)) {
            continue;
        }
        const int count = connection.slot.parameterCount();
        // The return value, and at most the arguments of a signal
        std::vector<void*> arguments(static_cast<std::size_t>(count) + 1, nullptr);
        bool isComplete = count <= args.size();
        for (int i = 0; isComplete && i < count; ++i) {
            const QVariant& value = args.at(i);
            const QMetaType type = connection.slot.parameterMetaType(i);
            const bool isAny = type == QMetaType::fromType<QVariant>();
            isComplete = isAny || value.metaType() == type;
            arguments[static_cast<std::size_t>(i) + 1] =
                const_cast<void*>(isAny ? static_cast<const void*>(&value) : value.constData());
        }
        if (!isComplete) {
            qCWarning(lcTransport) << "the signal" << signal.name << "has other arguments than its declaration";
            return;
        }
        QMetaObject::metacall(connection.receiver, QMetaObject::InvokeMetaMethod, connection.slot.methodIndex(),
                              arguments.data());
        if (!self) {
            return;
        }
    }
}

void IpcPlacementTransport::Private::openBridge(const QVariantList& args, ReplyHandler handler, int timeoutMs)
{
    const QString name = args.value(0).toString();
    bool isNumber = false;
    const int version = args.value(1).toString().toInt(&isNumber);
    if (args.size() != 3 || !isNumber) {
        answerLater(std::move(handler), failure(kInvalidArgs, QStringLiteral("no name, version and capabilities")));
        return;
    }
    const QJsonObject bridge{{QStringLiteral("name"), name},
                             {kApiVersion, version},
                             {QStringLiteral("capabilities"), QJsonArray::fromStringList(args.at(2).toStringList())}};
    client->call(
        QString(Target::Bridge), QStringLiteral("open"), {bridge},
        [this, handler = std::move(handler), name](const IpcReply& reply) {
            // A slot of a signal before the answer can stop the transport.
            if (!isConnected) {
                handler(failure(kServiceUnknown, QStringLiteral("the connection ended")));
                return;
            }
            PhosphorProtocol::BridgeRegistrationResult result;
            result.bridgeName = name;
            result.sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
            QJsonObject host = reply.result.toObject();
            descriptors.reset();
            if (reply.isError()) {
                const bool isRefused = !reply.fromClient
                    && (reply.errorCode == Error::Version || reply.errorCode == Error::NotCompositor
                        || reply.errorCode == QLatin1StringView(ErrorCode::AccessDenied));
                if (!isRefused) {
                    handler(failure(reply));
                    return;
                }
                qCWarning(lcTransport) << "the placement host refuses this compositor:" << reply.errorMessage;
                result.sessionId = QStringLiteral("REJECTED");
                host = reply.errorDetail;
            } else if (const QString socket = host.value(QLatin1StringView("descriptorSocket")).toString();
                       !socket.isEmpty()) {
                descriptors = std::make_unique<IpcDescriptorClient>(socket);
            }
            result.apiVersion = QString::number(host.value(kApiVersion).toInt(PhosphorProtocol::Service::ApiVersion));
            TransportReply answer;
            answer.ok = true;
            answer.values = {QVariant::fromValue(result)};
            handler(answer);
        },
        timeoutMs);
}

std::expected<QJsonArray, QString>
IpcPlacementTransport::Private::encode(const QString& interface, const QString& method, const QVariantList& args)
{
    QJsonArray values;
    std::vector<int> files;
    QList<int> places;
    for (const QVariant& arg : args) {
        QVariant value = arg;
        if (arg.metaType() == QMetaType::fromType<QDBusUnixFileDescriptor>()) {
            const int file = arg.value<QDBusUnixFileDescriptor>().fileDescriptor();
            // An invalid one is what a host without the socket can refuse.
            if (file >= 0 && descriptors) {
                files.push_back(file);
                places.append(static_cast<int>(values.size()));
            }
            value = -1;
        }
        const std::optional<QJsonValue> written = bridgeValueToJson(value);
        if (!written) {
            return std::unexpected(QStringLiteral("the bridge does not carry the type %1 of argument %2")
                                       .arg(QLatin1StringView(value.typeName()))
                                       .arg(values.size()));
        }
        values.append(*written);
    }
    if (!files.empty()) {
        // args stays alive until the descriptors are sent, so its descriptors do.
        BridgeDescriptor descriptor{.token = descriptors->send(files)};
        if (descriptor.token.isEmpty()) {
            return std::unexpected(QStringLiteral("cannot send a file descriptor to the placement host"));
        }
        for (const int place : std::as_const(places)) {
            values.replace(place, descriptor.toJson());
            ++descriptor.index;
        }
    }
    return QJsonArray{interface, method, values};
}

IpcPlacementTransport::IpcPlacementTransport(const QString& socketPath, QObject* parent)
    : QObject(parent)
    , d(std::make_unique<Private>(this, socketPath))
{
    PhosphorProtocol::registerWireTypes();
    connect(d->client.get(), &IpcReconnectingClient::ready, this, [this] {
        d->onReady();
    });
    connect(d->client.get(), &IpcReconnectingClient::disconnected, this, [this](const QString& reason) {
        d->onDisconnected(reason);
    });
    connect(d->client.get(), &IpcReconnectingClient::eventReceived, this,
            [this](const QString& target, const QString& name, const QJsonArray& args) {
                d->onEvent(target, name, args);
            });
}

IpcPlacementTransport::~IpcPlacementTransport()
{
    // The callbacks that wait go now, while what they hold can still use the
    // transport. None of them runs.
    d->isDestroying = true;
    d->isConnected = false;
    d->client->disconnect(this);
    QCoreApplication::removePostedEvents(this, QEvent::MetaCall);
    // Explicit, because reset() makes the pointer null before it destroys the client.
    d->client.reset();
}

void IpcPlacementTransport::start()
{
    if (d->client) {
        d->client->start();
    }
}

void IpcPlacementTransport::stop()
{
    d->isConnected = false;
    d->descriptors.reset();
    if (d->client) {
        d->client->stop();
    }
}

bool IpcPlacementTransport::isConnected() const
{
    return d->isConnected;
}

void IpcPlacementTransport::callAsync(QObject* context, const QString& interface, const QString& method,
                                      const QVariantList& args, ReplyCallback onReply, int timeoutMs)
{
    // The IPC client takes 0 as no limit.
    const int limit = timeoutMs < 0 ? DefaultTimeoutMs : std::max(1, timeoutMs);
    const Private::ReplyHandler handler = [guard = QPointer<QObject>(context), hasContext = context != nullptr,
                                           onReply = std::move(onReply)](const TransportReply& reply) {
        if (onReply && !(hasContext && guard.isNull())) {
            onReply(reply);
        }
    };
    if (!d->isConnected) {
        d->answerLater(handler, failure(kServiceUnknown, QStringLiteral("no placement host is connected")));
        return;
    }
    // A program asks so whether the host is there. It can be before
    // registerBridge, so the host does not answer it.
    if (interface == kIntrospectable && method == QLatin1StringView("Introspect")) {
        TransportReply reply;
        reply.ok = true;
        reply.values = {QString()};
        d->answerLater(handler, reply);
        return;
    }
    if (interface == Interface::CompositorBridge && method == QLatin1StringView("registerBridge")) {
        d->openBridge(args, handler, limit);
        return;
    }
    const std::expected<QJsonArray, QString> encoded = d->encode(interface, method, args);
    if (!encoded) {
        d->answerLater(handler, failure(kInvalidArgs, encoded.error()));
        return;
    }
    d->client->call(
        QString(Target::Bridge), QStringLiteral("call"), *encoded,
        [handler](const IpcReply& reply) {
            if (reply.isError()) {
                handler(failure(reply));
                return;
            }
            const std::expected<QVariantList, int> values =
                bridgeValuesFromJson(reply.result.toObject().value(QLatin1StringView("values")).toArray());
            if (!values) {
                handler(failure(kFailed, QStringLiteral("cannot read result %1").arg(values.error())));
                return;
            }
            TransportReply answer;
            answer.ok = true;
            answer.values = *values;
            handler(answer);
        },
        limit);
}

void IpcPlacementTransport::callFireAndForget(QObject* context, const QString& interface, const QString& method,
                                              const QVariantList& args, const QString& logContext)
{
    callAsync(context, interface, method, args,
              [label = logContext.isEmpty() ? method : logContext](const TransportReply& reply) {
                  if (reply.ok) {
                      return;
                  }
                  // A host that restarts gets everything again.
                  if (reply.errorName == kServiceUnknown) {
                      qCDebug(lcTransport) << label << "failed:" << reply.errorMessage;
                  } else {
                      qCWarning(lcTransport) << label << "failed:" << reply.errorMessage;
                  }
              });
}

void IpcPlacementTransport::sendOneWay(const QString& interface, const QString& method, const QVariantList& args)
{
    if (!d->isConnected) {
        return;
    }
    const std::expected<QJsonArray, QString> encoded = d->encode(interface, method, args);
    if (!encoded) {
        qCWarning(lcTransport) << method << "failed:" << encoded.error();
        return;
    }
    d->client->notify(QString(Target::Bridge), QStringLiteral("call"), *encoded);
}

bool IpcPlacementTransport::connectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                                          const char* slot)
{
    const QByteArray signature = signatureOf(slot);
    if (!receiver || signature.isEmpty()) {
        return false;
    }
    const BridgeSignal* const signal = findSignal(interface, signalName);
    if (!signal) {
        qCWarning(lcTransport) << "the bridge does not carry the signal" << interface << signalName;
        return false;
    }
    const int index = receiver->metaObject()->indexOfMethod(signature.constData());
    if (index < 0 || !QMetaObject::checkConnectArgs(signal->signature, signature.constData())) {
        qCWarning(lcTransport) << receiver->metaObject()->className() << "has no" << signature << "for the signal"
                               << signal->signature;
        return false;
    }
    const Private::Connection connection{.signal = signal,
                                         .receiver = receiver,
                                         .slot = receiver->metaObject()->method(index)};
    if (!d->connections.contains(connection)) {
        d->connections.append(connection);
    }
    return true;
}

void IpcPlacementTransport::disconnectSignal(const QString& interface, const QString& signalName, QObject* receiver,
                                             const char* slot)
{
    const BridgeSignal* const signal = findSignal(interface, signalName);
    const QByteArray signature = signatureOf(slot);
    d->connections.removeIf([&](const Private::Connection& connection) {
        return signal && connection.signal == signal && connection.receiver == receiver
            && connection.slot.methodSignature() == signature;
    });
}

void IpcPlacementTransport::loadSettingAsync(QObject* context, const QString& name,
                                             std::function<void(const QVariant&)> onValue)
{
    if (!onValue) {
        return;
    }
    callAsync(context, QString(Interface::Settings), QStringLiteral("getSetting"), {name},
              [name, onValue = std::move(onValue)](const TransportReply& reply) {
                  if (reply.ok && reply.count() > 0) {
                      onValue(reply.unwrappedAt(0));
                  } else {
                      qCWarning(lcTransport) << "cannot load the setting" << name << ":" << reply.errorMessage;
                  }
              });
}

} // namespace PhosphorPlacementIpc
