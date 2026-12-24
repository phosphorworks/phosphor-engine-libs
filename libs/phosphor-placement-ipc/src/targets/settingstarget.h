// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorIpc/IpcPendingReply.h>

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>

#include <optional>
#include <vector>

namespace PhosphorPlacementIpc {

/// The settings of the engine, and what it took from their file.
class SettingsTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit SettingsTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonObject get(const QJsonArray& keys = {});
    Q_INVOKABLE QJsonObject schema(const QJsonArray& keys = {});
    Q_INVOKABLE QJsonObject set(const QJsonObject& values);
    Q_INVOKABLE void preview(const QJsonObject& values);
    Q_INVOKABLE void endPreview();
    Q_INVOKABLE QJsonObject status();
    Q_INVOKABLE void runningWindows();

    void connectionClosed(quint64 connection) override;
    void releaseAll() override;
    /// After an unlock, `changed` names what the answers left out.
    void setLocked(bool locked);

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);
    void applied(const QJsonObject& file);

private:
    void refresh() override;
    void refreshAwaited() override;
    void refreshValues();
    void refreshFile();
    PhosphorEngineRuntime::SettingsService* service() const;
    /// The names, or all of them for an empty list. Fails the call for a wrong one.
    std::optional<QStringList> keysArgument(const QJsonArray& keys);
    QJsonObject failNoKey(const QString& key);
    /// Whether the change was made. Fails the call when it was not.
    bool isDone(const PhosphorEngineRuntime::SettingsChange& change);
    /// Another connection shows a preview now.
    bool isPreviewOfAnother() const;
    void finishRunningWindows(const QString& json);

    // Nothing until the first client.
    std::optional<QJsonObject> m_known;
    std::optional<QJsonObject> m_applied;
    bool m_areValuesStale = true;
    bool m_isFileStale = true;
    qint64 m_revision = 0;
    qint64 m_fileRevision = 0;
    QSet<QString> m_leftOut;
    QSet<QString> m_unlocked;
    quint64 m_previewer = 0;
    std::vector<PhosphorIpc::IpcPendingReply> m_windowReplies;
    QTimer m_windowTimer;
};

} // namespace PhosphorPlacementIpc
