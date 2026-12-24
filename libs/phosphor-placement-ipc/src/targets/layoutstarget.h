// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"
#include "layoutchange.h"

#include <PhosphorIpc/IpcAccess.h>

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

namespace PhosphorPlacementIpc {

/// The zone layouts, the scrolling templates and the tiling algorithms.
class LayoutsTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit LayoutsTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonArray list(const QString& kind = {});
    Q_INVOKABLE QJsonObject get(const QString& id);
    Q_INVOKABLE QJsonObject save(const QJsonObject& layout);
    Q_INVOKABLE QJsonObject setFlags(const QString& id, const QJsonObject& flags);
    Q_INVOKABLE QJsonObject duplicate(const QString& id);
    Q_INVOKABLE void remove(const QString& id);
    Q_INVOKABLE QJsonObject importFile(const QString& path);
    Q_INVOKABLE void exportFile(const QString& id, const QString& path);
    Q_INVOKABLE void edit(const QString& id = {}, const QString& screen = {}, const QString& kind = {});

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    void refresh() override;
    QList<QJsonObject> summaries() const;
    /// The ID as the engine has it.
    static QString engineId(const QString& id);
    /// The summary of the layout, or nothing.
    std::optional<QJsonObject> summary(const QString& id) const;
    QJsonObject failNoLayout(const QString& id);
    QJsonObject failWrite();
    QJsonObject failLayout(const LayoutFault& fault);
    /// The layout after a write, or WRITE_FAILED for an empty ID.
    QJsonObject written(const QString& id);
    QJsonObject fullLayout(const QString& id, const QString& kind) const;
    QHash<QString, QByteArray> contents() const;

    // The content of each layout by its ID.
    QHash<QString, QByteArray> m_known;
    qint64 m_revision = 0;
};

} // namespace PhosphorPlacementIpc
