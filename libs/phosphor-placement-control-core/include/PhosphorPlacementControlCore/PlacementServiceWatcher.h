// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementcontrolcore_export.h"

#include <QObject>
#include <QPointer>
#include <QtTypes>

namespace PhosphorPlacementControlCore {

class PlacementIpcClient;

/// Whether the placement host is reachable on the shared IPC socket and
/// reports running == true in placement.status(). The parts that ask the host
/// for live data read it, and the module reloads that data each time the host
/// comes up.
class PHOSPHORPLACEMENTCONTROLCORE_EXPORT PlacementServiceWatcher : public QObject
{
    Q_OBJECT

public:
    explicit PlacementServiceWatcher(PlacementIpcClient* ipc = nullptr, QObject* parent = nullptr);
    ~PlacementServiceWatcher() override;

    [[nodiscard]] bool isRunning() const;

Q_SIGNALS:
    /// isRunning() changed.
    void runningChanged();

private:
    void probeStatus();
    void setRunning(bool running);

    QPointer<PlacementIpcClient> m_ipc;
    int m_statusSub = 0;
    quint64 m_statusGen = 0;
    bool m_running = false;
};

} // namespace PhosphorPlacementControlCore
