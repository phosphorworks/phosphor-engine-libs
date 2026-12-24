// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QJsonObject>
#include <QList>
#include <QObject>

namespace PhosphorPlacementIpc {

/// The state of the engine.
class PlacementTarget : public EngineTarget
{
    Q_OBJECT
public:
    PlacementTarget(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options);

    Q_INVOKABLE QJsonObject status();

    void setLocked(bool locked);
    [[nodiscard]] bool isLocked() const
    {
        return m_isLocked;
    }

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void statusChanged(const QJsonObject& status);

private:
    PlacementStatus currentStatus() const;
    void refresh() override;

    const HostOptions m_options;
    bool m_isLocked = true;
    PlacementStatus m_known;
};

} // namespace PhosphorPlacementIpc
