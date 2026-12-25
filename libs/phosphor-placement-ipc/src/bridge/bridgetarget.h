// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "../targets/enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

#include <memory>

namespace PhosphorEngineRuntime {
class EnginePlacementTransport;
}
namespace PhosphorIpc {
class IpcDescriptorServer;
}

namespace PhosphorPlacementIpc {

/// The compositor in another process. IpcPlacementTransport is its side.
class BridgeTarget : public EngineTarget
{
    Q_OBJECT
public:
    BridgeTarget(PhosphorEngineRuntime::EngineRuntime* runtime, const HostOptions& options);
    ~BridgeTarget() override;

    Q_INVOKABLE QJsonObject open(const QJsonObject& bridge);
    Q_INVOKABLE QJsonObject call(const QString& interface, const QString& method, const QJsonArray& args = {});

    /// The connection that open() made the bridge, or 0
    [[nodiscard]] quint64 bridge() const
    {
        return m_connection;
    }

    void connectionClosed(quint64 connection) override;
    void releaseAll() override;

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    /// Only for the connection bridge(), inside the signal of the engine.
    void signal(const QJsonObject& event);

private:
    void refresh() override
    {
    }
    /// The path of the socket, or empty when the host has none.
    QString listenForDescriptors();

    const decltype(HostOptions::isCompositor) m_isCompositor;
    const QString m_descriptorSocket;
    std::unique_ptr<PhosphorEngineRuntime::EnginePlacementTransport> m_transport;
    std::unique_ptr<PhosphorIpc::IpcDescriptorServer> m_descriptors;
    quint64 m_connection = 0;
};

} // namespace PhosphorPlacementIpc
