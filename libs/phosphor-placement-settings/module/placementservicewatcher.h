// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>

class QDBusServiceWatcher;

namespace PhosphorPlacementSettings {

/// Whether the placement service (PhosphorProtocol::Service::Name) is on the
/// session bus. The parts that ask the service for live data read it, and the
/// module reloads that data each time the service comes up.
class PlacementServiceWatcher : public QObject
{
    Q_OBJECT

public:
    explicit PlacementServiceWatcher(QObject* parent = nullptr);
    ~PlacementServiceWatcher() override;

    bool isRunning() const;

Q_SIGNALS:
    /// isRunning() changed.
    void runningChanged();

private:
    void setRunning(bool running);

    QDBusServiceWatcher* m_watcher = nullptr;
    bool m_running = false;
};

} // namespace PhosphorPlacementSettings
