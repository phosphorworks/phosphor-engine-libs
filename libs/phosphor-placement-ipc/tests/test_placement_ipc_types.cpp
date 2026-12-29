// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The objects survive the way to JSON and back, and the names of the members
// stay: a client can be older or newer than the host.

#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QRect>
#include <QRectF>
#include <QScopeGuard>
#include <QString>
#include <QStringList>
#include <QTest>

#include <optional>

using namespace PhosphorPlacementIpc;

namespace {

QJsonObject parse(const char* json)
{
    return QJsonDocument::fromJson(json).object();
}

ScreenInfo splitMonitor()
{
    ScreenInfo info;
    info.screen = QStringLiteral("LG:27:1");
    info.output = QStringLiteral("DP-1");
    info.name = QStringLiteral("LG 27");
    info.geometry = QRect(0, 0, 2560, 1440);
    info.availableGeometry = QRect(0, 40, 2560, 1400);
    info.primary = true;
    ScreenPart part;
    part.screen = QStringLiteral("LG:27:1/vs:1");
    part.index = 1;
    part.name = QStringLiteral("Right");
    part.region = QRectF(0.5, 0, 0.5, 1);
    part.geometry = QRect(1280, 0, 1280, 1440);
    part.availableGeometry = QRect(1280, 40, 1280, 1400);
    part.primary = true;
    info.parts = {part};
    return info;
}

} // namespace

class TestPlacementIpcTypes : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void screens()
    {
        const ScreenInfo info = splitMonitor();
        const QJsonObject object = info.toJson();
        QCOMPARE(object, parse(R"({"screen": "LG:27:1", "output": "DP-1", "name": "LG 27", "primary": true,
                           "geometry": {"x": 0, "y": 0, "width": 2560, "height": 1440},
                           "availableGeometry": {"x": 0, "y": 40, "width": 2560, "height": 1400},
                           "parts": [{"screen": "LG:27:1/vs:1", "index": 1, "name": "Right", "primary": true,
                                      "region": {"x": 0.5, "y": 0, "width": 0.5, "height": 1},
                                      "geometry": {"x": 1280, "y": 0, "width": 1280, "height": 1440},
                                      "availableGeometry": {"x": 1280, "y": 40, "width": 1280, "height": 1400}}]})"));
        QVERIFY(ScreenInfo::fromJson(object) == info);
        QVERIFY(listFromJson<ScreenInfo>(listToJson(QList<ScreenInfo>{info, info})) == QList<ScreenInfo>({info, info}));
    }

    void desktops()
    {
        DesktopInfo info;
        info.number = 2;
        info.id = QStringLiteral("b1");
        info.name = QStringLiteral("Work");
        info.current = {QStringLiteral("LG:27:1")};
        const QJsonObject object = info.toJson();
        QCOMPARE(object, parse(R"({"number": 2, "id": "b1", "name": "Work", "current": ["LG:27:1"]})"));
        QVERIFY(DesktopInfo::fromJson(object) == info);
    }

    void activities()
    {
        ActivityList list;
        list.available = true;
        list.current = QStringLiteral("a1");
        list.activities = {
            {.id = QStringLiteral("a1"), .name = QStringLiteral("Main"), .icon = QStringLiteral("home")}};
        const QJsonObject object = list.toJson();
        QCOMPARE(object, parse(R"({"available": true, "current": "a1",
                                   "activities": [{"id": "a1", "name": "Main", "icon": "home"}]})"));
        QVERIFY(ActivityList::fromJson(object) == list);
        QVERIFY(ActivityList::fromJson(ActivityList().toJson()) == ActivityList());
    }

    void status()
    {
        PlacementStatus status;
        status.running = true;
        status.locked = false;
        status.apiMajor = ApiMajor;
        status.apiMinor = ApiMinor;
        status.hostName = QStringLiteral("host");
        status.hostVersion = QStringLiteral("1.2");
        status.inProcess = true;
        status.capabilities = {QString(Capability::VirtualScreens)};
        status.revision = 7;
        status.tilingEnabled = true;
        status.managedScreens = {QStringLiteral("a")};
        status.scrollingEnabled = true;
        status.scrollingScreens = {QStringLiteral("b")};
        status.screens = {QStringLiteral("a"), QStringLiteral("b")};
        status.focusedWindow = QStringLiteral("app|1");
        status.modes = {ModeSummaryInfo{
            .id = QStringLiteral("snapping"),
            .name = QStringLiteral("Snapping"),
            .icon = QStringLiteral("view-grid-symbolic"),
            .enabled = true,
            .activeScreens = {QStringLiteral("a")},
            .layoutSupport = QStringLiteral("placement"),
            .dragModel = QStringLiteral("zoneOverlay"),
            .shortcutScope = QStringLiteral("snapping"),
            .overviewActions = {ModeOverviewActionInfo{
                .id = QStringLiteral("reapplyLayout"),
                .icon = QStringLiteral("view-refresh-symbolic"),
                .label = QStringLiteral("Reapply Layout"),
            }},
        }};
        status.activeModeByScreen = {{QStringLiteral("a"), QStringLiteral("snapping")},
                                     {QStringLiteral("b"), QStringLiteral("scrolling")}};
        const QJsonObject object = status.toJson();
        QCOMPARE(object, parse(R"({"running": true, "locked": false, "api": {"major": 1, "minor": 6},
                           "host": {"name": "host", "version": "1.2"}, "inProcess": true,
                           "capabilities": ["virtualScreens"], "revision": 7, "tilingEnabled": true,
                           "managedScreens": ["a"],
                           "scrollingEnabled": true, "scrollingScreens": ["b"], "screens": ["a", "b"],
                           "focusedWindow": "app|1",
                           "modes": [{"id": "snapping", "name": "Snapping", "icon": "view-grid-symbolic",
                                      "enabled": true, "activeScreens": ["a"], "layoutSupport": "placement",
                                      "dragModel": "zoneOverlay", "shortcutScope": "snapping",
                                      "overviewActions": [{"id": "reapplyLayout", "icon": "view-refresh-symbolic",
                                                           "label": "Reapply Layout"}]}],
                           "activeModeByScreen": {"a": "snapping", "b": "scrolling"}})"));
        QVERIFY(PlacementStatus::fromJson(object) == status);
    }

    void windows()
    {
        const WindowInfo info{.windowId = QStringLiteral("app|1"),
                              .appId = QStringLiteral("app"),
                              .desktopFile = QStringLiteral("org.app"),
                              .title = QStringLiteral("Text"),
                              .screen = QStringLiteral("a"),
                              .desktop = 2,
                              .desktops = {2, 3},
                              .state = QString(WindowState::Snapped),
                              .zones = {QStringLiteral("z")},
                              .geometry = QRect(1, 2, 3, 4),
                              .floating = true,
                              .urgent = true};
        const QJsonObject object = info.toJson();
        QCOMPARE(object, parse(R"({"windowId": "app|1", "appId": "app", "desktopFile": "org.app", "title": "Text",
                           "screen": "a", "desktop": 2, "desktops": [2, 3], "state": "snapped", "zones": ["z"],
                           "geometry": {"x": 1, "y": 2, "width": 3, "height": 4}, "floating": true, "urgent": true})"));
        QCOMPARE(WindowInfo::fromJson(object), info);
        WindowInfo one = info;
        one.desktops = {};
        QVERIFY(!one.toJson().contains(QLatin1StringView("desktops")));
        QCOMPARE(WindowInfo::fromJson(one.toJson()), one);
        QVERIFY(!WindowInfo::fromJson(parse(R"({"appId": "app"})")));
    }

    void zonesAndTiles()
    {
        const ZoneInfo zone{.id = QStringLiteral("z"),
                            .number = 2,
                            .geometry = QRect(1, 2, 3, 4),
                            .windows = {QStringLiteral("app|1")}};
        QCOMPARE(zone.toJson(), parse(R"({"id": "z", "number": 2, "windows": ["app|1"],
                                          "geometry": {"x": 1, "y": 2, "width": 3, "height": 4}})"));
        QCOMPARE(ZoneInfo::fromJson(zone.toJson()), zone);
        QVERIFY(!ZoneInfo::fromJson({}));
        const TileInfo tile{.windowId = QStringLiteral("app|1"),
                            .geometry = QRect(1, 2, 3, 4),
                            .floating = true,
                            .monocle = true,
                            .maximized = true,
                            .focused = true};
        QCOMPARE(tile.toJson(), parse(R"({"windowId": "app|1", "floating": true, "monocle": true, "maximized": true,
                                          "focused": true,
                                          "geometry": {"x": 1, "y": 2, "width": 3, "height": 4}})"));
        QCOMPARE(TileInfo::fromJson(tile.toJson()), tile);
        QVERIFY(!TileInfo::fromJson({}));
    }

    void shortcuts()
    {
        const ShortcutInfo info{.id = QStringLiteral("close"),
                                .group = QStringLiteral("Windows"),
                                .label = QStringLiteral("Close"),
                                .description = QStringLiteral("Closes it"),
                                .templateDescription = QStringLiteral("Closes the column"),
                                .mode = QStringLiteral("all"),
                                .sequences = {QStringLiteral("Meta+Q")}};
        QCOMPARE(info.toJson(), parse(R"({"id": "close", "group": "Windows", "label": "Close",
                                          "description": "Closes it", "templateDescription": "Closes the column",
                                          "mode": "all", "sequences": ["Meta+Q"]})"));
        QCOMPARE(ShortcutInfo::fromJson(info.toJson()), info);
        QVERIFY(!ShortcutInfo::fromJson({}));
    }

    void assignments()
    {
        AssignmentInfo info{.screen = QStringLiteral("a"),
                            .desktop = 2,
                            .activity = QStringLiteral("home"),
                            .mode = QString(Mode::Tiling),
                            .layout = QStringLiteral("autotile:bsp"),
                            .templateId = {},
                            .source = QString(AssignmentSource::Session)};
        QCOMPARE(info.toJson(), parse(R"({"screen": "a", "desktop": 2, "activity": "home", "mode": "tiling",
                                          "layout": "autotile:bsp", "source": "session"})"));
        QCOMPARE(AssignmentInfo::fromJson(info.toJson()), info);
        const AssignmentInfo whole{.screen = QStringLiteral("a"),
                                   .desktop = 0,
                                   .activity = {},
                                   .mode = QString(Mode::Scrolling),
                                   .layout = {},
                                   .templateId = QStringLiteral("none"),
                                   .source = QString(AssignmentSource::Saved)};
        QCOMPARE(whole.toJson(),
                 parse(R"({"screen": "a", "mode": "scrolling", "template": "none", "source": "saved"})"));
        QCOMPARE(AssignmentInfo::fromJson(whole.toJson()), whole);
        info.enabled = false;
        QCOMPARE(info.toJson().value(QLatin1StringView("enabled")), QJsonValue(false));
        QCOMPARE(AssignmentInfo::fromJson(info.toJson()), info);
        QVERIFY(!AssignmentInfo::fromJson({}));
    }

    void screenPixelSize()
    {
        ScreenInfo info = splitMonitor();
        info.pixelSize = QSize(3840, 2160);
        info.pixelSizeKnown = true;
        info.parts[0].pixelSize = QSize(1920, 2160);
        info.parts[0].pixelSizeKnown = false;
        const QJsonObject object = info.toJson();
        QCOMPARE(object.value(QLatin1StringView("pixelSize")).toObject(), parse(R"({"width": 3840, "height": 2160})"));
        QCOMPARE(object.value(QLatin1StringView("pixelSizeKnown")).toBool(), true);
        const QJsonObject partObj = object.value(QLatin1StringView("parts")).toArray().at(0).toObject();
        QCOMPARE(partObj.value(QLatin1StringView("pixelSize")).toObject(), parse(R"({"width": 1920, "height": 2160})"));
        QCOMPARE(partObj.value(QLatin1StringView("pixelSizeKnown")).toBool(), false);
        QCOMPARE(ScreenInfo::fromJson(object), info);
        // Empty pixelSize omits the members and keeps pixelSizeKnown false on decode.
        const auto noPixel = ScreenInfo::fromJson(
            parse(R"({"screen": "a", "pixelSizeKnown": true, "pixelSize": {"width": 0, "height": 100}})"));
        QVERIFY(noPixel);
        QVERIFY(noPixel->pixelSize.isEmpty());
        QVERIFY(!noPixel->pixelSizeKnown);
    }

    void screenStripAxis()
    {
        ScreenInfo info = splitMonitor();
        info.stripAxis = QString(StripAxis::Horizontal);
        info.parts[0].stripAxis = QString(StripAxis::Vertical);
        const QJsonObject object = info.toJson();
        QCOMPARE(object.value(QLatin1StringView("stripAxis")).toString(), QString(StripAxis::Horizontal));
        const QJsonObject partObj = object.value(QLatin1StringView("parts")).toArray().at(0).toObject();
        QCOMPARE(partObj.value(QLatin1StringView("stripAxis")).toString(), QString(StripAxis::Vertical));
        QCOMPARE(ScreenInfo::fromJson(object), info);

        // Missing stripAxis decodes as empty for backward compatibility, and empty omits the field.
        const ScreenInfo unset = splitMonitor();
        QVERIFY(!unset.toJson().contains(QLatin1StringView("stripAxis")));
        const QJsonObject unsetPartObj = unset.toJson().value(QLatin1StringView("parts")).toArray().at(0).toObject();
        QVERIFY(!unsetPartObj.contains(QLatin1StringView("stripAxis")));
        const auto decoded = ScreenInfo::fromJson(parse(R"({"screen": "a"})"));
        QVERIFY(decoded);
        QVERIFY(decoded->stripAxis.isEmpty());

        // Unknown or non-string stripAxis values normalize to empty.
        for (const char* json :
             {R"({"screen": "a", "stripAxis": "auto"})", R"({"screen": "a", "stripAxis": "diagonal"})",
              R"({"screen": "a", "stripAxis": 123})"}) {
            const auto badInfo = ScreenInfo::fromJson(parse(json));
            QVERIFY(badInfo);
            QVERIFY(badInfo->stripAxis.isEmpty());
            const auto badPart = ScreenPart::fromJson(parse(json));
            QVERIFY(badPart);
            QVERIFY(badPart->stripAxis.isEmpty());
        }
    }

    void screenStates()
    {
        ScreenStateInfo state{.screen = QStringLiteral("LG:27:1"),
                              .desktop = 2,
                              .activity = QStringLiteral("work"),
                              .mode = QString(Mode::Off),
                              .assignedMode = QString(Mode::Tiling),
                              .layoutsAvailable = true,
                              .layoutId = QStringLiteral("{snap-1}"),
                              .layoutName = QStringLiteral("Halves"),
                              .snappingLayoutId = QStringLiteral("{snap-1}"),
                              .layoutIdExplicit = true,
                              .algorithmId = QStringLiteral("bsp"),
                              .algorithmName = QStringLiteral("BSP"),
                              .algorithmIdExplicit = true,
                              .scrollingTemplateId = QStringLiteral("{tpl-1}"),
                              .scrollingTemplateName = QStringLiteral("Cols"),
                              .scrollingTemplateExplicit = false,
                              .activeScrollingTemplateId = {},
                              .activeAlgorithmId = QStringLiteral("bsp"),
                              .tiledWindowCount = 3};
        const QJsonObject object = state.toJson();
        QCOMPARE(object, parse(R"({"screen": "LG:27:1", "desktop": 2, "activity": "work", "mode": "off",
                                   "assignedMode": "tiling", "layoutsAvailable": true, "layoutId": "{snap-1}", "layoutName": "Halves",
                                   "snappingLayoutId": "{snap-1}", "layoutIdExplicit": true,
                                   "algorithmId": "bsp", "algorithmName": "BSP", "algorithmIdExplicit": true,
                                   "scrollingTemplateId": "{tpl-1}", "scrollingTemplateName": "Cols",
                                   "scrollingTemplateExplicit": false, "activeScrollingTemplateId": "",
                                   "activeAlgorithmId": "bsp",
                                   "tiledWindowCount": 3})"));
        QCOMPARE(ScreenStateInfo::fromJson(object), state);
        ScreenStateInfo noCount = state;
        noCount.tiledWindowCount = std::nullopt;
        QVERIFY(!noCount.toJson().contains(QLatin1StringView("tiledWindowCount")));
        QCOMPARE(ScreenStateInfo::fromJson(noCount.toJson()), noCount);
        QVERIFY(!ScreenStateInfo::fromJson({}));
    }

    void otherVersions()
    {
        // A newer host has more members, and an older one has fewer.
        QJsonObject object = splitMonitor().toJson();
        object.insert(QStringLiteral("later"), 1);
        QVERIFY(ScreenInfo::fromJson(object) == splitMonitor());
        const std::optional<ScreenInfo> few = ScreenInfo::fromJson(parse(R"({"screen": "a"})"));
        QVERIFY(few);
        QCOMPARE(few->screen, QStringLiteral("a"));
        QVERIFY(few->parts.isEmpty());
        // A client must not show private data because the member is missing.
        const std::optional<PlacementStatus> status = PlacementStatus::fromJson(parse(R"({"api": {"major": 2}})"));
        QVERIFY(status);
        QVERIFY(status->locked);
        QCOMPARE(status->apiMajor, 2);

        // An API 1.5 status has no dynamic mode fields and decodes them as empty.
        const std::optional<PlacementStatus> status15 = PlacementStatus::fromJson(parse(
            R"({"running": true, "locked": false, "api": {"major": 1, "minor": 5},
                "host": {"name": "host", "version": "1.0"}, "screens": ["a"]})"));
        QVERIFY(status15);
        QCOMPARE(status15->apiMajor, 1);
        QCOMPARE(status15->apiMinor, 5);
        QVERIFY(status15->modes.isEmpty());
        QVERIFY(status15->activeModeByScreen.isEmpty());
    }

    void wrongObjects()
    {
        QVERIFY(!ScreenInfo::fromJson({}));
        QVERIFY(!ScreenInfo::fromJson(parse(R"({"screen": 3})")));
        QVERIFY(!ScreenPart::fromJson(parse(R"({"index": 1})")));
        QVERIFY(!ModeOverviewActionInfo::fromJson({}));
        QVERIFY(!ModeOverviewActionInfo::fromJson(parse(R"({"id": 7, "label": "Run"})")));
        QVERIFY(!ModeOverviewActionInfo::fromJson(parse(R"({"id": "", "label": "Run"})")));
        QVERIFY(!ModeSummaryInfo::fromJson({}));
        QVERIFY(!ModeSummaryInfo::fromJson(parse(R"({"id": 42, "name": "Bad"})")));
        QVERIFY(!ModeSummaryInfo::fromJson(parse(R"({"id": "", "name": "Empty"})")));
        const auto summary = ModeSummaryInfo::fromJson(parse(
            R"({"id": "custom", "activeScreens": [1, "a"],
                "overviewActions": [{"label": "Missing id"}, {"id": "act", "label": "Act"}]})"));
        QVERIFY(summary);
        QCOMPARE(summary->activeScreens, QStringList{QStringLiteral("a")});
        QCOMPARE(summary->overviewActions.size(), 1);
        QCOMPARE(summary->overviewActions.first().id, QStringLiteral("act"));
        const auto statusBadModes = PlacementStatus::fromJson(parse(
            R"({"api": {"major": 1, "minor": 6}, "modes": [{"name": "no-id"}, {"id": "ok"}],
                "activeModeByScreen": {"a": 123, "b": "ok"}})"));
        QVERIFY(statusBadModes);
        QCOMPARE(statusBadModes->modes.size(), 1);
        QCOMPARE(statusBadModes->modes.first().id, QStringLiteral("ok"));
        QCOMPARE(statusBadModes->activeModeByScreen.size(), 1);
        QCOMPARE(statusBadModes->activeModeByScreen.value(QStringLiteral("b")), QStringLiteral("ok"));
        // Entries that are wrong go, and do not become empty IDs.
        const auto list = ActivityList::fromJson(parse(R"({"available": true, "activities": [{"name": "a"}, 5]})"));
        QVERIFY(list && list->activities.isEmpty());
        const auto desktop = DesktopInfo::fromJson(parse(R"({"number": 1, "current": [5, "A"]})"));
        QVERIFY(desktop);
        QCOMPARE(desktop->current, QStringList{QStringLiteral("A")});
        const auto screen = ScreenInfo::fromJson(
            parse(R"({"screen": "A", "geometry": {"x": 0, "y": 0.4, "width": 1280.6, "height": 720}})"));
        QVERIFY(screen);
        QCOMPARE(screen->geometry, QRect(0, 0, 1281, 720));
    }

    void partOfAMonitor()
    {
        ScreenInfo part;
        part.screen = QStringLiteral("LG:27:1/vs:1");
        part.monitor = QStringLiteral("LG:27:1");
        part.index = 1;
        part.region = QRectF(0.5, 0, 0.5, 1);
        const QJsonObject object = part.toJson();
        QVERIFY(!object.contains(QLatin1StringView("parts")));
        QCOMPARE(ScreenInfo::fromJson(object), part);
        QVERIFY(!splitMonitor().toJson().contains(QLatin1StringView("monitor")));
        QVERIFY(!DesktopInfo::fromJson(parse(R"({"number": 0})")));
        QVERIFY(!ActivityList::fromJson({}));
        QVERIFY(!PlacementStatus::fromJson({}));
        // The others of the list stay.
        const QJsonArray list{QJsonObject{{QStringLiteral("number"), 1}}, 5, QJsonObject{}};
        QCOMPARE(listFromJson<DesktopInfo>(list).size(), 1);
        QVERIFY(!rectFromJson(QJsonValue()));
        QVERIFY(!rectFromJson(parse(R"({"x": 0, "y": 0, "width": 1})")));
        QVERIFY(!rectFromJson(parse(R"({"x": 0, "y": 0, "width": 1, "height": "1"})")));
        QVERIFY(rectFromJson(parse(R"({"x": 0, "y": 0, "width": 0.5, "height": 1})")) == QRectF(0, 0, 0.5, 1));
    }

    void socket()
    {
        const auto restore = qScopeGuard([old = qgetenv("PHOSPHOR_PLACEMENT_SOCKET")] {
            old.isNull() ? qunsetenv("PHOSPHOR_PLACEMENT_SOCKET") : qputenv("PHOSPHOR_PLACEMENT_SOCKET", old);
        });
        qputenv("PHOSPHOR_PLACEMENT_SOCKET", "/run/test/placement.sock");
        QCOMPARE(roleSocketPath(), QStringLiteral("/run/test/placement.sock"));
    }
};

QTEST_GUILESS_MAIN(TestPlacementIpcTypes)
#include "test_placement_ipc_types.moc"
