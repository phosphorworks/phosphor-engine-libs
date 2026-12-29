// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementtarget.h"

#include "placementreads.h"
#include "placementwrites.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/WindowMetadata.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/DragResolver.h>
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

#include <QHash>
#include <QJsonDocument>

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

/// The answer about a window. A @p reduced one leaves out the title.
QJsonObject answerOf(const WindowInfo& window, bool reduced)
{
    QJsonObject object = window.toJson();
    if (reduced) {
        object.remove(QLatin1StringView("title"));
    }
    return object;
}

const QStringList& focusDirections()
{
    static const QStringList directions{QStringLiteral("left"), QStringLiteral("right"), QStringLiteral("up"),
                                        QStringLiteral("down"), QStringLiteral("next"),  QStringLiteral("previous")};
    return directions;
}

/// The name of a client for the owner of a drop proxy. No bus name has this form.
QString ownerName(quint64 connection)
{
    return connection == 0 ? QString() : QStringLiteral("ipc:%1").arg(connection);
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
    if (ScrollingService* const scrolling = engine()->scrollingService()) {
        watchFor(scrolling, &ScrollingService::scrollingScreensChanged, AllParts);
    }
    // A window is free only on a desktop with zones. Which desktops have them
    // depends on the assignments, the rules and the settings.
    watchFor(engine()->settings(), &Settings::settingsChanged, Status | Windows);
    watchFor(engine()->ruleService(), &PhosphorEngineRuntime::RuleService::rulesChanged, Status | Windows);
    watchFor(engine()->layoutManager(), &PhosphorZones::LayoutRegistry::layoutAssigned, Status | Windows);
    if (PhosphorEngineRuntime::LayoutService* const layouts = engine()->layoutService()) {
        watchFor(layouts, &PhosphorEngineRuntime::LayoutService::screenStatesChanged, Status);
        watchFor(layouts, &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied, Status);
    }
    if (PhosphorEngine::PlacementModeRegistry* const registry = engine()->modeRegistry()) {
        watchFor(registry, &PhosphorEngine::PlacementModeRegistry::registryChanged, Status);
        watchFor(registry, &PhosphorEngine::PlacementModeRegistry::engineInstantiated, Status);
        watchFor(registry, &PhosphorEngine::PlacementModeRegistry::engineDestroyed, Status);
    }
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
        watchFor(desktops, &PhosphorWorkspaces::VirtualDesktopManager::currentDesktopChanged, Status);
        watchFor(desktops, &PhosphorWorkspaces::VirtualDesktopManager::screenDesktopChanged, Status);
        watchFor(desktops, &PhosphorWorkspaces::VirtualDesktopManager::screenDesktopSeeded, Status);
    }

    WindowTracker* const tracker = engine()->windowTracker();
    watchFor(tracker, &WindowTracker::windowStateChanged, Windows | Tiles);
    watchFor(tracker, &WindowTracker::windowFloatingChanged, Windows | Tiles);
    watchFor(tracker, &WindowTracker::windowZoneChanged, Windows | Tiles);
    watchFor(tracker, &WindowTracker::windowMetadataChanged, Windows);
    watchFor(tracker, &WindowTracker::windowUrgencyChanged, Windows);
    watchFor(tracker, &WindowTracker::waitingWindowsChanged, Windows);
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
    if (!status.inProcess) {
        status.capabilities.append(QString(Capability::Bridge));
    }
    status.capabilities.append(QString(Capability::VirtualScreens));
    if (engine()->layoutService()->hasHostApps()) {
        status.capabilities.append(QString(Capability::Editor));
    }
    if (m_options.supportReport) {
        status.capabilities.append(QString(Capability::SupportReport));
    }
    if (m_options.quit) {
        status.capabilities.append(QString(Capability::Quit));
    }
    status.revision = m_revision;
    status.tilingEnabled = engine()->tilingService()->enabled();
    status.managedScreens = engine()->tilingService()->managedScreens();
    status.scrollingEnabled = engine()->modeEnabled(PhosphorZones::AssignmentEntry::Scrolling);
    status.scrollingScreens =
        engine()->scrollingService() ? engine()->scrollingService()->scrollingScreens() : QStringList();
    status.screens = engine()->screenManager()->effectiveScreenIds();
    status.focusedWindow = engine()->windowTracker()->lastActiveWindowId();
    status.modes = readModeSummaries(*engine());
    status.activeModeByScreen = readActiveModesByScreen(*engine());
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
        for (const WindowInfo& window : windows) {
            result.append(answerOf(window, reduced));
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
        for (const WindowInfo& window : windows) {
            // The part with the name of the app can change while the window is open.
            if (window.windowId == id || extractInstanceId(window.windowId) == extractInstanceId(id)) {
                return answerOf(window, reduced);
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

template<typename Action>
QJsonObject PlacementTarget::withWindow(const QString& windowId, Action action)
{
    const Outcome<QString> id = findWindow(*engine(), windowId);
    if (!id) {
        return fail(id.error());
    }
    if (const Outcome<void> outcome = action(*id); !outcome) {
        return fail(outcome.error());
    }
    return {{QStringLiteral("windowId"), *id}};
}

template<typename Action>
QJsonObject PlacementTarget::withScreen(const QString& screen, Action action)
{
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    if (const Outcome<void> outcome = action(*engine(), *id); !outcome) {
        return fail(outcome.error());
    }
    return {{QStringLiteral("screen"), *id}};
}

QJsonObject PlacementTarget::activate(const QString& windowId)
{
    return withWindow(windowId, [this](const QString& id) {
        engine()->windowTracker()->activateWindow(id);
        return Outcome<void>();
    });
}

QJsonObject PlacementTarget::setFloating(const QString& windowId, bool floating)
{
    QJsonObject result = withWindow(windowId, [&](const QString& id) {
        return PhosphorPlacementIpc::setFloating(*engine(), id, floating);
    });
    if (!result.isEmpty()) {
        result.insert(QStringLiteral("floating"), floating);
    }
    return result;
}

QJsonObject PlacementTarget::toggleFloating(const QString& windowId)
{
    const Outcome<QString> id = findWindow(*engine(), windowId);
    return id ? setFloating(*id, !engine()->windowTracker()->isWindowFloating(*id)) : fail(id.error());
}

QJsonObject PlacementTarget::moveToZone(const QString& windowId, const QVariant& zone, const QString& screen)
{
    const QString name = zone.toString();
    if (name.isEmpty() || zone.typeId() == QMetaType::Bool) {
        return failArgument(QStringLiteral("zone"), QStringLiteral("not a number or an ID"));
    }
    if (!screen.isEmpty() && !screenArgument(screen)) {
        return {};
    }
    QJsonObject result = withWindow(windowId, [&](const QString& id) {
        return PhosphorPlacementIpc::moveToZone(*engine(), id, name, screen);
    });
    if (!result.isEmpty()) {
        const QString id = result.value(QLatin1StringView("windowId")).toString();
        result.insert(QStringLiteral("zones"),
                      QJsonArray::fromStringList(engine()->windowTracker()->getMultiZoneForWindow(id)));
    }
    return result;
}

QJsonObject PlacementTarget::moveToDesktop(const QString& windowId, int desktop)
{
    const PhosphorWorkspaces::VirtualDesktopManager* const desktops = engine()->virtualDesktopManager();
    if (desktop < 1 || desktop > (desktops ? std::max(1, desktops->desktopCount()) : 1)) {
        return fail({.code = QString(Error::NoDesktop), .message = QStringLiteral("no desktop %1").arg(desktop)});
    }
    return withWindow(windowId, [&](const QString& id) {
        engine()->windowTracker()->moveWindowToDesktop(id, desktop);
        return Outcome<void>();
    });
}

QJsonObject PlacementTarget::swap(const QString& windowId, const QString& otherWindowId)
{
    const Outcome<QString> other = findWindow(*engine(), otherWindowId);
    if (!other) {
        return fail(other.error());
    }
    if (findWindow(*engine(), windowId).value_or(QString()) == *other) {
        return failArgument(QStringLiteral("otherWindowId"), QStringLiteral("the same window"));
    }
    return withWindow(windowId, [&](const QString& id) {
        return swapWindows(*engine(), id, *other);
    });
}

QJsonObject PlacementTarget::restoreSize()
{
    return withWindow(QStringLiteral("active"), [this](const QString&) {
        return restoreFocusedSize(*engine());
    });
}

QJsonObject PlacementTarget::promote(const QString& windowId)
{
    return withWindow(windowId, [this](const QString& id) {
        return promoteWindow(*engine(), id);
    });
}

QJsonObject PlacementTarget::focusDirection(const QString& direction, const QString& screen)
{
    const QStringList& directions = focusDirections();
    if (!directions.contains(direction)) {
        return failArgument(QStringLiteral("direction"),
                            QStringLiteral("not one of %1").arg(directions.join(QStringLiteral(", "))));
    }
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    const Outcome<QString> window = focusInDirection(*engine(), direction, *id);
    return window ? QJsonObject{{QStringLiteral("windowId"), *window}} : fail(window.error());
}

QJsonObject PlacementTarget::resizeStep(const QString& windowId, const QStringList& edges, int dx, int dy)
{
    using PhosphorEngine::ResizeEdge;
    using PhosphorEngine::ResizeEdges;
    static const QHash<QString, ResizeEdge> names{{QStringLiteral("left"), ResizeEdge::Left},
                                                  {QStringLiteral("right"), ResizeEdge::Right},
                                                  {QStringLiteral("top"), ResizeEdge::Top},
                                                  {QStringLiteral("bottom"), ResizeEdge::Bottom}};
    ResizeEdges moved;
    for (int i = 0; i < edges.size(); ++i) {
        const ResizeEdge edge = names.value(edges.at(i), ResizeEdge::None);
        if (edge == ResizeEdge::None) {
            return failArgument(QStringLiteral("edges"), QStringLiteral("not left, right, top or bottom"), i);
        }
        moved |= edge;
    }
    const auto has = [moved](ResizeEdge a, ResizeEdge b) {
        return moved.testFlag(a) && moved.testFlag(b);
    };
    if (!moved || has(ResizeEdge::Left, ResizeEdge::Right) || has(ResizeEdge::Top, ResizeEdge::Bottom)) {
        return failArgument(QStringLiteral("edges"), QStringLiteral("one edge, or two that meet in a corner"));
    }
    return withWindow(windowId, [&](const QString& id) {
        return PhosphorPlacementIpc::resizeStep(*engine(), id, moved, {dx, dy});
    });
}

QJsonObject PlacementTarget::snapAll(const QString& screen)
{
    return withScreen(screen, &snapAllWindows);
}

QJsonObject PlacementTarget::resnap(const QString& screen)
{
    return withScreen(screen, &resnapWindows);
}

QJsonObject PlacementTarget::retile(const QString& screen)
{
    return withScreen(screen, &retileWindows);
}

QJsonObject PlacementTarget::toggleTiling(const QString& screen)
{
    const std::optional<QString> id = screenArgument(screen);
    if (!id) {
        return {};
    }
    const Outcome<ScreenMode> mode = PhosphorPlacementIpc::toggleTiling(*engine(), *id);
    return mode ? QJsonObject{{QStringLiteral("screen"), *id}, {QStringLiteral("mode"), modeName(*mode)}}
                : fail(mode.error());
}

QJsonObject PlacementTarget::setDropProxy(const QString& screen, const QJsonObject& proxy)
{
    using PhosphorEngineRuntime::DropProxyRegistration;
    const std::optional<QString> id = monitorArgument(screen);
    if (!id) {
        return {};
    }
    const QString json = QString::fromUtf8(QJsonDocument(proxy).toJson(QJsonDocument::Compact));
    switch (engine()->dragResolver()->registerDropProxy(*id, json, ownerName(connectionId()))) {
    case DropProxyRegistration::Registered:
        break;
    case DropProxyRegistration::RefusedOwner:
        return fail(PhosphorIpc::ErrorCode::AccessDenied,
                    QStringLiteral("another client has the drop proxy of '%1'").arg(*id));
    case DropProxyRegistration::Rejected:
        return failArgument(QStringLiteral("proxy"), QStringLiteral("not a drop proxy"));
    }
    m_proxyOwners.insert(connectionId());
    return {{QStringLiteral("screen"), *id}};
}

QJsonObject PlacementTarget::clearDropProxy(const QString& screen)
{
    PhosphorEngineRuntime::DragResolver* const drags = engine()->dragResolver();
    // The monitor of a proxy can go away first.
    const std::optional<QString> id =
        !screen.isEmpty() && drags->hasDropProxy(screen) ? std::optional(screen) : monitorArgument(screen);
    if (!id) {
        return {};
    }
    if (!drags->unregisterDropProxy(*id, ownerName(connectionId()))) {
        return fail(PhosphorIpc::ErrorCode::AccessDenied,
                    QStringLiteral("another client has the drop proxy of '%1'").arg(*id));
    }
    return {{QStringLiteral("screen"), *id}};
}

void PlacementTarget::connectionClosed(quint64 connection)
{
    if (m_proxyOwners.remove(connection) && connection != 0 && engine()) {
        engine()->dragResolver()->dropProxyOwnerGone(ownerName(connection));
    }
}

void PlacementTarget::releaseAll()
{
    const QSet<quint64> owners = m_proxyOwners;
    for (const quint64 connection : owners) {
        connectionClosed(connection);
    }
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
    const auto field = [](const char* name, const char* type, const char* description) {
        return IpcResultField{.name = QString::fromLatin1(name),
                              .description = QString::fromLatin1(description),
                              .type = QString::fromLatin1(type)};
    };
    const QList<IpcResultField> windowFields{
        field("windowId", "string", "The ID for each argument `windowId`."),
        field("appId", "string", "The ID of the app."),
        field("desktopFile", "string", "The name of the desktop file of the app."),
        {.name = QStringLiteral("title"),
         .description = QStringLiteral("The title. An event while the session is locked has an empty one."),
         .type = QStringLiteral("string"),
         .isPrivate = true},
        field("screen", "string", "The ID of its screen. With the state `waiting`, the ID of a monitor that is off."),
        field("desktop", "integer", "The number of its desktop, from 1. 0 is every desktop."),
        field("desktops", "array", "Only for a window on some of the desktops: all of their numbers."),
        field("state", "string",
              "`snapped`, `tiled`, `floating`, `free` for a window in no zone, or `waiting` on a monitor that is off."),
        field("zones", "array", "The IDs of its zones."),
        field("geometry", "object", "x, y, width and height, as the compositor reported them last."),
        field("floating", "boolean", "Whether it floats."),
        field("urgent", "boolean", "Whether it asks for attention."),
    };
    const QList<IpcArgumentInfo> screenArguments{
        {.name = QStringLiteral("screen"),
         .description = QStringLiteral("The ID. Empty is the screen with the focus.")}};
    const auto argument = [](const char* name, const char* description) {
        return IpcArgumentInfo{.name = QString::fromLatin1(name), .description = QString::fromLatin1(description)};
    };
    const IpcArgumentInfo window = argument("windowId", "The ID, or `active` for the window with the focus.");
    const IpcArgumentInfo monitor = argument("screen", "The ID of the monitor. Empty is the one with the focus.");
    const IpcArgumentInfo direction{.name = QStringLiteral("direction"),
                                    .description = QStringLiteral("Where the next window is."),
                                    .allowedValues = QJsonArray::fromStringList(focusDirections())};
    const IpcArgumentInfo edges{.name = QStringLiteral("edges"),
                                .description = QStringLiteral("One edge, or two that meet in a corner."),
                                .allowedValues = {QStringLiteral("left"), QStringLiteral("right"),
                                                  QStringLiteral("top"), QStringLiteral("bottom")}};
    const IpcArgumentInfo desktop{.name = QStringLiteral("desktop"),
                                  .description = QStringLiteral("The number of the desktop."),
                                  .minimum = 1};
    const auto pixels = [](const char* name, const char* description) {
        return IpcArgumentInfo{.name = QString::fromLatin1(name),
                               .description = QString::fromLatin1(description),
                               .unit = QStringLiteral("px")};
    };
    const IpcResultInfo windowResult{.description = QStringLiteral("The window."),
                                     .fields = {field("windowId", "string", "Its ID.")}};
    const IpcResultInfo floatingResult{
        .description = QStringLiteral("The window."),
        .fields = {field("windowId", "string", "Its ID."), field("floating", "boolean", "Its new state.")}};
    const IpcResultInfo screenResult{.description = QStringLiteral("The screen."),
                                     .fields = {field("screen", "string", "Its ID.")}};
    const IpcErrorInfo noWindow{QString::fromLatin1(ErrorCode::NoWindow), QStringLiteral("There is no such window.")};
    const IpcErrorInfo noMonitor{QString::fromLatin1(ErrorCode::NoScreen), QStringLiteral("There is no such monitor.")};
    const IpcErrorInfo notOwner{QString::fromLatin1(ErrorCode::AccessDenied),
                                QStringLiteral("Another client gave the one of this monitor.")};
    const IpcErrorInfo invalid{QString::fromLatin1(ErrorCode::InvalidArg),
                               QStringLiteral("An argument is wrong. The detail names it.")};
    const IpcErrorInfo off{QString(Error::WrongMode), QStringLiteral("The user turned the mode of the screen off.")};
    const IpcErrorInfo noZones{QString(Error::WrongMode),
                               QStringLiteral("The screen has no zones, or the user turned snapping off.")};
    const IpcErrorInfo noTiles{QString(Error::WrongMode),
                               QStringLiteral("The screen does not tile, or the user turned tiling off.")};
    const IpcErrorInfo refused{
        QString(Error::Refused),
        QStringLiteral("The engine did not do it. The detail has a `reason` where the engine gives one.")};
    const auto action = [](const char* name, const char* description, const QList<IpcArgumentInfo>& arguments,
                           const IpcResultInfo& result, const QList<IpcErrorInfo>& errors) {
        return IpcFunctionInfo{.name = QString::fromLatin1(name),
                               .lockClass = IpcLockClass::Refused,
                               .description = QString::fromLatin1(description),
                               .arguments = arguments,
                               .result = result,
                               .errors = errors};
    };
    return {
        {.name = QStringLiteral("status"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The state of the placement engine and of its host."),
         .result = {.description = QStringLiteral("The state."),
                    .fields = {field("running", "boolean", "True."),
                               field("locked", "boolean", "The session is locked."),
                               field("api", "object", "`major` and `minor` of this interface."),
                               field("host", "object", "`name` and `version` of the program, for a report."),
                               field("inProcess", "boolean", "The host is the compositor."),
                               field("capabilities", "array", "The optional parts that the host has."),
                               field("revision", "integer", "The one of the last event `windowsChanged`."),
                               field("tilingEnabled", "boolean", "A screen tiles or scrolls now."),
                               field("managedScreens", "array", "The IDs of the screens that tile or scroll."),
                               field("scrollingEnabled", "boolean", "The setting for scrolling is on."),
                               field("scrollingScreens", "array", "The IDs of the screens that scroll."),
                               field("screens", "array", "The IDs of the screens, with the parts of a split monitor."),
                               field("focusedWindow", "string", "The ID of the window with the focus."),
                               field("modes", "array", "Summaries of loaded placement modes in descriptor order."),
                               field("activeModeByScreen", "object",
                                     "Active placement mode ID keyed by effective screen ID.")}}},
        {.name = QStringLiteral("windows"),
         .lockClass = IpcLockClass::Reduced,
         .description =
             QStringLiteral("The windows that the engine places, the free ones on a desktop with zones, and the ones "
                            "that wait for a monitor that is off."),
         .arguments = {{.name = QStringLiteral("filter"),
                        .description = QStringLiteral(
                            "`screen` is an ID, and empty for the screen with the focus. `desktop` is a number, and 0 "
                            "for the one that the screen shows. Without a member, the list has every one.")}},
         .result = {.description = QStringLiteral("One entry for each window."), .fields = windowFields},
         .errors = {{QString::fromLatin1(ErrorCode::InvalidArg),
                     QStringLiteral("The filter is wrong. The detail names the member.")}}},
        {.name = QStringLiteral("window"),
         .lockClass = IpcLockClass::Reduced,
         .description = QStringLiteral(
             "One window. The event windowsChanged tells its changes, but not one of only the geometry. For "
             "`active`, the event focusChanged tells another window."),
         .arguments = {{.name = QStringLiteral("windowId"),
                        .description = QStringLiteral("The ID, or `active` for the window with the focus.")}},
         .result = {.description = QStringLiteral("The window."), .fields = windowFields},
         .errors = {{QString::fromLatin1(ErrorCode::NoWindow), QStringLiteral("windows() has no such window.")}}},
        {.name = QStringLiteral("zones"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral(
             "The zones of a screen on the desktop that it shows. The event windowsChanged tells other windows in "
             "them. Other zones bring the event assignments.changed, layouts.changed, desktops.changed or "
             "settings.changed. Another free area brings the event screens.changed, and other gaps bring the event "
             "settings.changed, layouts.changed or rules.changed. No event comes when the gaps of only one monitor "
             "change, because settings.changed has only the settings that settings.get gives. Ask again after such a "
             "change. No event tells that an empty `screen` is another one, because placement.focusChanged tells only "
             "another window."),
         .arguments = screenArguments,
         .result = {.description = QStringLiteral("One entry for each zone. Empty on a screen without zones."),
                    .fields = {field("id", "string", "The ID of the zone."), field("number", "integer", "From 1."),
                               field("geometry", "object", "x, y, width and height, without the gaps."),
                               field("windows", "array", "The IDs of its windows.")}},
         .errors = {noScreenInfo()}},
        {.name = QStringLiteral("tiles"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The windows of a screen that tiles or scrolls, where the engine puts them."),
         .arguments = screenArguments,
         .result = {.description = QStringLiteral("One entry for each window. Empty on a screen with zones."),
                    .fields = {field("windowId", "string", "The ID of the window."),
                               field("geometry", "object", "x, y, width and height. All 0 for a floating window."),
                               field("floating", "boolean", "Whether it floats."),
                               field("monocle", "boolean", "Whether it is one of several that fill the screen."),
                               field("maximized", "boolean", "Whether it goes to the edges of the screen."),
                               field("focused", "boolean", "Whether it has the focus of this screen.")}},
         .errors = {noScreenInfo()}},
        {.name = QStringLiteral("shortcuts"),
         .lockClass = IpcLockClass::Allowed,
         .description = QStringLiteral("The actions that a key can start, in the order for the user."),
         .result =
             {.description = QStringLiteral("One entry for each action."),
              .fields = {field("id", "string", "The ID of the action."),
                         field("group", "string", "The name of its group."), field("label", "string", "Its name."),
                         field("description", "string", "What it does."),
                         field("templateDescription", "string", "What it does on a screen with a scrolling template."),
                         field("mode", "string",
                               "Where it works: `all`, `snapping`, `tiling`, `scrolling`, `layouts` or `managed`."),
                         field("sequences", "array", "Each key sequence that starts it. Empty without one.")}}},
        action("activate", "Asks the compositor to give a window the focus.", {window}, windowResult, {noWindow}),
        action("setFloating", "Takes a window out of the layout, or puts it back.",
               {window, argument("floating", "True takes it out.")}, floatingResult, {noWindow, off, refused}),
        action("toggleFloating", "Takes a window out of the layout, or puts it back.", {window}, floatingResult,
               {noWindow, off, refused}),
        action("moveToZone", "Puts a window into a zone, in the layout for its desktop.",
               {window, argument("zone", "The number of the zone from 1, or its ID."),
                argument("screen", "The ID of the screen. Empty is the one of the window, or the one with the ID.")},
               {.description = QStringLiteral("The window."),
                .fields = {field("windowId", "string", "Its ID."), field("zones", "array", "The IDs of its zones.")}},
               {noWindow,
                noScreenInfo(),
                noZones,
                {QString(Error::NoZone), QStringLiteral("There is no such zone.")},
                invalid,
                refused}),
        action("moveToDesktop",
               "Asks the compositor to move a window. The event windowsChanged tells when it is there.",
               {window, desktop}, windowResult,
               {noWindow, {QString(Error::NoDesktop), QStringLiteral("There is no such desktop.")}}),
        action("swap", "Lets two windows change their places. Both snap, or both tile on one screen.",
               {window, argument("otherWindowId", "The ID of the other window, or `active`.")}, windowResult,
               {noWindow,
                {QString(Error::WrongMode), QStringLiteral("They have other modes, or the screen scrolls.")},
                invalid,
                refused}),
        action("restoreSize",
               "Takes the window with the focus out of its place, with its own size. A floating window that was tiled "
               "goes back.",
               {}, windowResult, {noWindow, off, refused}),
        action("promote", "Makes a window the first tile of its screen.", {window}, windowResult,
               {noWindow, noTiles, refused}),
        action(
            "focusDirection",
            "Gives the next window in a direction the focus. When the focus is on another screen, it goes to a "
            "window of this one.",
            {direction, screenArguments.first()},
            {.description = QStringLiteral("The window that gets the focus."),
             .fields = {field("windowId", "string", "Its ID.")}},
            {noScreenInfo(), off, invalid, {QString(Error::NoTarget), QStringLiteral("No window is there.")}, refused}),
        action("resizeStep", "Moves the edges of a window, and what is next to them.",
               {window, edges, pixels("dx", "The distance to the right."), pixels("dy", "The distance to the bottom.")},
               windowResult, {noWindow, off, invalid, refused}),
        action("snapAll", "Puts each window that is in no zone into an empty one.", screenArguments, screenResult,
               {noScreenInfo(), noZones, refused}),
        action("resnap", "Puts the windows in zones back to the size of their zones.", screenArguments, screenResult,
               {noScreenInfo(), noZones, refused}),
        action("retile", "Places the windows of a screen again.", screenArguments, screenResult,
               {noScreenInfo(),
                {QString(Error::WrongMode), QStringLiteral("The screen has zones, or the user turned its mode off.")},
                refused}),
        action(
            "toggleTiling",
            "Changes the mode of a screen between `snapping` and `tiling`. A screen that scrolls changes to "
            "`tiling`. A user setting decides whether it is saved. A desktop that is off comes on, and its mode is "
            "then always saved. With the `reason` `no_layout`, the assignment can have the mode `tiling`, but nothing "
            "tiles.",
            screenArguments,
            {.description = QStringLiteral("The new mode."),
             .fields = {field("screen", "string", "The ID of the screen."), field("mode", "string", "The mode.")}},
            {noScreenInfo(),
             refused,
             {QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
              QStringLiteral("The file was not written. No change was made. The `reason` is `not_saved`.")}}),
        action("setDropProxy",
               "Registers a picture of the windows on a monitor, which takes the windows that the user drops on it. It "
               "ends when the connection closes.",
               {monitor,
                argument("proxy",
                         "The place of the picture and of its cells. The keys are the ones of "
                         "PhosphorProtocol::Service::DropProxyKey.")},
               screenResult, {noMonitor, notOwner, invalid}),
        action("clearDropProxy", "Ends setDropProxy().", {monitor}, screenResult, {noMonitor, notOwner, invalid}),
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
