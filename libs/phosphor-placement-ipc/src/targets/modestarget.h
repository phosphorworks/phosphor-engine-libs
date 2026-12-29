// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

namespace PhosphorEngine {
class PlacementEngineBase;
} // namespace PhosphorEngine

namespace PhosphorPlacementIpc {

/// Generic placement-mode discovery, state inspection, action invocation,
/// and per-screen mode switching over phosphor-ipc.
class ModesTarget : public EngineTarget
{
    Q_OBJECT
public:
    explicit ModesTarget(PhosphorEngineRuntime::EngineRuntime* runtime);

    Q_INVOKABLE QJsonObject list();
    Q_INVOKABLE QJsonObject state(const QString& screen = {}, const QString& modeId = {});
    Q_INVOKABLE QJsonObject invoke(const QString& actionId, const QJsonObject& params = {}, const QString& modeId = {},
                                   const QString& screen = {});
    Q_INVOKABLE QJsonObject setScreenMode(const QString& screen, const QString& modeId, int desktop = 0,
                                          const QString& activity = {}, bool sessionOnly = false);

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void changed(const QJsonObject& change);
    void stateChanged(const QJsonObject& change);

private:
    void watchEngine(PhosphorEngine::PlacementEngineBase* eng);
    QStringList advertisedHostCapabilities() const;
    QJsonObject buildModesList() const;
    QJsonObject buildScreenState(const QString& screenId, const QString& requestedModeId) const;
    QHash<QString, QJsonObject> captureAllStates() const;

    void refresh() override;
    void refreshAwaited() override;
    void refreshModes();
    void refreshStates();

    bool m_modesStale = false;
    bool m_statesStale = false;
    qint64 m_modesRevision = 0;
    QJsonObject m_knownModes;
    QHash<QString, QJsonObject> m_knownStates;
};

} // namespace PhosphorPlacementIpc
