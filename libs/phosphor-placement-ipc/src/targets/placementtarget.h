// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "enginetarget.h"

#include <PhosphorIpc/IpcAccess.h>
#include <PhosphorPlacementIpc/PlacementIpcHost.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace PhosphorPlacementIpc {

/// The state of the engine and its windows.
class PlacementTarget : public EngineTarget
{
    Q_OBJECT
public:
    PlacementTarget(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options);

    Q_INVOKABLE QJsonObject status();
    Q_INVOKABLE QJsonArray windows(const QJsonObject& filter = {});
    Q_INVOKABLE QJsonObject window(const QString& windowId);
    Q_INVOKABLE QJsonArray zones(const QString& screen = {});
    Q_INVOKABLE QJsonArray tiles(const QString& screen = {});
    Q_INVOKABLE QJsonArray shortcuts();

    Q_INVOKABLE QJsonObject activate(const QString& windowId);
    Q_INVOKABLE QJsonObject setFloating(const QString& windowId, bool floating);
    Q_INVOKABLE QJsonObject toggleFloating(const QString& windowId);
    Q_INVOKABLE QJsonObject moveToZone(const QString& windowId, const QVariant& zone, const QString& screen = {});
    Q_INVOKABLE QJsonObject moveToDesktop(const QString& windowId, int desktop);
    Q_INVOKABLE QJsonObject swap(const QString& windowId, const QString& otherWindowId);
    Q_INVOKABLE QJsonObject restoreSize();
    Q_INVOKABLE QJsonObject promote(const QString& windowId);
    Q_INVOKABLE QJsonObject focusDirection(const QString& direction, const QString& screen = {});
    Q_INVOKABLE QJsonObject resizeStep(const QString& windowId, const QStringList& edges, int dx, int dy);
    Q_INVOKABLE QJsonObject snapAll(const QString& screen = {});
    Q_INVOKABLE QJsonObject resnap(const QString& screen = {});
    Q_INVOKABLE QJsonObject retile(const QString& screen = {});
    Q_INVOKABLE QJsonObject toggleTiling(const QString& screen = {});
    Q_INVOKABLE QJsonObject setDropProxy(const QString& screen, const QJsonObject& proxy);
    Q_INVOKABLE QJsonObject clearDropProxy(const QString& screen = {});

    void connectionClosed(quint64 connection) override;
    void releaseAll() override;

    void setLocked(bool locked);
    [[nodiscard]] bool isLocked() const
    {
        return m_isLocked;
    }

    static QList<PhosphorIpc::IpcFunctionInfo> functionInfo();
    static QList<PhosphorIpc::IpcEventInfo> eventInfo();

Q_SIGNALS:
    void statusChanged(const QJsonObject& status);
    void windowsChanged(const QJsonObject& change);
    void focusChanged(const QJsonObject& change);
    void tilesChanged(const QJsonObject& change);
    void shortcutsChanged(const QJsonObject& change);

private:
    /// What a signal of the engine can change.
    enum Part {
        Status = 1,
        Windows = 2,
        Focus = 4,
        Tiles = 8,
        AllParts = Status | Windows | Focus | Tiles,
    };
    Q_DECLARE_FLAGS(Parts, Part)
    friend constexpr Parts operator|(Part a, Part b)
    {
        return Parts(a) | b;
    }

    PlacementStatus currentStatus() const;
    /// Does @p action with the ID that the engine has for the window.
    template<typename Action>
    QJsonObject withWindow(const QString& windowId, Action action);
    template<typename Action>
    QJsonObject withScreen(const QString& screen, Action action);
    /// Reads the stale parts again.
    void refresh() override;
    /// Reads the stale parts that a client waits for.
    void refreshAwaited() override;
    void refresh(Parts parts);
    void refreshStatus();
    void refreshWindows();
    void refreshFocus();
    void refreshTiles();

    const HostOptions m_options;
    // The parts that a signal can have changed since their last read.
    Parts m_stale;
    bool m_isLocked = true;
    // What the clients have: the windows by their ID, without their geometry,
    // and without a title that they did not get.
    QHash<QString, WindowInfo> m_windows;
    qint64 m_revision = 0;
    QString m_focusedWindow;
    QHash<QString, QList<TileInfo>> m_tiles;
    PlacementStatus m_known;
    // The connections that gave a drop proxy.
    QSet<quint64> m_proxyOwners;
};

} // namespace PhosphorPlacementIpc
