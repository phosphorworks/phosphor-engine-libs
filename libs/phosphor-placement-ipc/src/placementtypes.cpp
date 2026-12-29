// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <PhosphorIpc/IpcRouter.h>

#include <QJsonValue>

#include <utility>

namespace PhosphorPlacementIpc {

namespace {

constexpr QLatin1StringView kScreen("screen");
constexpr QLatin1StringView kOutput("output");
constexpr QLatin1StringView kIndex("index");
constexpr QLatin1StringView kName("name");
constexpr QLatin1StringView kRegion("region");
constexpr QLatin1StringView kGeometry("geometry");
constexpr QLatin1StringView kAvailableGeometry("availableGeometry");
constexpr QLatin1StringView kPrimary("primary");
constexpr QLatin1StringView kPixelSize("pixelSize");
constexpr QLatin1StringView kPixelSizeKnown("pixelSizeKnown");
constexpr QLatin1StringView kStripAxis("stripAxis");
constexpr QLatin1StringView kParts("parts");
constexpr QLatin1StringView kMonitor("monitor");
constexpr QLatin1StringView kNumber("number");
constexpr QLatin1StringView kId("id");
constexpr QLatin1StringView kIcon("icon");
constexpr QLatin1StringView kCurrent("current");
constexpr QLatin1StringView kAvailable("available");
constexpr QLatin1StringView kActivities("activities");
constexpr QLatin1StringView kRunning("running");
constexpr QLatin1StringView kLocked("locked");
constexpr QLatin1StringView kApi("api");
constexpr QLatin1StringView kMajor("major");
constexpr QLatin1StringView kMinor("minor");
constexpr QLatin1StringView kHost("host");
constexpr QLatin1StringView kVersion("version");
constexpr QLatin1StringView kInProcess("inProcess");
constexpr QLatin1StringView kCapabilities("capabilities");
constexpr QLatin1StringView kTilingEnabled("tilingEnabled");
constexpr QLatin1StringView kManagedScreens("managedScreens");
constexpr QLatin1StringView kScrollingEnabled("scrollingEnabled");
constexpr QLatin1StringView kScrollingScreens("scrollingScreens");
constexpr QLatin1StringView kScreens("screens");
constexpr QLatin1StringView kFocusedWindow("focusedWindow");
constexpr QLatin1StringView kModes("modes");
constexpr QLatin1StringView kActiveModeByScreen("activeModeByScreen");
constexpr QLatin1StringView kActiveScreens("activeScreens");
constexpr QLatin1StringView kLayoutSupport("layoutSupport");
constexpr QLatin1StringView kDragModel("dragModel");
constexpr QLatin1StringView kShortcutScope("shortcutScope");
constexpr QLatin1StringView kOverviewActions("overviewActions");
constexpr QLatin1StringView kRevision("revision");
constexpr QLatin1StringView kWindowId("windowId");
constexpr QLatin1StringView kAppId("appId");
constexpr QLatin1StringView kDesktopFile("desktopFile");
constexpr QLatin1StringView kTitle("title");
constexpr QLatin1StringView kDesktop("desktop");
constexpr QLatin1StringView kDesktops("desktops");
constexpr QLatin1StringView kState("state");
constexpr QLatin1StringView kZoneIds("zones");
constexpr QLatin1StringView kFloating("floating");
constexpr QLatin1StringView kUrgent("urgent");
constexpr QLatin1StringView kWindows("windows");
constexpr QLatin1StringView kMonocle("monocle");
constexpr QLatin1StringView kMaximized("maximized");
constexpr QLatin1StringView kFocused("focused");
constexpr QLatin1StringView kGroup("group");
constexpr QLatin1StringView kLabel("label");
constexpr QLatin1StringView kDescription("description");
constexpr QLatin1StringView kTemplateDescription("templateDescription");
constexpr QLatin1StringView kMode("mode");
constexpr QLatin1StringView kAssignedMode("assignedMode");
constexpr QLatin1StringView kSequences("sequences");
constexpr QLatin1StringView kActivity("activity");
constexpr QLatin1StringView kLayout("layout");
constexpr QLatin1StringView kTemplate("template");
constexpr QLatin1StringView kSource("source");
constexpr QLatin1StringView kEnabled("enabled");
constexpr QLatin1StringView kLayoutsAvailable("layoutsAvailable");
constexpr QLatin1StringView kLayoutId("layoutId");
constexpr QLatin1StringView kLayoutName("layoutName");
constexpr QLatin1StringView kSnappingLayoutId("snappingLayoutId");
constexpr QLatin1StringView kLayoutIdExplicit("layoutIdExplicit");
constexpr QLatin1StringView kAlgorithmId("algorithmId");
constexpr QLatin1StringView kAlgorithmName("algorithmName");
constexpr QLatin1StringView kAlgorithmIdExplicit("algorithmIdExplicit");
constexpr QLatin1StringView kScrollingTemplateId("scrollingTemplateId");
constexpr QLatin1StringView kScrollingTemplateName("scrollingTemplateName");
constexpr QLatin1StringView kScrollingTemplateExplicit("scrollingTemplateExplicit");
constexpr QLatin1StringView kActiveScrollingTemplateId("activeScrollingTemplateId");
constexpr QLatin1StringView kActiveAlgorithmId("activeAlgorithmId");
constexpr QLatin1StringView kTiledWindowCount("tiledWindowCount");
constexpr QLatin1StringView kX("x");
constexpr QLatin1StringView kY("y");
constexpr QLatin1StringView kWidth("width");
constexpr QLatin1StringView kHeight("height");

QRect pixelRect(const QJsonValue& value)
{
    // toInt() gives 0 for a number that is not whole.
    const QRectF rect = rectFromJson(value).value_or(QRectF());
    return {qRound(rect.x()), qRound(rect.y()), qRound(rect.width()), qRound(rect.height())};
}

QJsonObject sizeToJson(const QSize& size)
{
    return {{kWidth, size.width()}, {kHeight, size.height()}};
}

QSize pixelSizeFromJson(const QJsonValue& value)
{
    const QJsonObject object = value.toObject();
    const QJsonValue width = object.value(kWidth);
    const QJsonValue height = object.value(kHeight);
    if (!width.isDouble() || !height.isDouble()) {
        return {};
    }
    const int w = qRound(width.toDouble());
    const int h = qRound(height.toDouble());
    return (w > 0 && h > 0) ? QSize(w, h) : QSize();
}

QString stripAxisFromJson(const QJsonValue& value)
{
    if (!value.isString()) {
        return {};
    }
    const QString axis = value.toString();
    if (axis == StripAxis::Horizontal || axis == StripAxis::Vertical) {
        return axis;
    }
    return {};
}

QStringList stringList(const QJsonValue& value)
{
    QStringList list;
    const QJsonArray array = value.toArray();
    list.reserve(array.size());
    for (const QJsonValue& entry : array) {
        if (entry.isString()) {
            list.append(entry.toString());
        }
    }
    return list;
}

} // namespace

QString roleSocketPath()
{
    return PhosphorIpc::IpcRouter::displaySocketPathForApp(QString(SocketRole));
}

QJsonObject rectToJson(const QRect& rect)
{
    return {{kX, rect.x()}, {kY, rect.y()}, {kWidth, rect.width()}, {kHeight, rect.height()}};
}

QJsonObject rectToJson(const QRectF& rect)
{
    return {{kX, rect.x()}, {kY, rect.y()}, {kWidth, rect.width()}, {kHeight, rect.height()}};
}

std::optional<QRectF> rectFromJson(const QJsonValue& value)
{
    const QJsonObject object = value.toObject();
    const QJsonValue x = object.value(kX);
    const QJsonValue y = object.value(kY);
    const QJsonValue width = object.value(kWidth);
    const QJsonValue height = object.value(kHeight);
    if (!x.isDouble() || !y.isDouble() || !width.isDouble() || !height.isDouble()) {
        return std::nullopt;
    }
    return QRectF(x.toDouble(), y.toDouble(), width.toDouble(), height.toDouble());
}

QJsonObject ScreenPart::toJson() const
{
    QJsonObject object{{kScreen, screen},
                       {kIndex, index},
                       {kName, name},
                       {kRegion, rectToJson(region)},
                       {kGeometry, rectToJson(geometry)},
                       {kAvailableGeometry, rectToJson(availableGeometry)},
                       {kPrimary, primary}};
    if (!pixelSize.isEmpty()) {
        object.insert(kPixelSize, sizeToJson(pixelSize));
        object.insert(kPixelSizeKnown, pixelSizeKnown);
    }
    if (!stripAxis.isEmpty()) {
        object.insert(kStripAxis, stripAxis);
    }
    return object;
}

std::optional<ScreenPart> ScreenPart::fromJson(const QJsonObject& object)
{
    ScreenPart part;
    part.screen = object.value(kScreen).toString();
    if (part.screen.isEmpty()) {
        return std::nullopt;
    }
    part.index = object.value(kIndex).toInt();
    part.name = object.value(kName).toString();
    part.region = rectFromJson(object.value(kRegion)).value_or(QRectF());
    part.geometry = pixelRect(object.value(kGeometry));
    part.availableGeometry = pixelRect(object.value(kAvailableGeometry));
    part.primary = object.value(kPrimary).toBool();
    part.pixelSize = pixelSizeFromJson(object.value(kPixelSize));
    part.pixelSizeKnown = !part.pixelSize.isEmpty() && object.value(kPixelSizeKnown).toBool();
    part.stripAxis = stripAxisFromJson(object.value(kStripAxis));
    return part;
}

QJsonObject ScreenInfo::toJson() const
{
    QJsonObject object{{kScreen, screen},
                       {kOutput, output},
                       {kName, name},
                       {kGeometry, rectToJson(geometry)},
                       {kAvailableGeometry, rectToJson(availableGeometry)},
                       {kPrimary, primary}};
    if (!pixelSize.isEmpty()) {
        object.insert(kPixelSize, sizeToJson(pixelSize));
        object.insert(kPixelSizeKnown, pixelSizeKnown);
    }
    if (!stripAxis.isEmpty()) {
        object.insert(kStripAxis, stripAxis);
    }
    if (monitor.isEmpty()) {
        object.insert(kParts, listToJson(parts));
    } else {
        object.insert(kMonitor, monitor);
        object.insert(kIndex, index);
        object.insert(kRegion, rectToJson(region));
    }
    return object;
}

std::optional<ScreenInfo> ScreenInfo::fromJson(const QJsonObject& object)
{
    ScreenInfo info;
    info.screen = object.value(kScreen).toString();
    if (info.screen.isEmpty()) {
        return std::nullopt;
    }
    info.output = object.value(kOutput).toString();
    info.name = object.value(kName).toString();
    info.geometry = pixelRect(object.value(kGeometry));
    info.availableGeometry = pixelRect(object.value(kAvailableGeometry));
    info.primary = object.value(kPrimary).toBool();
    info.pixelSize = pixelSizeFromJson(object.value(kPixelSize));
    info.pixelSizeKnown = !info.pixelSize.isEmpty() && object.value(kPixelSizeKnown).toBool();
    info.stripAxis = stripAxisFromJson(object.value(kStripAxis));
    info.parts = listFromJson<ScreenPart>(object.value(kParts).toArray());
    info.monitor = object.value(kMonitor).toString();
    info.index = object.value(kIndex).toInt();
    info.region = rectFromJson(object.value(kRegion)).value_or(QRectF());
    return info;
}

QJsonObject DesktopInfo::toJson() const
{
    return {{kNumber, number}, {kId, id}, {kName, name}, {kCurrent, QJsonArray::fromStringList(current)}};
}

std::optional<DesktopInfo> DesktopInfo::fromJson(const QJsonObject& object)
{
    DesktopInfo info;
    info.number = object.value(kNumber).toInt();
    if (info.number < 1) {
        return std::nullopt;
    }
    info.id = object.value(kId).toString();
    info.name = object.value(kName).toString();
    info.current = stringList(object.value(kCurrent));
    return info;
}

QJsonObject ActivityList::toJson() const
{
    QJsonArray list;
    for (const ActivityInfo& activity : activities) {
        list.append(QJsonObject{{kId, activity.id}, {kName, activity.name}, {kIcon, activity.icon}});
    }
    return {{kAvailable, available}, {kCurrent, current}, {kActivities, list}};
}

std::optional<ActivityList> ActivityList::fromJson(const QJsonObject& object)
{
    if (!object.value(kAvailable).isBool()) {
        return std::nullopt;
    }
    ActivityList list;
    list.available = object.value(kAvailable).toBool();
    list.current = object.value(kCurrent).toString();
    const QJsonArray activities = object.value(kActivities).toArray();
    for (const QJsonValue& value : activities) {
        const QJsonObject activity = value.toObject();
        const QString id = activity.value(kId).toString();
        if (id.isEmpty()) {
            continue;
        }
        list.activities.append(
            ActivityInfo{.id = id, .name = activity.value(kName).toString(), .icon = activity.value(kIcon).toString()});
    }
    return list;
}

QJsonObject WindowInfo::toJson() const
{
    QJsonObject object{{kWindowId, windowId},
                       {kAppId, appId},
                       {kDesktopFile, desktopFile},
                       {kTitle, title},
                       {kScreen, screen},
                       {kDesktop, desktop},
                       {kState, state},
                       {kZoneIds, QJsonArray::fromStringList(zones)},
                       {kGeometry, rectToJson(geometry)},
                       {kFloating, floating},
                       {kUrgent, urgent}};
    if (!desktops.isEmpty()) {
        QJsonArray numbers;
        for (const int number : desktops) {
            numbers.append(number);
        }
        object.insert(kDesktops, numbers);
    }
    return object;
}

std::optional<WindowInfo> WindowInfo::fromJson(const QJsonObject& object)
{
    WindowInfo info;
    info.windowId = object.value(kWindowId).toString();
    if (info.windowId.isEmpty()) {
        return std::nullopt;
    }
    info.appId = object.value(kAppId).toString();
    info.desktopFile = object.value(kDesktopFile).toString();
    info.title = object.value(kTitle).toString();
    info.screen = object.value(kScreen).toString();
    info.desktop = object.value(kDesktop).toInt();
    const QJsonArray numbers = object.value(kDesktops).toArray();
    for (const QJsonValue& number : numbers) {
        if (number.toInt() > 0) {
            info.desktops.append(number.toInt());
        }
    }
    info.state = object.value(kState).toString();
    info.zones = stringList(object.value(kZoneIds));
    info.geometry = pixelRect(object.value(kGeometry));
    info.floating = object.value(kFloating).toBool();
    info.urgent = object.value(kUrgent).toBool();
    return info;
}

QJsonObject ZoneInfo::toJson() const
{
    return {{kId, id},
            {kNumber, number},
            {kGeometry, rectToJson(geometry)},
            {kWindows, QJsonArray::fromStringList(windows)}};
}

std::optional<ZoneInfo> ZoneInfo::fromJson(const QJsonObject& object)
{
    ZoneInfo info;
    info.id = object.value(kId).toString();
    if (info.id.isEmpty()) {
        return std::nullopt;
    }
    info.number = object.value(kNumber).toInt();
    info.geometry = pixelRect(object.value(kGeometry));
    info.windows = stringList(object.value(kWindows));
    return info;
}

QJsonObject TileInfo::toJson() const
{
    return {{kWindowId, windowId}, {kGeometry, rectToJson(geometry)}, {kFloating, floating},
            {kMonocle, monocle},   {kMaximized, maximized},           {kFocused, focused}};
}

std::optional<TileInfo> TileInfo::fromJson(const QJsonObject& object)
{
    TileInfo info;
    info.windowId = object.value(kWindowId).toString();
    if (info.windowId.isEmpty()) {
        return std::nullopt;
    }
    info.geometry = pixelRect(object.value(kGeometry));
    info.floating = object.value(kFloating).toBool();
    info.monocle = object.value(kMonocle).toBool();
    info.maximized = object.value(kMaximized).toBool();
    info.focused = object.value(kFocused).toBool();
    return info;
}

QJsonObject ShortcutInfo::toJson() const
{
    return {{kId, id},
            {kGroup, group},
            {kLabel, label},
            {kDescription, description},
            {kTemplateDescription, templateDescription},
            {kMode, mode},
            {kSequences, QJsonArray::fromStringList(sequences)}};
}

std::optional<ShortcutInfo> ShortcutInfo::fromJson(const QJsonObject& object)
{
    ShortcutInfo info;
    info.id = object.value(kId).toString();
    if (info.id.isEmpty()) {
        return std::nullopt;
    }
    info.group = object.value(kGroup).toString();
    info.label = object.value(kLabel).toString();
    info.description = object.value(kDescription).toString();
    info.templateDescription = object.value(kTemplateDescription).toString();
    info.mode = object.value(kMode).toString();
    info.sequences = stringList(object.value(kSequences));
    return info;
}

QJsonObject AssignmentInfo::toJson() const
{
    QJsonObject object{{kScreen, screen}, {kMode, mode}, {kSource, source}};
    if (desktop > 0) {
        object.insert(kDesktop, desktop);
    }
    const std::pair<QLatin1StringView, const QString&> texts[] = {{kActivity, activity},
                                                                  {kLayout, layout},
                                                                  {kTemplate, templateId}};
    for (const auto& [key, text] : texts) {
        if (!text.isEmpty()) {
            object.insert(key, text);
        }
    }
    if (enabled) {
        object.insert(kEnabled, *enabled);
    }
    return object;
}

std::optional<AssignmentInfo> AssignmentInfo::fromJson(const QJsonObject& object)
{
    AssignmentInfo info;
    info.screen = object.value(kScreen).toString();
    if (info.screen.isEmpty()) {
        return std::nullopt;
    }
    info.desktop = object.value(kDesktop).toInt();
    info.activity = object.value(kActivity).toString();
    info.mode = object.value(kMode).toString();
    info.layout = object.value(kLayout).toString();
    info.templateId = object.value(kTemplate).toString();
    info.source = object.value(kSource).toString();
    if (const QJsonValue enabled = object.value(kEnabled); enabled.isBool()) {
        info.enabled = enabled.toBool();
    }
    return info;
}

QJsonObject ScreenStateInfo::toJson() const
{
    QJsonObject object{{kScreen, screen},
                       {kDesktop, desktop},
                       {kActivity, activity},
                       {kMode, mode},
                       {kAssignedMode, assignedMode},
                       {kLayoutsAvailable, layoutsAvailable},
                       {kLayoutId, layoutId},
                       {kLayoutName, layoutName},
                       {kSnappingLayoutId, snappingLayoutId},
                       {kLayoutIdExplicit, layoutIdExplicit},
                       {kAlgorithmId, algorithmId},
                       {kAlgorithmName, algorithmName},
                       {kAlgorithmIdExplicit, algorithmIdExplicit},
                       {kScrollingTemplateId, scrollingTemplateId},
                       {kScrollingTemplateName, scrollingTemplateName},
                       {kScrollingTemplateExplicit, scrollingTemplateExplicit},
                       {kActiveScrollingTemplateId, activeScrollingTemplateId},
                       {kActiveAlgorithmId, activeAlgorithmId}};
    if (tiledWindowCount.has_value()) {
        object.insert(kTiledWindowCount, *tiledWindowCount);
    }
    return object;
}

std::optional<ScreenStateInfo> ScreenStateInfo::fromJson(const QJsonObject& object)
{
    ScreenStateInfo info;
    info.screen = object.value(kScreen).toString();
    if (info.screen.isEmpty()) {
        return std::nullopt;
    }
    info.desktop = object.value(kDesktop).toInt();
    info.activity = object.value(kActivity).toString();
    info.mode = object.value(kMode).toString();
    // An older host has no assignedMode, and its mode is the one of the assignment.
    info.assignedMode = object.value(kAssignedMode).toString(info.mode);
    info.layoutsAvailable = object.value(kLayoutsAvailable).toBool();
    info.layoutId = object.value(kLayoutId).toString();
    info.layoutName = object.value(kLayoutName).toString();
    info.snappingLayoutId = object.value(kSnappingLayoutId).toString();
    info.layoutIdExplicit = object.value(kLayoutIdExplicit).toBool();
    info.algorithmId = object.value(kAlgorithmId).toString();
    info.algorithmName = object.value(kAlgorithmName).toString();
    info.algorithmIdExplicit = object.value(kAlgorithmIdExplicit).toBool();
    info.scrollingTemplateId = object.value(kScrollingTemplateId).toString();
    info.scrollingTemplateName = object.value(kScrollingTemplateName).toString();
    info.scrollingTemplateExplicit = object.value(kScrollingTemplateExplicit).toBool();
    info.activeScrollingTemplateId = object.value(kActiveScrollingTemplateId).toString();
    info.activeAlgorithmId = object.value(kActiveAlgorithmId).toString();
    const QJsonValue count = object.value(kTiledWindowCount);
    if (count.isDouble()) {
        info.tiledWindowCount = count.toInt();
    }
    return info;
}

QJsonObject ModeOverviewActionInfo::toJson() const
{
    return {{kId, id}, {kIcon, icon}, {kLabel, label}};
}

std::optional<ModeOverviewActionInfo> ModeOverviewActionInfo::fromJson(const QJsonObject& object)
{
    ModeOverviewActionInfo info;
    info.id = object.value(kId).toString();
    if (info.id.isEmpty()) {
        return std::nullopt;
    }
    info.icon = object.value(kIcon).toString();
    info.label = object.value(kLabel).toString();
    return info;
}

QJsonObject ModeSummaryInfo::toJson() const
{
    return {{kId, id},
            {kName, name},
            {kIcon, icon},
            {kEnabled, enabled},
            {kActiveScreens, QJsonArray::fromStringList(activeScreens)},
            {kLayoutSupport, layoutSupport},
            {kDragModel, dragModel},
            {kShortcutScope, shortcutScope},
            {kOverviewActions, listToJson(overviewActions)}};
}

std::optional<ModeSummaryInfo> ModeSummaryInfo::fromJson(const QJsonObject& object)
{
    ModeSummaryInfo info;
    info.id = object.value(kId).toString();
    if (info.id.isEmpty()) {
        return std::nullopt;
    }
    info.name = object.value(kName).toString();
    info.icon = object.value(kIcon).toString();
    info.enabled = object.value(kEnabled).toBool();
    info.activeScreens = stringList(object.value(kActiveScreens));
    info.layoutSupport = object.value(kLayoutSupport).toString();
    info.dragModel = object.value(kDragModel).toString();
    info.shortcutScope = object.value(kShortcutScope).toString();
    info.overviewActions = listFromJson<ModeOverviewActionInfo>(object.value(kOverviewActions).toArray());
    return info;
}

QJsonObject PlacementStatus::toJson() const
{
    QJsonObject activeByScreen;
    for (auto it = activeModeByScreen.cbegin(); it != activeModeByScreen.cend(); ++it) {
        activeByScreen.insert(it.key(), it.value());
    }
    return {{kRunning, running},
            {kLocked, locked},
            {kApi, QJsonObject{{kMajor, apiMajor}, {kMinor, apiMinor}}},
            {kHost, QJsonObject{{kName, hostName}, {kVersion, hostVersion}}},
            {kInProcess, inProcess},
            {kCapabilities, QJsonArray::fromStringList(capabilities)},
            {kRevision, revision},
            {kTilingEnabled, tilingEnabled},
            {kManagedScreens, QJsonArray::fromStringList(managedScreens)},
            {kScrollingEnabled, scrollingEnabled},
            {kScrollingScreens, QJsonArray::fromStringList(scrollingScreens)},
            {kScreens, QJsonArray::fromStringList(screens)},
            {kFocusedWindow, focusedWindow},
            {kModes, listToJson(modes)},
            {kActiveModeByScreen, activeByScreen}};
}

std::optional<PlacementStatus> PlacementStatus::fromJson(const QJsonObject& object)
{
    const QJsonObject api = object.value(kApi).toObject();
    if (!api.value(kMajor).isDouble()) {
        return std::nullopt;
    }
    const QJsonObject host = object.value(kHost).toObject();
    PlacementStatus status;
    status.running = object.value(kRunning).toBool();
    status.locked = object.value(kLocked).toBool(true);
    status.apiMajor = api.value(kMajor).toInt();
    status.apiMinor = api.value(kMinor).toInt();
    status.hostName = host.value(kName).toString();
    status.hostVersion = host.value(kVersion).toString();
    status.inProcess = object.value(kInProcess).toBool();
    status.capabilities = stringList(object.value(kCapabilities));
    status.revision = object.value(kRevision).toInteger();
    status.tilingEnabled = object.value(kTilingEnabled).toBool();
    status.managedScreens = stringList(object.value(kManagedScreens));
    status.scrollingEnabled = object.value(kScrollingEnabled).toBool();
    status.scrollingScreens = stringList(object.value(kScrollingScreens));
    status.screens = stringList(object.value(kScreens));
    status.focusedWindow = object.value(kFocusedWindow).toString();
    status.modes = listFromJson<ModeSummaryInfo>(object.value(kModes).toArray());
    const QJsonObject activeByScreen = object.value(kActiveModeByScreen).toObject();
    for (auto it = activeByScreen.constBegin(); it != activeByScreen.constEnd(); ++it) {
        if (it.value().isString()) {
            status.activeModeByScreen.insert(it.key(), it.value().toString());
        }
    }
    return status;
}

} // namespace PhosphorPlacementIpc
