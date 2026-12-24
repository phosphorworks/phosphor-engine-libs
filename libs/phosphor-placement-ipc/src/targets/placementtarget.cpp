// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementtarget.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/ActivityManager.h>

#include <utility>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::ScrollingService;
using PhosphorEngineRuntime::Settings;
using PhosphorEngineRuntime::TilingService;
using PhosphorScreens::ScreenManager;

PlacementTarget::PlacementTarget(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options)
    : EngineTarget(runtime)
    , m_options(std::move(options))
    , m_known(currentStatus())
{
    watch(engine()->tilingService(), &TilingService::enabledChanged);
    watch(engine()->tilingService(), &TilingService::managedScreensChanged);
    watch(engine()->scrollingService(), &ScrollingService::scrollingScreensChanged);
    watch(engine()->settings(), &Settings::scrollingEnabledChanged);
    ScreenManager* const screens = engine()->screenManager();
    watch(screens, &ScreenManager::screenAdded);
    watch(screens, &ScreenManager::screenRemoved);
    watch(screens, &ScreenManager::virtualScreensChanged);
    watch(screens, &ScreenManager::screenIdentifierChanged);
    if (PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager()) {
        watch(activities, &PhosphorWorkspaces::ActivityManager::activitiesChanged);
    }
}

PlacementStatus PlacementTarget::currentStatus() const
{
    PlacementStatus status;
    status.running = true;
    status.locked = m_isLocked;
    status.apiMajor = ApiMajor;
    status.apiMinor = ApiMinor;
    status.hostName = m_options.hostName;
    status.hostVersion = m_options.hostVersion;
    status.inProcess = m_options.mode == HostOptions::Mode::InProcessCompositor;
    if (engine()->layoutService()->isActivitiesAvailable()) {
        status.capabilities.append(QString(Capability::Activities));
    }
    status.capabilities.append(QString(Capability::VirtualScreens));
    status.tilingEnabled = engine()->tilingService()->enabled();
    status.managedScreens = engine()->tilingService()->managedScreens();
    status.scrollingEnabled = engine()->settings()->scrollingEnabled();
    status.scrollingScreens = engine()->scrollingService()->scrollingScreens();
    status.screens = engine()->screenManager()->effectiveScreenIds();
    status.focusedWindow = engine()->windowTracker()->lastActiveWindowId();
    return status;
}

QJsonObject PlacementTarget::status()
{
    refresh();
    return currentStatus().toJson();
}

void PlacementTarget::setLocked(bool locked)
{
    if (m_isLocked != locked) {
        m_isLocked = locked;
        refresh();
    }
}

void PlacementTarget::refresh()
{
    if (!engine()) {
        return;
    }
    stopTimer();
    const PlacementStatus now = currentStatus();
    // The focus changes too often for an event with the whole status.
    m_known.focusedWindow = now.focusedWindow;
    if (now != m_known) {
        m_known = now;
        Q_EMIT statusChanged(now.toJson());
    }
}

QList<PhosphorIpc::IpcFunctionInfo> PlacementTarget::functionInfo()
{
    using namespace PhosphorIpc;
    return {{
        .name = QStringLiteral("status"),
        .lockClass = IpcLockClass::Allowed,
        .description = QStringLiteral("The state of the placement engine and of its host."),
        .result =
            {.description = QStringLiteral("The state."),
             .fields = {{.name = QStringLiteral("running"), .description = QStringLiteral("True.")},
                        {.name = QStringLiteral("locked"), .description = QStringLiteral("The session is locked.")},
                        {.name = QStringLiteral("api"),
                         .description = QStringLiteral("`major` and `minor` of this interface.")},
                        {.name = QStringLiteral("host"),
                         .description = QStringLiteral("`name` and `version` of the program, for a report.")},
                        {.name = QStringLiteral("inProcess"),
                         .description = QStringLiteral("The host is the compositor.")},
                        {.name = QStringLiteral("capabilities"),
                         .description = QStringLiteral("The optional parts that the host has.")},
                        {.name = QStringLiteral("tilingEnabled"),
                         .description = QStringLiteral("A screen tiles or scrolls now.")},
                        {.name = QStringLiteral("managedScreens"),
                         .description = QStringLiteral("The IDs of the screens that tile or scroll.")},
                        {.name = QStringLiteral("scrollingEnabled"),
                         .description = QStringLiteral("The setting for scrolling is on.")},
                        {.name = QStringLiteral("scrollingScreens"),
                         .description = QStringLiteral("The IDs of the screens that scroll.")},
                        {.name = QStringLiteral("screens"),
                         .description = QStringLiteral("The IDs of the screens, with the parts of a split monitor.")},
                        {.name = QStringLiteral("focusedWindow"),
                         .description = QStringLiteral("The ID of the window with the focus.")}}},
    }};
}

QList<PhosphorIpc::IpcEventInfo> PlacementTarget::eventInfo()
{
    return {
        {.name = QString(Event::StatusChanged),
         .description = QStringLiteral("The status changed. A change of only `focusedWindow` sends no event."),
         .arguments = {{.name = QStringLiteral("status"), .description = QStringLiteral("The result of status().")}},
         .query = QStringLiteral("status")}};
}

} // namespace PhosphorPlacementIpc
