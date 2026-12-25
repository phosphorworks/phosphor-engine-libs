// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "desktopstarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>

namespace PhosphorPlacementIpc {

using PhosphorScreens::ScreenManager;
using PhosphorWorkspaces::ActivityManager;
using PhosphorWorkspaces::VirtualDesktopManager;

DesktopsTarget::DesktopsTarget(PhosphorEngineRuntime::EngineRuntime* runtime)
    : EngineTarget(runtime)
    , m_known(desktops())
    , m_knownActivities(activityList())
{
    if (VirtualDesktopManager* const manager = engine()->virtualDesktopManager()) {
        watch(manager, &VirtualDesktopManager::desktopsChanged);
        watch(manager, &VirtualDesktopManager::desktopCountChanged);
        watch(manager, &VirtualDesktopManager::currentDesktopChanged);
        watch(manager, &VirtualDesktopManager::screenDesktopChanged);
        watch(manager, &VirtualDesktopManager::screenDesktopSeeded);
    }
    // `current` names the screens.
    ScreenManager* const screens = engine()->screenManager();
    watch(screens, &ScreenManager::screenAdded);
    watch(screens, &ScreenManager::screenRemoved);
    watch(screens, &ScreenManager::virtualScreensChanged);
    watch(screens, &ScreenManager::screenIdentifierChanged);
    if (ActivityManager* const manager = engine()->activityManager()) {
        watch(manager, &ActivityManager::currentActivityChanged);
        watch(manager, &ActivityManager::activitiesChanged);
    }
}

QList<DesktopInfo> DesktopsTarget::desktops() const
{
    const QStringList names = engine()->layoutService()->getVirtualDesktopNames();
    const QStringList ids = engine()->layoutService()->getVirtualDesktopIds();
    QList<DesktopInfo> result;
    result.reserve(names.size());
    for (int i = 0; i < names.size(); ++i) {
        result.append(DesktopInfo{.number = i + 1, .id = ids.value(i), .name = names.at(i), .current = {}});
    }
    const VirtualDesktopManager* const manager = engine()->virtualDesktopManager();
    const QStringList screens = engine()->screenManager()->effectiveScreenIds();
    for (const QString& screen : screens) {
        const int current = manager ? manager->currentDesktopForScreen(screen) : 1;
        if (current >= 1 && current <= result.size()) {
            result[current - 1].current.append(screen);
        }
    }
    return result;
}

ActivityList DesktopsTarget::activityList() const
{
    ActivityList list;
    const ActivityManager* const manager = engine()->activityManager();
    if (!manager || !engine()->layoutService()->isActivitiesAvailable()) {
        return list;
    }
    list.available = true;
    list.current = manager->currentActivity();
    const QStringList ids = manager->activities();
    for (const QString& id : ids) {
        list.activities.append(
            ActivityInfo{.id = id, .name = manager->activityName(id), .icon = manager->activityIcon(id)});
    }
    return list;
}

QJsonArray DesktopsTarget::list()
{
    refreshDesktops();
    return listToJson(desktops());
}

QJsonObject DesktopsTarget::activities()
{
    refreshActivities();
    return activityList().toJson();
}

void DesktopsTarget::refresh()
{
    refreshDesktops();
    refreshActivities();
}

void DesktopsTarget::refreshAwaited()
{
    // The change of the other event stays for its next subscriber.
    if (hasSubscribers(Event::Changed)) {
        refreshDesktops();
    }
    if (hasSubscribers(Event::ActivitiesChanged)) {
        refreshActivities();
    }
}

void DesktopsTarget::refreshDesktops()
{
    if (!engine()) {
        return;
    }
    logRead("desktops");
    const QList<DesktopInfo> now = desktops();
    if (now != m_known) {
        m_known = now;
        Q_EMIT changed({{QStringLiteral("revision"), ++m_revision}});
    }
}

void DesktopsTarget::refreshActivities()
{
    if (!engine()) {
        return;
    }
    logRead("activities");
    const ActivityList now = activityList();
    if (now != m_knownActivities) {
        m_knownActivities = now;
        Q_EMIT activitiesChanged({{QStringLiteral("current"), now.current}});
    }
}

QList<PhosphorIpc::IpcFunctionInfo> DesktopsTarget::functionInfo()
{
    using namespace PhosphorIpc;
    return {
        {.name = QStringLiteral("list"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The virtual desktops, in their order."),
         .result = {.description = QStringLiteral("One entry for each desktop."),
                    .fields = {{.name = QStringLiteral("number"),
                                .description = QStringLiteral("From 1."),
                                .type = QStringLiteral("integer")},
                               {.name = QStringLiteral("id"),
                                .description = QStringLiteral("Stays when the desktop moves. Empty without IDs."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("name"),
                                .description = QStringLiteral("The name."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("current"),
                                .description = QStringLiteral("The IDs of the screens that show it."),
                                .type = QStringLiteral("array")}}}},
        {.name = QStringLiteral("activities"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The activities."),
         .result = {.description = QStringLiteral("The activities of the desktop environment."),
                    .fields = {{.name = QStringLiteral("available"),
                                .description = QStringLiteral("Whether the desktop environment can have activities."),
                                .type = QStringLiteral("boolean")},
                               {.name = QStringLiteral("current"),
                                .description = QStringLiteral("The ID of the current activity."),
                                .type = QStringLiteral("string")},
                               {.name = QStringLiteral("activities"),
                                .description = QStringLiteral("Objects with id, name and icon."),
                                .type = QStringLiteral("array")}}}},
    };
}

QList<PhosphorIpc::IpcEventInfo> DesktopsTarget::eventInfo()
{
    return {
        {.name = QString(Event::Changed),
         .description = QStringLiteral("The desktops changed, or a screen shows another one."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`revision` grows by one with each event.")}},
         .query = QStringLiteral("list")},
        {.name = QString(Event::ActivitiesChanged),
         .description = QStringLiteral("An activity came or went, or another one is current. A new name or icon alone "
                                       "can send it later, with the next query."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`current` is the ID of the current activity.")}},
         .query = QStringLiteral("activities")}};
}

} // namespace PhosphorPlacementIpc
