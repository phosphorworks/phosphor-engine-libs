// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "placementsettingsnamespace.h"

#include <PhosphorScreens/ScreenInfo.h>
#include <PhosphorZones/AssignmentEntry.h>

#include <QList>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QtTypes>

namespace PhosphorEngineRuntime {
class ISettings;
} // namespace PhosphorEngineRuntime
namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementSettings {

/**
 * @brief Helper that manages screen list, monitor disable, and IPC screen change signals.
 *
 * Own one of these (via composition) in each module that needs screen awareness.
 */
class ScreenHelper : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool daemonUnavailable READ daemonUnavailable NOTIFY daemonUnavailableChanged)
public:
    explicit ScreenHelper(ISettings* settings, QObject* parent = nullptr, PlacementIpcClient* ipc = nullptr);
    ~ScreenHelper() override;

    /// One map per screen, as PhosphorScreens::screenInfoListToVariantList
    /// builds it, plus `pixelWidth` / `pixelHeight` and `pixelSizeKnown` when
    /// device-pixel size is reported. `width` / `height` and `displayLabel`
    /// stay logical.
    [[nodiscard]] QVariantList screens() const;

    /**
     * @brief Whether the most recent screen-list refresh fell back to Qt.
     *
     * `true` when the IPC screens.list() path was unavailable or failed and
     * the Qt-fallback ran.
     */
    [[nodiscard]] bool daemonUnavailable() const
    {
        return m_daemonUnavailable;
    }

    [[nodiscard]] bool isMonitorDisabled(PhosphorZones::AssignmentEntry::Mode mode, const QString& screenName) const;
    void setMonitorDisabled(PhosphorZones::AssignmentEntry::Mode mode, const QString& screenName, bool disabled);

    /// Subscribe to screens.changed and reconnect notifications on the IPC client.
    void connectToDaemonSignals();

public Q_SLOTS:
    void refreshScreens();
    /// Coalesce a burst of screen change notifications into one async refresh.
    void scheduleRefreshScreens();

Q_SIGNALS:
    void screensChanged();
    // Disabled-monitor changes route via ISettings::disabledMonitorsChanged(Mode);
    // ScreenHelper only marks dirty via needsSave().
    void needsSave();
    /// Emitted when the screen list refresh transitions between host-served
    /// and Qt-fallback states.
    void daemonUnavailableChanged();
    /// Emitted when setMonitorDisabled() couldn't resolve the connector name
    /// to a canonical screen id, or could not write the list.
    void monitorDisableFailed(const QString& screenName);

private:
    void applyScreens(const QList<PhosphorScreens::ScreenInfo>& infos, bool fallback);

    ISettings* m_settings = nullptr;
    QPointer<PlacementIpcClient> m_ipc;
    int m_screensSub = 0;
    bool m_connectedToIpc = false;
    quint64 m_requestGen = 0;
    QVariantList m_screens;
    bool m_daemonUnavailable = false;
    QTimer m_refreshTimer;
};

} // namespace PhosphorPlacementSettings
