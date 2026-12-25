// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "settingscatalog.h"

#include "placementsettingsnamespace.h"
#include "services/layoutstore.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QJsonArray>
#include <QJsonObject>

#include <utility>

namespace PhosphorPlacementSettings {

DesktopState desktopStateFromIpc(const PhosphorIpc::IpcReply& reply, bool* ok, QStringList* ids)
{
    DesktopState state;
    if (ids) {
        ids->clear();
    }
    if (ok) {
        *ok = false;
    }

    if (reply.isError()) {
        qCWarning(lcCore) << "refreshDesktops: desktops.list IPC call failed:" << reply.errorCode << reply.errorMessage;
        return state;
    }
    if (!reply.result.isArray()) {
        qCWarning(lcCore) << "refreshDesktops: desktops.list reply is not an array";
        return state;
    }

    const QList<PhosphorPlacementIpc::DesktopInfo> parsed =
        PhosphorPlacementIpc::listFromJson<PhosphorPlacementIpc::DesktopInfo>(reply.result.toArray());
    if (parsed.isEmpty()) {
        qCWarning(lcCore) << "refreshDesktops: desktops.list returned no valid desktops";
        return state;
    }

    state.count = static_cast<int>(parsed.size());
    state.countFromDaemon = true;
    state.names.reserve(parsed.size());

    QStringList rawIds;
    rawIds.reserve(parsed.size());
    bool anyId = false;
    for (const PhosphorPlacementIpc::DesktopInfo& info : parsed) {
        state.names.append(info.name);
        rawIds.append(info.id);
        if (!info.id.isEmpty()) {
            anyId = true;
        }
    }
    if (ids && anyId) {
        *ids = std::move(rawIds);
    }
    if (ok) {
        *ok = true;
    }
    return state;
}

ActivityState activityStateFromIpc(const PhosphorIpc::IpcReply& reply)
{
    ActivityState state;
    if (reply.isError()) {
        qCWarning(lcCore) << "refreshActivities: desktops.activities IPC call failed:" << reply.errorCode
                          << reply.errorMessage;
        return state;
    }
    if (!reply.result.isObject()) {
        qCWarning(lcCore) << "refreshActivities: desktops.activities reply is not an object";
        return state;
    }

    const std::optional<PhosphorPlacementIpc::ActivityList> parsed =
        PhosphorPlacementIpc::ActivityList::fromJson(reply.result.toObject());
    if (!parsed) {
        qCWarning(lcCore) << "refreshActivities: desktops.activities reply is malformed";
        return state;
    }
    if (!parsed->available) {
        return state;
    }

    state.available = true;
    state.current = parsed->current;
    state.activities.reserve(parsed->activities.size());
    for (const PhosphorPlacementIpc::ActivityInfo& activity : parsed->activities) {
        state.activities.append(QVariantMap{{QStringLiteral("id"), activity.id},
                                            {QStringLiteral("name"), activity.name},
                                            {QStringLiteral("icon"), activity.icon}});
    }
    return state;
}

SettingsCatalog::SettingsCatalog(LayoutStore& layouts, QObject* parent, PlacementIpcClient* ipc)
    : QObject(parent)
    , m_layouts(layouts)
    , m_ipc(ipc)
{
    connect(&m_layouts, &LayoutStore::layoutsChanged, this, &SettingsCatalog::layoutsChanged);
}

SettingsCatalog::~SettingsCatalog()
{
    if (m_ipc) {
        if (m_desktopsSub != 0) {
            m_ipc->unsubscribe(m_desktopsSub);
        }
        if (m_activitiesSub != 0) {
            m_ipc->unsubscribe(m_activitiesSub);
        }
    }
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

QStringList SettingsCatalog::virtualDesktopIds() const
{
    return m_desktopIds;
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

void SettingsCatalog::refreshDesktops()
{
    const quint64 gen = ++m_desktopGen;
    if (!m_ipc || !m_ipc->isConnected()) {
        return;
    }
    m_ipc->call(PhosphorPlacementIpc::Target::Desktops, QLatin1StringView("list"), {}, this,
                [this, gen](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_desktopGen) {
                        return;
                    }
                    bool ok = false;
                    QStringList ids;
                    DesktopState fresh = desktopStateFromIpc(reply, &ok, &ids);
                    const bool stateChanged = (fresh != m_desktops);
                    if (stateChanged) {
                        m_desktops = std::move(fresh);
                    }
                    if (ok) {
                        adoptDesktopIds(ids);
                    }
                    if (stateChanged) {
                        Q_EMIT virtualDesktopsChanged();
                    }
                });
}

void SettingsCatalog::refreshActivities()
{
    const quint64 gen = ++m_activityGen;
    if (!m_ipc || !m_ipc->isConnected()) {
        return;
    }
    m_ipc->call(PhosphorPlacementIpc::Target::Desktops, QLatin1StringView("activities"), {}, this,
                [this, gen](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_activityGen) {
                        return;
                    }
                    ActivityState fresh = activityStateFromIpc(reply);
                    if (fresh != m_activities) {
                        m_activities = std::move(fresh);
                        Q_EMIT activitiesChanged();
                    }
                });
}

void SettingsCatalog::refreshAfterDaemonStart()
{
    refreshDesktops();
    refreshActivities();
}

void SettingsCatalog::subscribeToDaemon()
{
    if (!m_ipc || m_subscribed) {
        return;
    }
    m_subscribed = true;
    m_desktopsSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Desktops, PhosphorPlacementIpc::Event::Changed);
    m_activitiesSub =
        m_ipc->subscribe(PhosphorPlacementIpc::Target::Desktops, PhosphorPlacementIpc::Event::ActivitiesChanged);

    connect(m_ipc, &PlacementIpcClient::ready, this, &SettingsCatalog::refreshAfterDaemonStart);
    connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
        ++m_desktopGen;
        ++m_activityGen;
        // Reset live desktop and activity state while keeping m_desktopIds so a
        // reconnect still detects renumbering across the offline interval.
        const DesktopState defaultDesktops;
        if (m_desktops != defaultDesktops) {
            m_desktops = defaultDesktops;
            Q_EMIT virtualDesktopsChanged();
        }
        const ActivityState defaultActivities;
        if (m_activities != defaultActivities) {
            m_activities = defaultActivities;
            Q_EMIT activitiesChanged();
        }
    });
    connect(m_ipc, &PlacementIpcClient::eventReceived, this,
            [this](const QString& target, const QString& signalName, const QJsonArray&) {
                if (target != PhosphorPlacementIpc::Target::Desktops) {
                    return;
                }
                if (signalName == PhosphorPlacementIpc::Event::Changed) {
                    refreshDesktops();
                } else if (signalName == PhosphorPlacementIpc::Event::ActivitiesChanged) {
                    refreshActivities();
                }
            });
}

} // namespace PhosphorPlacementSettings
