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
#include <QString>

namespace PhosphorPlacementIpc {

/// The monitors and their parts.
class ScreensTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit ScreensTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonArray list();
    Q_INVOKABLE QJsonObject get(const QString& screen);
    Q_INVOKABLE QJsonObject setVirtual(const QString& screen, const QJsonArray& parts);

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    QList<ScreenInfo> screens() const;
    void refresh() override;

    QList<ScreenInfo> m_known;
    qint64 m_revision = 0;
};

} // namespace PhosphorPlacementIpc
