// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>

namespace PhosphorPlacementIpc {

/// The virtual desktops and the activities.
class DesktopsTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit DesktopsTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonArray list();
    Q_INVOKABLE QJsonObject activities();

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);
    void activitiesChanged(const QJsonObject& change);

private:
    QList<DesktopInfo> desktops() const;
    ActivityList activityList() const;
    void refresh() override;
    void refreshAwaited() override;
    void refreshDesktops();
    void refreshActivities();

    QList<DesktopInfo> m_known;
    ActivityList m_knownActivities;
    qint64 m_revision = 0;
};

} // namespace PhosphorPlacementIpc
