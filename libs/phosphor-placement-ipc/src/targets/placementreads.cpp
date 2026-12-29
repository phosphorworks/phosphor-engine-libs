// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "placementreads.h"

#include <PhosphorPlacementIpc/Names.h>

#include <PhosphorEngine/PlacementEngineBase.h>
#include <PhosphorEngine/PlacementModeRegistry.h>
#include <PhosphorEngine/WindowRegistry.h>
#include <PhosphorEngineRuntime/ControlService.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/GeometryUtils.h>
#include <PhosphorEngineRuntime/ScreenModeRouter.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/TilingService.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorIdentity/WindowId.h>
#include <PhosphorLayoutApi/ModeId.h>
#include <PhosphorScreens/Manager.h>
#include <PhosphorWorkspaces/VirtualDesktopManager.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include <algorithm>
#include <optional>

namespace PhosphorPlacementIpc {

using PhosphorEngineRuntime::EngineRuntime;
using PhosphorEngineRuntime::WindowTracker;
using PhosphorZones::AssignmentEntry;

QString modeName(AssignmentEntry::Mode mode)
{
    switch (mode) {
    case AssignmentEntry::Autotile:
        return QString(Mode::Tiling);
    case AssignmentEntry::Scrolling:
        return QString(Mode::Scrolling);
    case AssignmentEntry::Snapping:
        break;
    }
    return QString(Mode::Snapping);
}

namespace {

QJsonArray parseArray(const QString& json)
{
    return QJsonDocument::fromJson(json.toUtf8()).array();
}

QStringList textList(const QJsonValue& value)
{
    QStringList list;
    const QJsonArray array = value.toArray();
    list.reserve(array.size());
    for (const QJsonValue& entry : array) {
        list.append(entry.toString());
    }
    return list;
}

QString stateName(const WindowTracker::OpenWindow& window)
{
    if (window.isWaiting) {
        return QString(WindowState::Waiting);
    }
    if (window.free) {
        return QString(WindowState::Free);
    }
    if (window.state.isFloating) {
        return QString(WindowState::Floating);
    }
    return QString(window.state.zoneId.isEmpty() ? WindowState::Tiled : WindowState::Snapped);
}

} // namespace

QList<WindowInfo> readWindows(const EngineRuntime& engine, const QString& screen, int desktop)
{
    WindowTracker* const tracker = engine.windowTracker();
    const QList<WindowTracker::OpenWindow> windows = tracker->openWindows(screen, desktop);
    const QStringList urgent = tracker->getUrgentWindows();
    QList<WindowInfo> result;
    result.reserve(windows.size());
    for (const WindowTracker::OpenWindow& window : windows) {
        const QString& id = window.state.windowId;
        WindowInfo info{.windowId = id,
                        .appId = {},
                        .desktopFile = {},
                        .title = {},
                        .screen = window.state.screenId,
                        .desktop = 0,
                        .desktops = {},
                        .state = stateName(window),
                        .zones = window.state.zoneIds,
                        .geometry = tracker->frameGeometry(id),
                        .floating = window.state.isFloating,
                        .urgent = urgent.contains(id)};
        if (const auto metadata =
                engine.windowRegistry()->metadata(PhosphorIdentity::WindowId::extractInstanceId(id))) {
            info.appId = metadata->appId;
            info.desktopFile = metadata->desktopFile;
            info.title = metadata->title;
            if (!window.state.isSticky && !metadata->isSticky.value_or(false)) {
                info.desktop = metadata->virtualDesktop;
                if (info.desktop > 0 && metadata->virtualDesktops.size() > 1) {
                    info.desktops = metadata->virtualDesktops;
                }
            }
        }
        result.append(info);
    }
    std::sort(result.begin(), result.end(), [](const WindowInfo& a, const WindowInfo& b) {
        return a.windowId < b.windowId;
    });
    return result;
}

int currentDesktop(const EngineRuntime& engine, const QString& screen)
{
    const PhosphorWorkspaces::VirtualDesktopManager* const manager = engine.virtualDesktopManager();
    return manager ? std::max(1, manager->currentDesktopForScreen(screen)) : 1;
}

PhosphorZones::Layout* shownLayout(const EngineRuntime& engine, const QString& screen)
{
    PhosphorZones::LayoutRegistry* const layouts = engine.layoutManager();
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    const int desktop = currentDesktop(engine, screen);
    const QString activity = layouts->currentActivity();
    if (!router || router->modeIdFor(screen) != PhosphorLayout::ModeId::Snapping
        || layouts->isContextActiveLayoutSuppressed(screen, desktop, activity)) {
        return nullptr;
    }
    return layouts->layoutForScreen(screen, desktop, activity);
}

QList<ZoneInfo> readZones(const EngineRuntime& engine, const QString& screen)
{
    QList<ZoneInfo> result;
    PhosphorZones::Layout* const layout = shownLayout(engine, screen);
    if (!layout) {
        return result;
    }
    PhosphorZones::LayoutRegistry* const layouts = engine.layoutManager();
    const QList<WindowInfo> windows = readWindows(engine, screen, currentDesktop(engine, screen));
    const auto zones = layout->zones();
    result.reserve(zones.size());
    for (PhosphorZones::Zone* const zone : zones) {
        ZoneInfo info{.id = zone->id().toString(),
                      .number = zone->zoneNumber(),
                      .geometry = PhosphorEngineRuntime::GeometryUtils::getZoneGeometryForScreen(
                          engine.screenManager(), zone, nullptr, screen, layout, engine.settings(), layouts),
                      .windows = {}};
        for (const WindowInfo& window : windows) {
            if (window.zones.contains(info.id)) {
                info.windows.append(window.windowId);
            }
        }
        result.append(info);
    }
    return result;
}

QList<TileInfo> readTiles(const EngineRuntime& engine, const QString& screen)
{
    PhosphorEngineRuntime::TilingService* const service = engine.tilingService();
    const QString focused = service->managedFocusedWindow(screen);
    const QJsonArray tiles = parseArray(service->currentTilesJson(screen));
    QList<TileInfo> result;
    result.reserve(tiles.size());
    for (const QJsonValue& value : tiles) {
        const QJsonObject tile = value.toObject();
        const QString id = tile.value(QLatin1StringView("windowId")).toString();
        result.append(TileInfo{.windowId = id,
                               .geometry = QRect(tile.value(QLatin1StringView("x")).toInt(),
                                                 tile.value(QLatin1StringView("y")).toInt(),
                                                 tile.value(QLatin1StringView("width")).toInt(),
                                                 tile.value(QLatin1StringView("height")).toInt()),
                               .floating = tile.value(QLatin1StringView("floating")).toBool(),
                               .monocle = tile.value(QLatin1StringView("monocle")).toBool(),
                               .maximized = tile.value(QLatin1StringView("maximizedToEdges")).toBool(),
                               .focused = !id.isEmpty() && id == focused});
    }
    return result;
}

QList<ShortcutInfo> readShortcuts(const EngineRuntime& engine)
{
    // The catalog is sorted.
    const QJsonArray rows = parseArray(engine.controlService()->getShortcutsJson());
    QList<ShortcutInfo> result;
    result.reserve(rows.size());
    for (const QJsonValue& value : rows) {
        const QJsonObject row = value.toObject();
        const auto text = [&row](QLatin1StringView key) {
            return row.value(key).toString();
        };
        const QString mode = text(QLatin1StringView("mode"));
        result.append(ShortcutInfo{.id = text(QLatin1StringView("id")),
                                   .group = text(QLatin1StringView("category")),
                                   .label = text(QLatin1StringView("label")),
                                   .description = text(QLatin1StringView("description")),
                                   .templateDescription = text(QLatin1StringView("templatesDescription")),
                                   .mode = mode == QLatin1StringView("autotile") ? QString(Mode::Tiling) : mode,
                                   .sequences = textList(row.value(QLatin1StringView("triggers")))});
    }
    return result;
}

QString layoutSupportWireName(PhosphorEngine::LayoutSupport support)
{
    switch (support) {
    case PhosphorEngine::LayoutSupport::None:
        return QStringLiteral("none");
    case PhosphorEngine::LayoutSupport::Placement:
        return QStringLiteral("placement");
    case PhosphorEngine::LayoutSupport::Templates:
        return QStringLiteral("templates");
    }
    return QStringLiteral("none");
}

QString dragModelWireName(PhosphorEngine::PlacementModeDragModel model)
{
    switch (model) {
    case PhosphorEngine::PlacementModeDragModel::ZoneOverlay:
        return QStringLiteral("zoneOverlay");
    case PhosphorEngine::PlacementModeDragModel::EngineBypass:
        return QStringLiteral("engineBypass");
    case PhosphorEngine::PlacementModeDragModel::DragInsert:
        return QStringLiteral("dragInsert");
    case PhosphorEngine::PlacementModeDragModel::Passthrough:
        return QStringLiteral("passthrough");
    }
    return QStringLiteral("passthrough");
}

QMap<QString, QString> readActiveModesByScreen(const EngineRuntime& engine)
{
    QMap<QString, QString> result;
    const PhosphorScreens::ScreenManager* const screens = engine.screenManager();
    const PhosphorEngineRuntime::ScreenModeRouter* const router = engine.screenModeRouter();
    if (!screens) {
        return result;
    }
    for (const QString& screenId : screens->effectiveScreenIds()) {
        const QString modeId = router ? router->modeIdFor(screenId) : QString();
        result.insert(screenId, modeId);
    }
    return result;
}

QHash<QString, QStringList> groupScreensByActiveMode(const QMap<QString, QString>& activeByScreen)
{
    QHash<QString, QStringList> grouped;
    for (auto it = activeByScreen.cbegin(); it != activeByScreen.cend(); ++it) {
        if (!it.value().isEmpty()) {
            grouped[it.value()].append(it.key());
        }
    }
    return grouped;
}

QList<ModeOverviewActionInfo> readOverviewActions(const QList<PhosphorEngine::PlacementModeOverviewAction>& actions)
{
    QList<ModeOverviewActionInfo> result;
    result.reserve(actions.size());
    for (const PhosphorEngine::PlacementModeOverviewAction& action : actions) {
        result.append(ModeOverviewActionInfo{.id = action.id, .icon = action.icon, .label = action.label});
    }
    return result;
}

QList<ModeSummaryInfo> readModeSummaries(const EngineRuntime& engine)
{
    QList<ModeSummaryInfo> result;
    const PhosphorEngine::PlacementModeRegistry* const registry = engine.modeRegistry();
    if (!registry) {
        return result;
    }
    const QHash<QString, QStringList> screensByMode = groupScreensByActiveMode(readActiveModesByScreen(engine));
    const QList<PhosphorEngine::PlacementModeDescriptor> descriptors = registry->descriptors();
    result.reserve(descriptors.size());
    for (const PhosphorEngine::PlacementModeDescriptor& desc : descriptors) {
        result.append(ModeSummaryInfo{
            .id = desc.id,
            .name = desc.name,
            .icon = desc.icon,
            .enabled = engine.modeEnabledById(desc.id),
            .activeScreens = screensByMode.value(desc.id),
            .layoutSupport = layoutSupportWireName(desc.layoutSupport),
            .dragModel = dragModelWireName(desc.dragModel),
            .shortcutScope = desc.shortcutScope,
            .overviewActions = readOverviewActions(desc.overviewActions),
        });
    }
    return result;
}

} // namespace PhosphorPlacementIpc
