// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementControlCore/PlacementServiceWatcher.h>

#include <PhosphorPlacementControlCore/PlacementIpcClient.h>

#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QJsonArray>
#include <QJsonObject>

namespace PhosphorPlacementControlCore {

PlacementServiceWatcher::PlacementServiceWatcher(PlacementIpcClient* ipc, QObject* parent)
    : QObject(parent)
    , m_ipc(ipc)
{
    if (!m_ipc) {
        return;
    }

    m_statusSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Placement, PhosphorPlacementIpc::Event::StatusChanged);
    connect(m_ipc, &PlacementIpcClient::ready, this, &PlacementServiceWatcher::probeStatus);
    connect(m_ipc, &PlacementIpcClient::connectedChanged, this, [this](bool connected) {
        if (!connected) {
            ++m_statusGen;
            setRunning(false);
        }
    });
    connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
        ++m_statusGen;
        setRunning(false);
    });
    connect(m_ipc, &QObject::destroyed, this, [this] {
        ++m_statusGen;
        setRunning(false);
    });
    connect(m_ipc, &PlacementIpcClient::eventReceived, this,
            [this](const QString& target, const QString& signalName, const QJsonArray& args) {
                if (target != PhosphorPlacementIpc::Target::Placement
                    || signalName != PhosphorPlacementIpc::Event::StatusChanged || args.isEmpty()
                    || !args.at(0).isObject()) {
                    return;
                }
                const auto status = PhosphorPlacementIpc::PlacementStatus::fromJson(args.at(0).toObject());
                if (!status) {
                    return;
                }
                ++m_statusGen;
                setRunning(status->running);
            });

    if (m_ipc->isConnected()) {
        probeStatus();
    }
}

PlacementServiceWatcher::~PlacementServiceWatcher()
{
    if (m_ipc && m_statusSub != 0) {
        m_ipc->unsubscribe(m_statusSub);
    }
}

bool PlacementServiceWatcher::isRunning() const
{
    return m_running;
}

void PlacementServiceWatcher::probeStatus()
{
    if (!m_ipc || !m_ipc->isConnected()) {
        ++m_statusGen;
        setRunning(false);
        return;
    }

    const quint64 gen = ++m_statusGen;
    m_ipc->call(PhosphorPlacementIpc::Target::Placement, QLatin1StringView("status"), {}, this,
                [this, gen](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_statusGen) {
                        return;
                    }
                    if (reply.isError() || !reply.result.isObject()) {
                        setRunning(false);
                        return;
                    }
                    const auto status = PhosphorPlacementIpc::PlacementStatus::fromJson(reply.result.toObject());
                    setRunning(status.has_value() && status->running);
                });
}

void PlacementServiceWatcher::setRunning(bool running)
{
    if (m_running == running) {
        return;
    }
    m_running = running;
    Q_EMIT runningChanged();
}

} // namespace PhosphorPlacementControlCore
