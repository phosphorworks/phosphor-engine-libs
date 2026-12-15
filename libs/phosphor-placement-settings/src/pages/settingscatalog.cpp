// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "settingscatalog.h"

#include "placementsettingsnamespace.h"
#include "services/layoutstore.h"
#include "utils/dbusutils.h"

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QDBusMessage>
#include <QJsonArray>
#include <QJsonObject>

#include <utility>

namespace PhosphorPlacementSettings {

namespace {

/// True for a successful reply that carries an answer. An argument-less
/// ReplyMessage is a successful call that answered nothing, which is no more
/// usable than a transport error.
bool answered(const QDBusMessage& reply)
{
    return reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty();
}

QString failure(const QDBusMessage& reply)
{
    return reply.type() == QDBusMessage::ErrorMessage
        ? QStringLiteral("D-Bus call failed: %1").arg(reply.errorMessage())
        : QStringLiteral("reply carried no arguments");
}

QDBusMessage callLayoutRegistry(const char* method)
{
    return DaemonDBus::callDaemon(QString(PhosphorProtocol::Service::Interface::LayoutRegistry),
                                  QString::fromLatin1(method));
}

} // namespace

DesktopState desktopStateFromReplies(const QDBusMessage& countReply, const QDBusMessage& namesReply, bool* ok)
{
    DesktopState state;
    if (answered(countReply)) {
        state.count = countReply.arguments().first().toInt();
        state.countFromDaemon = true;
    } else {
        // Reset to the single-desktop default, so QML does not render desktop
        // indices the daemon no longer enumerates. A DISPLAY fallback only:
        // countFromDaemon stays false, which is what stops a caller reading it
        // as "the user really is down to one desktop" and pruning every list
        // that names desktop 2 and up.
        qCWarning(lcCore) << "refreshDesktops: getVirtualDesktopCount" << failure(countReply);
    }
    bool namesOk = false;
    if (answered(namesReply)) {
        state.names = namesReply.arguments().first().toStringList();
        namesOk = true;
    } else {
        qCWarning(lcCore) << "refreshDesktops: getVirtualDesktopNames" << failure(namesReply);
    }
    // Both halves have to have landed. The two calls fail independently, and
    // a count without names (or names without a count) is a half-refreshed
    // view that no destructive caller should act on. The prune only consumes
    // the count, but a names failure with a good count still means the D-Bus
    // session is degraded, and skipping one prune cycle is the cheap,
    // non-destructive posture.
    if (ok) {
        *ok = state.countFromDaemon && namesOk;
    }
    return state;
}

ActivityState activityStateFromReplies(const QDBusMessage& availableReply, const QDBusMessage& infoReply,
                                       const QDBusMessage& currentReply)
{
    ActivityState state;
    if (answered(availableReply)) {
        state.available = availableReply.arguments().first().toBool();
    } else {
        // A D-Bus error counts as an explicit "false". Otherwise each read
        // below would also fail, and QML would render activities the daemon
        // can no longer enumerate.
        qCWarning(lcCore) << "refreshActivities: isActivitiesAvailable" << failure(availableReply);
    }
    if (!state.available) {
        // The activities subsystem went away (kactivities not running, the
        // plugin disabled), so nothing stale stays.
        return state;
    }
    if (infoReply.type() != QDBusMessage::ErrorMessage) {
        // A malformed or non-array payload comes back as an empty array (the
        // helper warns), and an empty array clears the list: an activity set
        // that cannot be trusted to match the daemon's view is not shown.
        const QJsonArray arr =
            DaemonDBus::replyJsonArray(infoReply, QLatin1String("refreshActivities: getAllActivitiesInfo"));
        state.activities.reserve(arr.size());
        for (const auto& val : arr) {
            state.activities.append(val.toObject().toVariantMap());
        }
    } else {
        qCWarning(lcCore) << "refreshActivities: getAllActivitiesInfo D-Bus call failed:" << infoReply.errorMessage();
    }
    if (answered(currentReply)) {
        state.current = currentReply.arguments().first().toString();
    } else {
        // Cleared on error, as above. Keeping the previous id would also
        // defeat the change detection after a daemon restart, which compares
        // the current activity with the one last seen.
        qCWarning(lcCore) << "refreshActivities: getCurrentActivity" << failure(currentReply);
    }
    return state;
}

SettingsCatalog::SettingsCatalog(LayoutStore& layouts, QObject* parent)
    : QObject(parent)
    , m_layouts(layouts)
{
    connect(&m_layouts, &LayoutStore::layoutsChanged, this, &SettingsCatalog::layoutsChanged);
}

QVariantList SettingsCatalog::layouts() const
{
    return m_layouts.layouts();
}

QVariantList SettingsCatalog::activeLayoutMatchOptions() const
{
    return m_layouts.activeLayoutMatchOptions();
}

DesktopState SettingsCatalog::desktops() const
{
    return m_desktops;
}

int SettingsCatalog::virtualDesktopCount() const
{
    return m_desktops.count;
}

bool SettingsCatalog::virtualDesktopCountFromDaemon() const
{
    return m_desktops.countFromDaemon;
}

QStringList SettingsCatalog::virtualDesktopNames() const
{
    return m_desktops.names;
}

bool SettingsCatalog::activitiesAvailable() const
{
    return m_activities.available;
}

QVariantList SettingsCatalog::activities() const
{
    return m_activities.activities;
}

QString SettingsCatalog::currentActivity() const
{
    return m_activities.current;
}

bool SettingsCatalog::refreshDesktops()
{
    const bool ok = readDesktopState();
    // A daemon without the method, or a failed call, keeps the last ids.
    // Only here, at the first read and after a daemon start: while the
    // daemon runs, the ids come with virtualDesktopIdsChanged.
    const QDBusMessage ids = callLayoutRegistry("getVirtualDesktopIds");
    if (answered(ids)) {
        adoptDesktopIds(ids.arguments().first().toStringList());
    }
    return ok;
}

bool SettingsCatalog::readDesktopState()
{
    const QDBusMessage count = callLayoutRegistry("getVirtualDesktopCount");
    const QDBusMessage names = callLayoutRegistry("getVirtualDesktopNames");
    bool ok = false;
    m_desktops = desktopStateFromReplies(count, names, &ok);
    return ok;
}

QStringList SettingsCatalog::virtualDesktopIds() const
{
    return m_desktopIds;
}

void SettingsCatalog::adoptDesktopIds(const QStringList& ids)
{
    if (ids.isEmpty() || ids == m_desktopIds) {
        return;
    }
    const QStringList previous = std::exchange(m_desktopIds, ids);
    // The first ids are no change: nothing was kept in another numbering.
    if (previous.isEmpty()) {
        return;
    }
    const PhosphorEngine::DesktopRemap remap = PhosphorEngine::DesktopRemap::fromIds(previous, ids);
    if (!remap.isIdentity()) {
        Q_EMIT desktopsRenumbered(remap);
    }
}

void SettingsCatalog::refreshActivities()
{
    const QDBusMessage available = callLayoutRegistry("isActivitiesAvailable");
    // The two reads that follow are made only while the subsystem is
    // available, as before.
    const bool isAvailable = answered(available) && available.arguments().first().toBool();
    const QDBusMessage info = isAvailable ? callLayoutRegistry("getAllActivitiesInfo") : QDBusMessage();
    const QDBusMessage current = isAvailable ? callLayoutRegistry("getCurrentActivity") : QDBusMessage();
    m_activities = activityStateFromReplies(available, info, current);
}

void SettingsCatalog::refreshAfterDaemonStart()
{
    // Snapshot and compare rather than emitting flat: this runs on every
    // daemon start, and the common case (a daemon restart that enumerates
    // the same desktops and activities) must not churn every bound view.
    const DesktopState desktopsBefore = m_desktops;
    refreshDesktops();
    if (m_desktops.count != desktopsBefore.count || m_desktops.names != desktopsBefore.names) {
        Q_EMIT virtualDesktopsChanged();
    }
    const ActivityState activitiesBefore = m_activities;
    refreshActivities();
    if (m_activities != activitiesBefore) {
        Q_EMIT activitiesChanged();
    }
}

void SettingsCatalog::subscribeToDaemon(QStringList& failed)
{
    const QString iface = QString(PhosphorProtocol::Service::Interface::LayoutRegistry);
    DaemonDBus::subscribe(iface, QStringLiteral("virtualDesktopCountChanged"), this, SLOT(onDaemonDesktopsChanged()),
                          failed);
    DaemonDBus::subscribe(iface, QStringLiteral("virtualDesktopNamesChanged"), this, SLOT(onDaemonDesktopsChanged()),
                          failed);
    DaemonDBus::subscribe(iface, QStringLiteral("virtualDesktopIdsChanged"), this,
                          SLOT(onDaemonDesktopIdsChanged(QStringList)), failed);
    DaemonDBus::subscribe(iface, QStringLiteral("activitiesChanged"), this, SLOT(onDaemonActivitiesChanged()), failed);
    DaemonDBus::subscribe(iface, QStringLiteral("currentActivityChanged"), this, SLOT(onDaemonActivitiesChanged()),
                          failed);
}

void SettingsCatalog::onDaemonDesktopsChanged()
{
    readDesktopState();
    // Unconditional on purpose, against the usual emit-on-change discipline.
    // This is an externally driven session event: the compositor is the
    // change authority, so it only tells us when something actually moved,
    // and a spurious re-emit costs a model refresh and nothing else.
    Q_EMIT virtualDesktopsChanged();
}

void SettingsCatalog::onDaemonDesktopIdsChanged(const QStringList& ids)
{
    // The ids come with the signal, so no call is needed. The count and the
    // names come with their own signals.
    adoptDesktopIds(ids);
}

void SettingsCatalog::onDaemonActivitiesChanged()
{
    refreshActivities();
    // Unconditional for the same reason as virtualDesktopsChanged above.
    Q_EMIT activitiesChanged();
}

} // namespace PhosphorPlacementSettings
