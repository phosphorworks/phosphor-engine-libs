// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

namespace PhosphorPlacementIpc {

/// The rules for windows and screens.
class RulesTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit RulesTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonObject status();
    Q_INVOKABLE QJsonArray list();
    Q_INVOKABLE QJsonObject get(const QString& id);
    Q_INVOKABLE QJsonObject save(const QJsonObject& rule);
    Q_INVOKABLE QJsonObject setEnabled(const QString& id, bool enabled);
    Q_INVOKABLE QJsonObject remove(const QString& id);

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    void refresh() override;
    QJsonArray rules() const;
    QJsonObject failNoRule(const QString& id);
    QJsonObject failWrite();

    QJsonArray m_known;
    // Whether the file has the rules, now and in the last event.
    bool m_isPersisted = true;
    bool m_knownPersisted = true;
    bool m_isHeldOnRenumber = false;
    qint64 m_revision = 0;
};

} // namespace PhosphorPlacementIpc
