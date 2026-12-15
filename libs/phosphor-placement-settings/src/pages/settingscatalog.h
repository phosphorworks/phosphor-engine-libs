// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorEngine/DesktopRemap.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

class QDBusMessage;

namespace PhosphorPlacementSettings {

class LayoutStore;

/// The virtual desktops as the daemon last reported them.
struct DesktopState
{
    /// 1 when the read failed: a display fallback only.
    int count = 1;
    /// Whether count came from the daemon. A caller that refuses or deletes
    /// on the strength of the count reads this, not the count.
    bool countFromDaemon = false;
    QStringList names;

    bool operator==(const DesktopState&) const = default;
};

/// The activities as the daemon last reported them.
struct ActivityState
{
    bool available = false;
    /// One map per activity, with `id` and `name`.
    QVariantList activities;
    QString current;

    bool operator==(const ActivityState&) const = default;
};

/// The desktop state from the replies of getVirtualDesktopCount and
/// getVirtualDesktopNames. A failed or empty reply gives the fallback for its
/// half. @p ok is set to whether both halves came from the daemon.
DesktopState desktopStateFromReplies(const QDBusMessage& countReply, const QDBusMessage& namesReply, bool* ok);
/// The activity state from the replies of isActivitiesAvailable,
/// getAllActivitiesInfo and getCurrentActivity. A failed reply clears its
/// part, and no activities are read while the subsystem is not available.
ActivityState activityStateFromReplies(const QDBusMessage& availableReply, const QDBusMessage& infoReply,
                                       const QDBusMessage& currentReply);

/// The lists that more than one page shows names from: the layouts (with the
/// options of the active layout match of a rule), the virtual desktops and the
/// activities. It is the `catalog` part of each page that needs them.
///
/// It owns the desktops and the activities, which it reads from the daemon
/// and keeps current through the daemon's signals. The layouts are
/// LayoutStore's, and it forwards their change signal.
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
    explicit SettingsCatalog(LayoutStore& layouts, QObject* parent = nullptr);

    QVariantList layouts() const;
    QVariantList activeLayoutMatchOptions() const;
    /// The desktops as the daemon last reported them.
    DesktopState desktops() const;
    int virtualDesktopCount() const;
    /// Whether virtualDesktopCount came from the daemon. See DesktopState.
    bool virtualDesktopCountFromDaemon() const;
    QStringList virtualDesktopNames() const;
    /// The stable ids of the desktops as the daemon last reported them, in
    /// desktop order. Empty before the first answer.
    QStringList virtualDesktopIds() const;
    bool activitiesAvailable() const;
    QVariantList activities() const;
    QString currentActivity() const;

    /// Reads the desktops from the daemon (blocking calls). True when both
    /// halves came from the daemon. Emits no virtualDesktopsChanged, but
    /// desktopsRenumbered when the ids show that desktops were renumbered.
    bool refreshDesktops();
    /// Reads the activities from the daemon (blocking calls), with no signal.
    void refreshActivities();
    /// Reads both again after the daemon started, and announces each one
    /// that changed.
    void refreshAfterDaemonStart();
    /// Connects the daemon's desktop and activity signals. A failed connect
    /// is appended to @p failed.
    void subscribeToDaemon(QStringList& failed);

Q_SIGNALS:
    void layoutsChanged();
    void virtualDesktopsChanged();
    /// The daemon's desktops were renumbered since the last read: a desktop
    /// removed, inserted or moved. @p remap maps each old desktop number to
    /// its new one, by the stable desktop ids. A part that keeps desktop
    /// numbers moves them through it.
    void desktopsRenumbered(const PhosphorEngine::DesktopRemap& remap);
    void activitiesChanged();

private Q_SLOTS:
    void onDaemonDesktopsChanged();
    /// The daemon's ids of the desktops, after a desktop was added, removed
    /// or moved.
    void onDaemonDesktopIdsChanged(const QStringList& ids);
    void onDaemonActivitiesChanged();

private:
    /// Reads the count and the names from the daemon (blocking calls). True
    /// when both came from the daemon.
    bool readDesktopState();
    /// Takes @p ids as the desktop ids, and emits desktopsRenumbered when
    /// they renumber the last ids. An empty list (no answer) changes nothing.
    void adoptDesktopIds(const QStringList& ids);

    LayoutStore& m_layouts;
    DesktopState m_desktops;
    QStringList m_desktopIds;
    ActivityState m_activities;
};

} // namespace PhosphorPlacementSettings
