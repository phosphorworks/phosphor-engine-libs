// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementservicewatcher.h"

#include <PhosphorProtocol/ServiceConstants.h>

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusServiceWatcher>

namespace PhosphorPlacementSettings {

PlacementServiceWatcher::PlacementServiceWatcher(QObject* parent)
    : QObject(parent)
{
    const QDBusConnection bus = QDBusConnection::sessionBus();
    const QString service(PhosphorProtocol::Service::Name);
    m_watcher = new QDBusServiceWatcher(
        service, bus, QDBusServiceWatcher::WatchForRegistration | QDBusServiceWatcher::WatchForUnregistration, this);
    connect(m_watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] {
        setRunning(true);
    });
    connect(m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        setRunning(false);
    });
    // Read the state once now. The watcher reports only the changes from
    // here on.
    if (bus.isConnected() && bus.interface() != nullptr) {
        m_running = bus.interface()->isServiceRegistered(service).value();
    }
}

PlacementServiceWatcher::~PlacementServiceWatcher() = default;

bool PlacementServiceWatcher::isRunning() const
{
    return m_running;
}

void PlacementServiceWatcher::setRunning(bool running)
{
    if (m_running == running) {
        return;
    }
    m_running = running;
    Q_EMIT runningChanged();
}

} // namespace PhosphorPlacementSettings
