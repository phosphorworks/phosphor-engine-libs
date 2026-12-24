// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace PhosphorPlacementIpc {

/// The zone layouts, the scrolling templates and the tiling algorithms.
class LayoutsTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit LayoutsTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonArray list(const QString& kind = {});
    Q_INVOKABLE QJsonObject get(const QString& id);

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    void refresh() override;
    QList<QJsonObject> summaries() const;
    QJsonObject fullLayout(const QString& id, const QString& kind) const;
    QHash<QString, QByteArray> contents() const;

    // The content of each layout by its ID.
    QHash<QString, QByteArray> m_known;
    qint64 m_revision = 0;
};

} // namespace PhosphorPlacementIpc
