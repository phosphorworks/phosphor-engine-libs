// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementcontrolcore_export.h"

#include <PhosphorIpc/IpcClient.h>

#include <QJsonArray>
#include <QLatin1StringView>
#include <QObject>
#include <QString>
#include <QtCore/qtclasshelpermacros.h>
#include <QtTypes>

#include <functional>
#include <memory>

namespace PhosphorIpc {
class IpcReconnectingClient;
} // namespace PhosphorIpc

namespace PhosphorPlacementControlCore {

/// Shared asynchronous IPC client for the placement engine socket.
///
/// Wraps one PhosphorIpc::IpcReconnectingClient over
/// PhosphorPlacementIpc::roleSocketPath() (or an injected socket path for
/// isolated tests). Every call is asynchronous and never blocks the GUI thread.
/// Subscriptions are deduplicated on the wire and restored across reconnects.
class PHOSPHORPLACEMENTCONTROLCORE_EXPORT PlacementIpcClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool connected READ isConnected NOTIFY connectedChanged)

public:
    using Callback = std::function<void(const PhosphorIpc::IpcReply&)>;

    static constexpr int DefaultTimeoutMs = 5000;

    /// Connects to PhosphorPlacementIpc::roleSocketPath() once start() runs.
    explicit PlacementIpcClient(QObject* parent = nullptr);
    /// Connects to @p socketPath once start() runs. An empty path disables
    /// connecting so calls fail asynchronously with NOT_CONNECTED.
    explicit PlacementIpcClient(QString socketPath, QObject* parent = nullptr);
    ~PlacementIpcClient() override;
    Q_DISABLE_COPY_MOVE(PlacementIpcClient)

    void start();
    /// Mirrors IpcReconnectingClient::stop(): tears down the connection silently
    /// without emitting disconnected(). Emits connectedChanged(false) if it was
    /// previously connected.
    void stop();

    [[nodiscard]] bool isConnected() const;
    [[nodiscard]] QString socketPath() const;

    /// Subscribes to @p target.@p signalName and keeps the subscription across
    /// reconnects. Returns 0 when the client has no socket path.
    [[nodiscard]] int subscribe(QLatin1StringView target, QLatin1StringView signalName);
    [[nodiscard]] int subscribe(const QString& target, const QString& signalName);
    void unsubscribe(int handle);

    /// Calls @p target.@p fn asynchronously. If @p context is non-null and is
    /// destroyed before the reply arrives, @p callback is skipped. Returns 0
    /// when not connected (and still invokes @p callback asynchronously with
    /// NOT_CONNECTED if @p context stays alive).
    qint64 call(QLatin1StringView target, QLatin1StringView fn, const QJsonArray& args, const QObject* context,
                Callback callback, int timeoutMs = DefaultTimeoutMs);
    qint64 call(const QString& target, const QString& fn, const QJsonArray& args, const QObject* context,
                Callback callback, int timeoutMs = DefaultTimeoutMs);

    /// Sends a one-way notification with no reply. Dropped when disconnected.
    void notify(QLatin1StringView target, QLatin1StringView fn, const QJsonArray& args = {});

    /// True after an initial connect failure or disconnect, until start(),
    /// stop(), or ready().
    [[nodiscard]] bool hasDisconnected() const noexcept;

Q_SIGNALS:
    /// Emitted when isConnected() transitions between false and true.
    void connectedChanged(bool connected);
    /// Emitted each time the connection and all active subscriptions are ready
    /// (initial connect, reconnect, target reload, or newly added subscription).
    void ready();
    /// Emitted when the connection drops or an initial connect fails.
    void disconnected(const QString& reason);
    /// Emitted for every event received from the server on this connection.
    void eventReceived(const QString& target, const QString& signalName, const QJsonArray& args);

private:
    void setConnected(bool connected);

    QString m_socketPath;
    std::unique_ptr<PhosphorIpc::IpcReconnectingClient> m_client;
    bool m_connected = false;
    bool m_hasDisconnected = false;
    bool m_started = false;
};

} // namespace PhosphorPlacementControlCore
