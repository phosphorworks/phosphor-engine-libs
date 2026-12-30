// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementControlCore/PlacementIpcClient.h>

#include <PhosphorIpc/IpcReconnectingClient.h>
#include <PhosphorPlacementIpc/Names.h>

#include <QMetaObject>
#include <QPointer>

#include <utility>

namespace PhosphorPlacementControlCore {

PlacementIpcClient::PlacementIpcClient(QObject* parent)
    : PlacementIpcClient(PhosphorPlacementIpc::roleSocketPath(), parent)
{
}

PlacementIpcClient::PlacementIpcClient(QString socketPath, QObject* parent)
    : QObject(parent)
    , m_socketPath(std::move(socketPath))
{
    if (m_socketPath.isEmpty()) {
        return;
    }
    m_client = std::make_unique<PhosphorIpc::IpcReconnectingClient>(m_socketPath, this);
    connect(m_client.get(), &PhosphorIpc::IpcReconnectingClient::ready, this, [this] {
        m_hasDisconnected = false;
        setConnected(true);
        Q_EMIT ready();
    });
    connect(m_client.get(), &PhosphorIpc::IpcReconnectingClient::disconnected, this, [this](const QString& reason) {
        m_hasDisconnected = true;
        setConnected(false);
        Q_EMIT disconnected(reason);
    });
    connect(m_client.get(), &PhosphorIpc::IpcReconnectingClient::eventReceived, this,
            &PlacementIpcClient::eventReceived);
}

PlacementIpcClient::~PlacementIpcClient()
{
    if (m_client) {
        m_client->disconnect(this);
        m_client->stop();
    }
}

void PlacementIpcClient::start()
{
    if (m_started) {
        return;
    }
    m_started = true;
    m_hasDisconnected = false;
    if (m_client) {
        m_client->start();
    }
}

void PlacementIpcClient::stop()
{
    m_started = false;
    m_hasDisconnected = false;
    if (m_client) {
        m_client->stop();
    }
    setConnected(false);
}

bool PlacementIpcClient::isConnected() const
{
    return m_connected;
}

QString PlacementIpcClient::socketPath() const
{
    return m_socketPath;
}

int PlacementIpcClient::subscribe(QLatin1StringView target, QLatin1StringView signalName)
{
    return subscribe(QString(target), QString(signalName));
}

int PlacementIpcClient::subscribe(const QString& target, const QString& signalName)
{
    return m_client ? m_client->subscribe(target, signalName) : 0;
}

void PlacementIpcClient::unsubscribe(int handle)
{
    if (m_client && handle != 0) {
        m_client->unsubscribe(handle);
    }
}

qint64 PlacementIpcClient::call(QLatin1StringView target, QLatin1StringView fn, const QJsonArray& args,
                                const QObject* context, Callback callback, int timeoutMs)
{
    return call(QString(target), QString(fn), args, context, std::move(callback), timeoutMs);
}

qint64 PlacementIpcClient::call(const QString& target, const QString& fn, const QJsonArray& args,
                                const QObject* context, Callback callback, int timeoutMs)
{
    auto guarded = [hasContext = (context != nullptr), guard = QPointer<const QObject>(context),
                    cb = std::move(callback)](const PhosphorIpc::IpcReply& reply) {
        if (hasContext && guard.isNull()) {
            return;
        }
        if (cb) {
            cb(reply);
        }
    };

    if (!m_client) {
        PhosphorIpc::IpcReply reply;
        reply.errorCode = QString::fromLatin1(PhosphorIpc::ClientErrorCode::NotConnected);
        reply.errorMessage = QStringLiteral("the client has no socket path");
        reply.fromClient = true;
        QMetaObject::invokeMethod(
            this,
            [fnCb = std::move(guarded), reply = std::move(reply)] {
                fnCb(reply);
            },
            Qt::QueuedConnection);
        return 0;
    }

    return m_client->call(target, fn, args, std::move(guarded), timeoutMs);
}

void PlacementIpcClient::notify(QLatin1StringView target, QLatin1StringView fn, const QJsonArray& args)
{
    if (m_client) {
        m_client->notify(QString(target), QString(fn), args);
    }
}

bool PlacementIpcClient::hasDisconnected() const noexcept
{
    return m_hasDisconnected;
}

void PlacementIpcClient::setConnected(bool connected)
{
    if (m_connected == connected) {
        return;
    }
    m_connected = connected;
    Q_EMIT connectedChanged(m_connected);
}

} // namespace PhosphorPlacementControlCore
