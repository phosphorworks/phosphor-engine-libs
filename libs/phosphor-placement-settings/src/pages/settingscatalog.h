// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/DesktopRemap.h>
#include <PhosphorIpc/IpcClient.h>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtTypes>

namespace PhosphorPlacementControlCore {
class PlacementIpcClient;
} // namespace PhosphorPlacementControlCore

namespace PhosphorPlacementSettings {

using PhosphorPlacementControlCore::PlacementIpcClient;
class LayoutStore;

/// The virtual desktops as the placement host last reported them.
struct DesktopState
{
    /// 1 when the read failed: a display fallback only.
    int count = 1;
    /// Whether count came from the host. A caller that refuses or deletes
    /// on the strength of the count reads this, not the count.
    bool countFromDaemon = false;
    QStringList names;

    bool operator==(const DesktopState&) const = default;
};

/// The activities as the placement host last reported them.
struct ActivityState
{
    bool available = false;
    /// One map per activity, with `id`, `name`, and `icon`.
    QVariantList activities;
    QString current;

    bool operator==(const ActivityState&) const = default;
};

/// Builds a DesktopState from a desktops.list() IPC reply. A failed or
/// malformed reply gives the fallback with countFromDaemon == false. @p ok is
/// set to whether a valid desktop list arrived. @p ids receives the stable
/// desktop ids when at least one entry carries a non-empty id.
[[nodiscard]] DesktopState desktopStateFromIpc(const PhosphorIpc::IpcReply& reply, bool* ok = nullptr,
                                               QStringList* ids = nullptr);

/// Builds an ActivityState from a desktops.activities() IPC reply. A failed,
/// malformed, or unavailable reply gives an empty ActivityState.
[[nodiscard]] ActivityState activityStateFromIpc(const PhosphorIpc::IpcReply& reply);

/// The lists that more than one page shows names from: the layouts (with the
/// options of the active layout match of a rule), the virtual desktops and the
/// activities. It is the `catalog` part of each page that needs them.
///
/// It owns the desktops and the activities, which it reads asynchronously from
/// the placement host over PlacementIpcClient and keeps current through IPC
/// events. The layouts are LayoutStore's, and it forwards their change signal.
class SettingsCatalog : public QObject
{
    Q_OBJECT

    /// The layouts, each a map with `id` and `displayName`. The tiling
    /// algorithms are in the list with an "autotile:" prefix on the id.
    Q_PROPERTY(QVariantList layouts READ layouts NOTIFY layoutsChanged)
    /// The choices of the active layout match of a rule: the layouts, with
    /// each scrolling template under its "scrolling:" id.
    Q_PROPERTY(QVariantList activeLayoutMatchOptions READ activeLayoutMatchOptions NOTIFY layoutsChanged)
    Q_PROPERTY(int virtualDesktopCount READ virtualDesktopCount NOTIFY virtualDesktopsChanged)
    /// The names of the virtual desktops, in desktop order (desktop 1 first).
    Q_PROPERTY(QStringList virtualDesktopNames READ virtualDesktopNames NOTIFY virtualDesktopsChanged)
    Q_PROPERTY(bool activitiesAvailable READ activitiesAvailable NOTIFY activitiesChanged)
    Q_PROPERTY(QVariantList activities READ activities NOTIFY activitiesChanged)
    Q_PROPERTY(QString currentActivity READ currentActivity NOTIFY activitiesChanged)

public:
    explicit SettingsCatalog(LayoutStore& layouts, QObject* parent = nullptr, PlacementIpcClient* ipc = nullptr);
    ~SettingsCatalog() override;

    [[nodiscard]] QVariantList layouts() const;
    [[nodiscard]] QVariantList activeLayoutMatchOptions() const;
    /// The desktops as the placement host last reported them.
    [[nodiscard]] DesktopState desktops() const;
    [[nodiscard]] int virtualDesktopCount() const;
    /// Whether virtualDesktopCount came from the host. See DesktopState.
    [[nodiscard]] bool virtualDesktopCountFromDaemon() const;
    [[nodiscard]] QStringList virtualDesktopNames() const;
    /// The stable ids of the desktops as the host last reported them, in
    /// desktop order. Empty before the first answer.
    [[nodiscard]] QStringList virtualDesktopIds() const;
    [[nodiscard]] bool activitiesAvailable() const;
    [[nodiscard]] QVariantList activities() const;
    [[nodiscard]] QString currentActivity() const;

    /// Reads the desktops asynchronously over IPC. Emits virtualDesktopsChanged
    /// when the state changes and desktopsRenumbered when stable ids renumber.
    void refreshDesktops();
    /// Reads the activities asynchronously over IPC. Emits activitiesChanged
    /// when the state changes.
    void refreshActivities();
    /// Reads both again asynchronously after the host connects or reconnects,
    /// announcing each one that changed.
    void refreshAfterDaemonStart();
    /// Subscribes to desktops.changed and desktops.activitiesChanged on the
    /// shared IPC client.
    void subscribeToDaemon();

    /// Takes @p ids as the desktop ids, and emits desktopsRenumbered when
    /// they renumber the last ids. An empty list changes nothing.
    void adoptDesktopIds(const QStringList& ids);

Q_SIGNALS:
    void layoutsChanged();
    void virtualDesktopsChanged();
    /// The host's desktops were renumbered since the last read: a desktop
    /// removed, inserted or moved. @p remap maps each old desktop number to
    /// its new one, by the stable desktop ids.
    void desktopsRenumbered(const PhosphorEngine::DesktopRemap& remap);
    void activitiesChanged();

private:
    LayoutStore& m_layouts;
    QPointer<PlacementIpcClient> m_ipc;
    int m_desktopsSub = 0;
    int m_activitiesSub = 0;
    bool m_subscribed = false;
    quint64 m_desktopGen = 0;
    quint64 m_activityGen = 0;
    DesktopState m_desktops;
    QStringList m_desktopIds;
    ActivityState m_activities;
};

} // namespace PhosphorPlacementSettings
