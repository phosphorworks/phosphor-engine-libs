// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementtarget.h"

#include "placementreads.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/RuleService.h>
#include <PhosphorEngineRuntime/ScrollingService.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/ActivityManager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/LayoutRegistry.h>

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

namespace PhosphorPlacementIpc {

namespace {

/// A window as the clients have it.
WindowInfo knownForm(WindowInfo window, bool isLocked)
{
    // It changes too often for an event.
    window.geometry = QRect();
    if (isLocked) {
        window.title.clear();
    }
    return window;
}

} // namespace

using PhosphorEngine::WindowMetadata;
using PhosphorEngine::WindowRegistry;
using PhosphorEngineRuntime::ScrollingService;
using PhosphorEngineRuntime::Settings;
using PhosphorEngineRuntime::TilingService;
using PhosphorEngineRuntime::WindowTracker;
using PhosphorScreens::ScreenManager;

PlacementTarget::PlacementTarget(PhosphorEngineRuntime::EngineRuntime* runtime, HostOptions options)
    : EngineTarget(runtime)
    , m_options(std::move(options))
{
    const QList<WindowInfo> windows = readWindows(*engine());
    for (const WindowInfo& window : windows) {
        m_windows.insert(window.windowId, knownForm(window, m_isLocked));
    }
    m_known = currentStatus();
    m_focusedWindow = m_known.focusedWindow;
    for (const QString& screen : std::as_const(m_known.managedScreens)) {
        m_tiles.insert(screen, readTiles(*engine(), screen));
    }

    // Reads the parts again after the signal.
    const auto watchFor = [this](auto* sender, auto signal, Parts parts) {
        watch(sender, signal, [this, parts] {
            m_stale |= parts;
            startTimer();
        });
    };
    TilingService* const tiling = engine()->tilingService();
    watchFor(tiling, &TilingService::enabledChanged, AllParts);
    watchFor(tiling, &TilingService::managedScreensChanged, AllParts);
    watchFor(tiling, &TilingService::tilingChanged, AllParts);
    // It comes for each step of a strip that scrolls.
    watchFor(tiling, &TilingService::windowsTileRequested, Tiles);
    watchFor(tiling, &TilingService::windowFloatingChanged, Windows | Tiles);
    watchFor(tiling, &TilingService::focusedWindowChanged, Focus | Tiles);
    watchFor(engine()->scrollingService(), &ScrollingService::scrollingScreensChanged, AllParts);
    // A window is free only on a desktop with zones. Which desktops have them
    // depends on the assignments, the rules and the settings.
    watchFor(engine()->settings(), &Settings::settingsChanged, Status | Windows);
    watchFor(engine()->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged, Windows);
    watchFor(engine()->layoutManager(), &PhosphorZones::LayoutRegistry::layoutAssigned, Windows);
    ScreenManager* const screens = engine()->screenManager();
    watchFor(screens, &ScreenManager::screenAdded, AllParts);
    watchFor(screens, &ScreenManager::screenRemoved, AllParts);
    watchFor(screens, &ScreenManager::virtualScreensChanged, AllParts);
    watchFor(screens, &ScreenManager::screenIdentifierChanged, AllParts);
    // A rule can depend on the size and the shape of a screen.
    watchFor(screens, &ScreenManager::screenGeometryChanged, Windows);
    watchFor(screens, &ScreenManager::virtualScreenRegionsChanged, Windows);
    watchFor(screens, &ScreenManager::acceptedPixelSizeChanged, Windows);
    watchFor(engine()->settings(), &Settings::systemColorSchemeChanged, Windows);
    if (PhosphorWorkspaces::ActivityManager* const activities = engine()->activityManager()) {
        watchFor(activities, &PhosphorWorkspaces::ActivityManager::activitiesChanged, Status);
        // A free window of another activity is not in the list.
        watchFor(activities, &PhosphorWorkspaces::ActivityManager::currentActivityChanged, AllParts);
    }
    if (PhosphorWorkspaces::VirtualDesktopManager* const desktops = engine()->virtualDesktopManager()) {
        watchFor(desktops, &PhosphorWorkspaces::VirtualDesktopManager::desktopsChanged, AllParts);
        watchFor(desktops, &PhosphorWorkspaces::VirtualDesktopManager::desktopCountChanged, AllParts);
    }

    WindowTracker* const tracker = engine()->windowTracker();
    watchFor(tracker, &WindowTracker::windowStateChanged, Windows | Tiles);
    watchFor(tracker, &WindowTracker::windowFloatingChanged, Windows | Tiles);
    watchFor(tracker, &WindowTracker::windowZoneChanged, Windows | Tiles);
    watchFor(tracker, &WindowTracker::windowMetadataChanged, Windows);
    watchFor(tracker, &WindowTracker::windowUrgencyChanged, Windows);
    watchFor(tracker, &WindowTracker::activeWindowChanged, Focus);
    // The tracker does not tell that the window with the focus closed.
    watchFor(engine()->windowRegistry(), &WindowRegistry::windowDisappeared, Focus);
    // The tracker tells only of another title or app.
    watch(engine()->windowRegistry(), &WindowRegistry::metadataChanged,
          [this](const QString&, const WindowMetadata& before, const WindowMetadata& now) {
              const auto shown = [](const WindowMetadata& window) {
                  return std::tie(window.desktopFile, window.virtualDesktop, window.virtualDesktops, window.isSticky,
                                  window.activity, window.activities);
              };
              if (shown(before) != shown(now)) {
                  m_stale |= Windows;
                  startTimer();
              }
          });
    watch(engine()->controlService(), &PhosphorEngineRuntime::ControlService::shortcutsChanged, [this] {
        Q_EMIT shortcutsChanged({});
    });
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
    status.revision = m_revision;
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
    // It has the revision of the windows, and the focus.
    refresh(Status | Windows | Focus);
    return currentStatus().toJson();
}

QJsonArray PlacementTarget::windows(const QJsonObject& filter)
{
    const bool reduced = isReduced();
    refresh(Windows);
    const QString argument = QStringLiteral("filter");
    const QLatin1StringView screenKey("screen");
    const QLatin1StringView desktopKey("desktop");
    for (auto it = filter.begin(); it != filter.end(); ++it) {
        if (it.key() != screenKey && it.key() != desktopKey) {
            failArgument(argument, QStringLiteral("no member '%1'").arg(it.key()), -1, it.key());
            return {};
        }
    }
    const QJsonValue screenValue = filter.value(screenKey);
    const QJsonValue desktopValue = filter.value(desktopKey);
    QStringList screens{QString()};
    if (!screenValue.isUndefined()) {
        const QString id = screenValue.toString().isEmpty() ? engine()->focusedScreenId() : screenValue.toString();
        if (!screenValue.isString() || !engine()->screenManager()->effectiveScreenIds().contains(id)) {
            failArgument(argument, QStringLiteral("'screen' is not the ID of a screen"), -1, QString(screenKey));
            return {};
        }
        screens = {id};
    }
    const int desktop = desktopValue.toInt(-1);
    if (!desktopValue.isUndefined() && desktop < 0) {
        failArgument(argument, QStringLiteral("'desktop' is not a number from 0"), -1, QString(desktopKey));
        return {};
    }
    const bool isCurrent = desktop == 0;
    if (isCurrent && screenValue.isUndefined()) {
        // Each screen can show another desktop.
        screens = engine()->screenManager()->effectiveScreenIds();
    }
    QJsonArray result;
    for (const QString& screen : std::as_const(screens)) {
        const int number = isCurrent ? currentDesktop(*engine(), screen) : std::max(desktop, 0);
        const QList<WindowInfo> windows = readWindows(*engine(), screen, number);
        for (WindowInfo window : windows) {
            if (reduced) {
                window.title.clear();
            }
            result.append(window.toJson());
        }
    }
    return result;
}

QJsonObject PlacementTarget::window(const QString& windowId)
{
    using PhosphorIdentity::WindowId::extractInstanceId;
    const bool reduced = isReduced();
    const bool isActive = windowId == QLatin1StringView("active");
    refresh(isActive ? Windows | Focus : Parts(Windows));
    const QString id = isActive ? engine()->windowTracker()->lastActiveWindowId() : windowId;
    if (!id.isEmpty()) {
        const QList<WindowInfo> windows = readWindows(*engine());
        for (WindowInfo window : windows) {
            // The part with the name of the app can change while the window is open.
            if (window.windowId == id || extractInstanceId(window.windowId) == extractInstanceId(id)) {
                if (reduced) {
                    window.title.clear();
                }
                return window.toJson();
            }
        }
    }
    return fail(PhosphorIpc::ErrorCode::NoWindow, QStringLiteral("no window '%1'").arg(windowId));
}

QJsonArray PlacementTarget::zones(const QString& screen)
{
    refresh(Windows);
    const std::optional<QString> id = screenArgument(screen);
    return id ? listToJson(readZones(*engine(), *id)) : QJsonArray();
}

QJsonArray PlacementTarget::tiles(const QString& screen)
{
    refresh(Tiles);
    const std::optional<QString> id = screenArgument(screen);
    return id ? listToJson(readTiles(*engine(), *id)) : QJsonArray();
}

QJsonArray PlacementTarget::shortcuts()
{
    return listToJson(readShortcuts(*engine()));
}

void PlacementTarget::setLocked(bool locked)
{
    if (m_isLocked != locked) {
        m_isLocked = locked;
        if (locked) {
            // The clients read the titles again after the unlock.
            for (WindowInfo& window : m_windows) {
                window.title.clear();
            }
        }
        m_stale |= Status | Windows;
        startTimer();
    }
}

void PlacementTarget::refresh()
{
    refresh(m_stale);
}

void PlacementTarget::refreshAwaited()
{
    const auto awaited = [this](Part part, QLatin1StringView event) {
        return m_stale.testFlag(part) && hasSubscribers(event) ? Parts(part) : Parts();
    };
    refresh(awaited(Status, Event::StatusChanged) | awaited(Windows, Event::WindowsChanged)
            | awaited(Focus, Event::FocusChanged) | awaited(Tiles, Event::TilesChanged));
}

void PlacementTarget::refresh(Parts parts)
{
    if (!engine()) {
        return;
    }
    // Before the reads, because a receiver of an event can call a query.
    m_stale &= ~parts;
    if (parts & Status) {
        refreshStatus();
    }
    if (parts & Windows) {
        refreshWindows();
    }
    if (parts & Focus) {
        refreshFocus();
    }
    if (parts & Tiles) {
        refreshTiles();
    }
}

void PlacementTarget::refreshStatus()
{
    logRead("status");
    const PlacementStatus now = currentStatus();
    // They change too often for an event with the whole status.
    m_known.focusedWindow = now.focusedWindow;
    m_known.revision = now.revision;
    if (now != m_known) {
        m_known = now;
        Q_EMIT statusChanged(now.toJson());
    }
}

void PlacementTarget::refreshWindows()
{
    if (!engine()) {
        return;
    }
    logRead("windows");
    const QList<WindowInfo> windows = readWindows(*engine());
    QHash<QString, WindowInfo> now;
    now.reserve(windows.size());
    QJsonArray changedWindows;
    for (WindowInfo window : windows) {
        const WindowInfo known = knownForm(window, m_isLocked);
        if (m_windows.value(window.windowId) != known) {
            window.title = known.title;
            changedWindows.append(window.toJson());
        }
        now.insert(window.windowId, known);
    }
    QStringList removed;
    for (auto it = m_windows.cbegin(); it != m_windows.cend(); ++it) {
        if (!now.contains(it.key())) {
            removed.append(it.key());
        }
    }
    removed.sort();
    m_windows = now;
    if (!changedWindows.isEmpty() || !removed.isEmpty()) {
        Q_EMIT windowsChanged({{QStringLiteral("revision"), ++m_revision},
                               {QStringLiteral("changed"), changedWindows},
                               {QStringLiteral("removed"), QJsonArray::fromStringList(removed)}});
    }
}

void PlacementTarget::refreshFocus()
{
    if (!engine()) {
        return;
    }
    logRead("focus");
    const QString window = engine()->windowTracker()->lastActiveWindowId();
    if (m_focusedWindow != window) {
        m_focusedWindow = window;
        Q_EMIT focusChanged(
            {{QStringLiteral("screen"), engine()->focusedScreenId()}, {QStringLiteral("windowId"), window}});
    }
}

void PlacementTarget::refreshTiles()
{
    if (!engine()) {
        return;
    }
    logRead("tiles");
    const QHash<QString, QList<TileInfo>> before = std::exchange(m_tiles, {});
    QStringList changedScreens;
    const QStringList managed = engine()->tilingService()->managedScreens();
    for (const QString& screen : managed) {
        const QList<TileInfo> tiles = readTiles(*engine(), screen);
        if (before.value(screen) != tiles) {
            changedScreens.append(screen);
        }
        m_tiles.insert(screen, tiles);
    }
    for (auto it = before.cbegin(); it != before.cend(); ++it) {
        if (!managed.contains(it.key()) && !it.value().isEmpty()) {
            changedScreens.append(it.key());
        }
    }
    for (const QString& screen : std::as_const(changedScreens)) {
        Q_EMIT tilesChanged({{QStringLiteral("screen"), screen}});
    }
}

QList<PhosphorIpc::IpcFunctionInfo> PlacementTarget::functionInfo()
{
    using namespace PhosphorIpc;
    const auto field = [](const char* name, const char* description) {
        return IpcResultField{.name = QString::fromLatin1(name), .description = QString::fromLatin1(description)};
    };
    const QList<IpcResultField> windowFields{
        field("windowId", "The ID for each argument `windowId`."),
        field("appId", "The ID of the app."),
        field("desktopFile", "The name of the desktop file of the app."),
        field("title", "Empty while the session is locked."),
        field("screen", "The ID of its screen."),
        field("desktop", "The number of its desktop, from 1. 0 is every desktop."),
        field("desktops", "Only for a window on some of the desktops: all of their numbers."),
        field("state", "`snapped`, `tiled`, `floating`, or `free` for a window in no zone."),
        field("zones", "The IDs of its zones."),
        field("geometry", "x, y, width and height, as the compositor reported them last."),
        field("floating", "Whether it floats."),
        field("urgent", "Whether it asks for attention."),
    };
    const QList<IpcArgumentInfo> screenArguments{
        {.name = QStringLiteral("screen"),
         .description = QStringLiteral("The ID. Empty is the screen with the focus.")}};
    return {
        {.name = QStringLiteral("status"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The state of the placement engine and of its host."),
         .result = {.description = QStringLiteral("The state."),
                    .fields = {field("running", "True."), field("locked", "The session is locked."),
                               field("api", "`major` and `minor` of this interface."),
                               field("host", "`name` and `version` of the program, for a report."),
                               field("inProcess", "The host is the compositor."),
                               field("capabilities", "The optional parts that the host has."),
                               field("revision", "The one of the last event `windowsChanged`."),
                               field("tilingEnabled", "A screen tiles or scrolls now."),
                               field("managedScreens", "The IDs of the screens that tile or scroll."),
                               field("scrollingEnabled", "The setting for scrolling is on."),
                               field("scrollingScreens", "The IDs of the screens that scroll."),
                               field("screens", "The IDs of the screens, with the parts of a split monitor."),
                               field("focusedWindow", "The ID of the window with the focus.")}}},
        {.name = QStringLiteral("windows"),
         .lockClass = IpcLockClass::Reduced,
         .description =
             QStringLiteral("The windows that the engine places, and the free ones on a desktop with zones."),
         .arguments = {{.name = QStringLiteral("filter"),
                        .description = QStringLiteral(
                            "`screen` is an ID, and empty for the screen with the focus. `desktop` is a number, and 0 "
                            "for the one that the screen shows. Without a member, the list has every one.")}},
         .result = {.description = QStringLiteral("One entry for each window."), .fields = windowFields},
         .errors = {{QString::fromLatin1(ErrorCode::InvalidArg),
                     QStringLiteral("The filter is wrong. The detail names the member.")}}},
        {.name = QStringLiteral("window"),
         .lockClass = IpcLockClass::Reduced,
         .description = QStringLiteral("One window."),
         .arguments = {{.name = QStringLiteral("windowId"),
                        .description = QStringLiteral("The ID, or `active` for the window with the focus.")}},
         .result = {.description = QStringLiteral("The window."), .fields = windowFields},
         .errors = {{QString::fromLatin1(ErrorCode::NoWindow), QStringLiteral("windows() has no such window.")}}},
        {.name = QStringLiteral("zones"),
         .lockClass = IpcLockClass::Allowed,
         .description =
             QStringLiteral("The zones of a screen on the desktop that it shows. New gaps or a new free area send no "
                            "event."),
         .arguments = screenArguments,
         .result = {.description = QStringLiteral("One entry for each zone. Empty on a screen without zones."),
                    .fields = {field("id", "The ID of the zone."), field("number", "From 1."),
                               field("geometry", "x, y, width and height, without the gaps."),
                               field("windows", "The IDs of its windows.")}},
         .errors = {noScreenInfo()}},
        {.name = QStringLiteral("tiles"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The windows of a screen that tiles or scrolls, where the engine puts them."),
         .arguments = screenArguments,
         .result = {.description = QStringLiteral("One entry for each window. Empty on a screen with zones."),
                    .fields = {field("windowId", "The ID of the window."),
                               field("geometry", "x, y, width and height. All 0 for a floating window."),
                               field("floating", "Whether it floats."),
                               field("monocle", "Whether it is one of several that fill the screen."),
                               field("maximized", "Whether it goes to the edges of the screen."),
                               field("focused", "Whether it has the focus of this screen.")}},
         .errors = {noScreenInfo()}},
        {.name = QStringLiteral("shortcuts"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The actions that a key can start, in the order for the user."),
         .result = {.description = QStringLiteral("One entry for each action."),
                    .fields = {field("id", "The ID of the action."), field("group", "The name of its group."),
                               field("label", "Its name."), field("description", "What it does."),
                               field("templateDescription", "What it does on a screen with a scrolling template."),
                               field(
                                   "mode",
                                   "Where it works: `all`, `snapping`, `tiling`, `scrolling`, `layouts` or `managed`."),
                               field("sequences", "Each key sequence that starts it. Empty without one.")}}},
    };
}

QList<PhosphorIpc::IpcEventInfo> PlacementTarget::eventInfo()
{
    return {
        {.name = QString(Event::StatusChanged),
         .description =
             QStringLiteral("The status changed. A change of only `focusedWindow` or `revision` sends no event."),
         .arguments = {{.name = QStringLiteral("status"), .description = QStringLiteral("The result of status().")}},
         .query = QStringLiteral("status")},
        {.name = QString(Event::WindowsChanged),
         .description = QStringLiteral("Windows came, went or changed. A change of only the geometry sends no event."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral(
                            "`revision` grows by one with each event. `changed` has the windows, as windows() gives "
                            "them, and `removed` has IDs. A title comes only while the session is not locked.")}},
         .query = QStringLiteral("windows")},
        {.name = QString(Event::FocusChanged),
         .description = QStringLiteral("Another window has the focus."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`windowId` is the window, and `screen` is its screen.")}},
         .query = QStringLiteral("status")},
        {.name = QString(Event::TilesChanged),
         .description = QStringLiteral("The answer of tiles() is another one for a screen."),
         .arguments = {{.name = QStringLiteral("change"),
                        .description = QStringLiteral("`screen` is the ID of the screen.")}},
         .query = QStringLiteral("tiles")},
        {.name = QString(Event::ShortcutsChanged),
         .description = QStringLiteral("The answer of shortcuts() is another one."),
         .arguments = {{.name = QStringLiteral("change"), .description = QStringLiteral("An empty object.")}},
         .query = QStringLiteral("shortcuts")},
    };
}

} // namespace PhosphorPlacementIpc
