// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Components as Components
import Phosphor.Design

/**
 * The answer to a key that moves a window or changes the layout.
 *
 * The answer has one of five forms: a position (a small picture of the layout
 * and the number of the zone), a level (a meter and its number), a state that
 * is on or off, the reason why a key did nothing, and an action that the
 * engine did not complete. Only the last one is an error.
 *
 * An action whose result the user sees on the screen has no display. The
 * overlay service does not show this content for one (see
 * navigationResultIsVisible in osd.cpp).
 */
OsdCard {
    id: root

    property bool success: true
    /// The action token of the engine, for example "move" or "master_ratio".
    property string action: ""
    /// The reason why the action did nothing when `success` is false. For a
    /// success it is the direction ("left", "screen:left", "desktop:left"),
    /// the new state ("on", "off", "floated", "tiled") or the new value
    /// ("increased:65").
    property string reason: ""
    property var zones: []
    /// The zones of the result. A float action gives a window id here.
    property var highlightedZoneIds: []
    property string sourceZoneId: ""
    property real screenAspectRatio: 16 / 9
    // The zone colors of the user, for the picture.
    property color highlightColor: Components.ZoneColorDefaults.previewActiveZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.previewInactiveZoneColor
    property color borderColor: Components.ZoneColorDefaults.previewZoneBorderColor

    // The engine reports success=false for a value at its limit, and the
    // reason still has the value. The meter shows the limit, so this is a
    // level and not a refusal.
    readonly property var _valueParts: action === "master_ratio" || action === "master_count" ? reason.split(":") : []
    readonly property bool _hasValue: _valueParts.length >= 2
    readonly property string _target: highlightedZoneIds && highlightedZoneIds.length > 0 ? highlightedZoneIds[0] : ""

    /// The answer as data: `icon` and `text`, and for its form one of `picked`
    /// (the ids of the zones of the picture), `level` with `number`, or `on`.
    readonly property var answer: _hasValue ? levelAnswer() : success ? resultAnswer() : refusal()
    readonly property var _picked: answer.picked ?? []
    // The strip of a scrolling screen gives numbers and no geometry.
    readonly property bool _hasPicture: _picked.length > 0 && zones.every(zone => zone.relativeGeometry !== undefined)

    displayDuration: success || _hasValue ? 1200 : 2500
    kind: answer.failed === true ? "error" : ""
    iconName: _hasPicture && answer.picked.length === 1 ? "" : answer.icon
    text: answer.text
    Accessible.name: answer.level !== undefined ? qsTr("%1, %2", "accessible name of a level; %1 is its name, %2 its value").arg(answer.text).arg(answer.number) : answer.on !== undefined ? qsTr("%1, %2", "accessible name of a state; %1 is its name, %2 is On or Off").arg(answer.text).arg(stateChip.text) : answer.text

    leading: Rectangle {
        visible: root._hasPicture
        height: root._hasPicture ? 28 : 0
        width: root._hasPicture ? Math.round(height * Math.max(0.5, Math.min(2.4, root.screenAspectRatio))) : 0
        radius: Metrics.radiusInner
        color: Theme.desktop

        Components.ZonePreview {
            anchors.fill: parent
            anchors.margins: Metrics.space2
            zones: root._hasPicture ? root.zones : []
            highlightedZoneIds: root._picked
            showZoneNumbers: false
            zonePadding: Metrics.space2
            edgeGap: 0
            minZoneSize: 3
            highlightColor: root.highlightColor
            inactiveColor: root.inactiveColor
            borderColor: "transparent"
            activeOpacity: 1
            inactiveOpacity: 1
        }
    }

    trailing: [
        Meter {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.answer.level !== undefined
            width: 120
            value: root.answer.level ?? 0
        },
        Text {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.answer.number !== undefined
            text: root.answer.number ?? ""
            textFormat: Text.PlainText
            color: Theme.text
            font.family: Metrics.fontMono
            font.pixelSize: Metrics.textLabel
            font.weight: Metrics.weightBody
        },
        Chip {
            id: stateChip

            anchors.verticalCenter: parent.verticalCenter
            visible: root.answer.on !== undefined
            text: root.answer.on === true ? qsTr("On", "@info:status a state of the window") : qsTr("Off", "@info:status a state of the window")
            tone: root.answer.on === true ? "accent" : "neutral"
        }
    ]

    function levelAnswer(): var {
        const value = parseInt(_valueParts[1]) || 0;
        if (action === "master_count")
            return {
                "icon": "tiling",
                "text": qsTr("Main windows", "@info:status the number of windows in the main area"),
                "number": String(value)
            };

        // At its limit, the meter is full or empty.
        const level = success ? value / 100 : _valueParts[0] === "decreased" ? 0 : 1;
        return {
            "icon": "tiling",
            "text": qsTr("Main area", "@info:status the size of the main area"),
            "level": level,
            "number": qsTr("%1%", "@info:status a value in percent").arg(value)
        };
    }

    function resultAnswer(): var {
        const targetNumber = getZoneNumber(_target);
        const targetColumn = getColumnNumber(_target);
        const sourceNumber = getZoneNumber(sourceZoneId);
        const arrow = directionIcon();
        switch (action) {
        case "swap":
            // A swap of columns moves the whole linked group of the source, so
            // the text names the first column of that group.
            if (getGroupColumnNumber(sourceZoneId) > 0 && targetColumn > 0)
                return {
                    "icon": "swap",
                    "text": qsTr("Columns %1 and %2", "@info:status two columns of the scrolling strip changed places").arg(getGroupColumnNumber(sourceZoneId)).arg(targetColumn)
                };

            // The other window is out of view and has no entry. The text names
            // the new column of the window that moved.
            if (getColumnNumber(sourceZoneId) > 0 && _target !== "")
                return {
                    "icon": "swap",
                    "text": columnText(sourceZoneId)
                };

            if (sourceNumber > 0 && targetNumber > 0)
                return {
                    "icon": "swap",
                    "text": qsTr("Zones %1 and %2", "@info:status the windows of two zones changed places").arg(sourceNumber).arg(targetNumber),
                    "picked": pick([sourceZoneId, _target])
                };

            return {
                "icon": "swap",
                "text": qsTr("Swapped", "@info:status two windows changed places")
            };
        case "move":
        case "push":
        case "snap":
        case "span":
            if (targetColumn > 0)
                return {
                    "icon": arrow,
                    "text": columnText(_target)
                };

            // The window fills the zones from the first to the new one.
            if (reason.startsWith("grow") && sourceNumber > 0 && targetNumber > 0 && sourceNumber !== targetNumber)
                return spanAnswer(arrow);

            if (targetNumber > 0)
                return {
                    "icon": "zones",
                    "text": qsTr("Zone %1").arg(targetNumber),
                    "picked": pick([_target])
                };

            return {
                "icon": arrow,
                "text": action === "snap" ? qsTr("Snapped", "@info:status the window was snapped into a zone") : qsTr("Moved", "@info:status the window moved")
            };
        case "float":
            if (reason === "tiled")
                return {
                    "icon": "tiling",
                    "text": qsTr("Tiled", "@info:status the window is now tiled (adjective, not a verb)")
                };

            // "unfloated" is the window that went back to its zone, and
            // "snapped" is the focus that went to the snapped windows.
            if (reason === "unfloated" || reason === "snapped")
                return {
                    "icon": "zones",
                    "text": qsTr("Snapped", "@info:status the window was snapped into a zone")
                };

            // The engine floated the windows that the layout has no room for.
            if (reason === "overflow")
                return {
                    "icon": "float",
                    "text": qsTr("The layout has no room for more windows.")
                };

            return {
                "icon": "float",
                "text": qsTr("Floating", "@info:status the window is now floating (adjective, not a verb)")
            };
        case "fullscreen":
            return {
                "icon": "fullscreen",
                "text": qsTr("Full column", "@info:status the window fills its column of the scrolling strip"),
                "on": reason !== "off"
            };
        case "tabbed":
            return {
                "icon": "tabs",
                "text": qsTr("Tabs", "@info:status the column of the scrolling strip shows its windows as tabs"),
                "on": reason !== "off"
            };
        }
        return {
            "icon": "check",
            "text": qsTr("Done", "@info:status the action is complete")
        };
    }

    /// The reason why the key did nothing. The engines use one reason token
    /// for more than one action, so the reasons that always read the same come
    /// first, and each action then gives its own.
    function refusal(): var {
        const text = refusalText();
        const failed = text === "";
        return {
            "icon": failed ? "warning" : "info",
            "text": failed ? failureText() : text,
            "failed": failed
        };
    }

    /// The sentence for an action that the engine did not complete.
    function failureText(): string {
        switch (action) {
        case "move":
        case "push":
        case "span":
        case "snap":
        case "snap_assist":
        case "float":
        case "restore":
        case "consume":
        case "expel":
            return qsTr("The window did not move.");
        case "swap":
        case "swap_master":
            return qsTr("The windows did not change places.");
        case "snap_all":
        case "resnap":
        case "rotate":
            return qsTr("The windows did not move.");
        case "swap_vs":
        case "rotate_vs":
            return qsTr("The virtual screens did not change places.");
        case "focus":
        case "focus_master":
        case "cycle":
            return qsTr("The focus did not move.");
        case "resize":
        case "fullscreen":
            return qsTr("The size did not change.");
        default:
            return qsTr("The layout did not change.");
        }
    }

    /// The sentence for a key that did nothing, or an empty string for an
    /// action that failed.
    function refusalText(): string {
        // Errors inside the engine. No other key helps the user.
        if (["engine_unavailable", "invalid_direction", "geometry_error", "no_zone_detection", "swap_failed", "settings_rejected", "no_config_store"].includes(reason))
            return "";

        if (reason === "excluded")
            return qsTr("A rule keeps this window out of zones.");

        if (reason === "no_active_layout" || reason === "no_zones")
            return qsTr("This screen has no layout.");

        if (reason === "not_snapped")
            return qsTr("This window is not in a zone.");

        if (reason === "not_tiled")
            return qsTr("This window floats.");

        const noWindow = ["no_window", "no_windows", "no_focus", "no_active_window", "no_focused_window", "window_not_tracked", "invalid_window"].includes(reason);
        const noFocusText = qsTr("No window has the focus.");
        const noNeighborText = qsTr("No window is in that direction.");
        switch (action) {
        case "move":
        case "focus":
        case "span":
            if (noWindow || reason === "nothing_to_swap")
                return noFocusText;

            if (reason === "not_supported")
                return qsTr("A window fills more than one zone only in a layout with zones.");

            if (["no_window_in_zone", "no_neighbor", "no_target"].includes(reason))
                return noNeighborText;

            return qsTr("No zone is in that direction.");
        case "push":
            if (noWindow)
                return noFocusText;

            if (reason === "not_supported")
                return qsTr("This screen has no zones.");

            return qsTr("Every zone has a window.");
        case "snap":
            if (noWindow)
                return noFocusText;

            if (reason === "invalid_zone_number" || reason === "zone_not_found")
                return qsTr("No zone has that number.");

            if (reason === "already_at_position")
                return qsTr("The window is already in that position.");

            if (reason === "no_target")
                return qsTr("No window is in that position.");

            return "";
        case "float":
            if (noWindow)
                return noFocusText;

            if (reason === "no_pre_float_zone")
                return qsTr("This window has no zone to go back to.");

            if (reason === "no_target")
                return qsTr("No other window can get the focus.");

            return qsTr("This window cannot float.");
        case "cycle":
            if (reason === "single_window")
                return qsTr("This zone has no other window.");

            if (reason === "no_neighbor" || reason === "no_target")
                return qsTr("There is no other window.");

            return noFocusText;
        case "restore":
            return noWindow ? noFocusText : qsTr("This window has no earlier position.");
        case "resnap":
            return qsTr("No window needs a new position.");
        case "master_ratio":
        case "master_count":
            return noFocusText;
        case "rotate":
            if (reason === "no_room")
                return qsTr("The windows do not fit in those columns.");

            return qsTr("There are no windows to rotate.");
        case "swap":
            if (noWindow)
                return noFocusText;

            if (reason === "no_adjacent_zone")
                return qsTr("No zone is in that direction.");

            return noNeighborText;
        case "snap_assist":
            return qsTr("That window closed.");
        case "snap_all":
            return reason === "no_unsnapped_windows" ? qsTr("Every window already has a position.") : qsTr("No zone is empty.");
        case "swap_vs":
        case "rotate_vs":
            if (reason === "no_subdivision" || reason === "not_virtual")
                return qsTr("This monitor has no virtual screens.");

            if (reason === "unknown_vs")
                return qsTr("That virtual screen is gone.");

            return qsTr("No virtual screen is in that direction.");
        case "layout":
            // A failure of this action never comes with an engine error, so
            // each reason has a sentence.
            if (reason === "no_templates")
                return qsTr("There are no column templates.");

            if (reason === "slot_unavailable")
                return qsTr("This screen cannot use that layout.");

            return qsTr("This screen has no layouts to select.");
        case "resize":
            return noWindow ? noFocusText : reason === "no_target" ? qsTr("The window already has that size.") : "";
        case "tabbed":
            if (noWindow || reason === "no_target")
                return noFocusText;

            return reason === "no_room" ? qsTr("The windows do not fit in this column without tabs.") : "";
        case "fullscreen":
            if (reason === "no_target")
                return qsTr("This window floats, so it has no column to fill.");

            return noWindow ? noFocusText : "";
        case "consume":
        case "expel":
            if (noWindow)
                return noFocusText;

            return reason === "no_room" ? qsTr("The column has no room for that window.") : qsTr("No window can move between the columns.");
        case "center":
            return noWindow ? noFocusText : qsTr("The column is already in the center.");
        case "scroll":
            if (noWindow)
                return noFocusText;

            return reason === "no_movement" ? qsTr("The scroll step is too small to move the view.") : qsTr("The strip ends here.");
        case "retile":
            if (noWindow)
                return noFocusText;

            return reason === "no_target" ? qsTr("The columns already have their default sizes.") : "";
        case "focus_master":
            return qsTr("There is no window to focus.");
        case "swap_master":
            if (reason === "already_master")
                return qsTr("This window is already the main window.");

            return noWindow ? noFocusText : qsTr("There is no window to change places with.");
        }
        return "";
    }

    function columnText(zoneId: string): string {
        return qsTr("Column %1 of %2", "@info:status the new column of the window on the scrolling strip").arg(getColumnNumber(zoneId)).arg(getColumnCount(zoneId));
    }

    /// The zones of a window that grew: the ones inside the rectangle around
    /// its first zone and the new one. The numbers of a layout do not say
    /// which zones are side by side.
    function spanAnswer(arrow: string): var {
        const ends = pick([sourceZoneId, _target]);
        const area = zone => {
            const geometry = zone.relativeGeometry ?? {};
            return {
                "left": geometry.x ?? 0,
                "top": geometry.y ?? 0,
                "right": (geometry.x ?? 0) + (geometry.width ?? 0),
                "bottom": (geometry.y ?? 0) + (geometry.height ?? 0)
            };
        };
        const id = zone => String(zone.zoneId || zone.id || "");
        const areas = zones.filter(zone => ends.includes(id(zone))).map(area);
        const left = Math.min(...areas.map(a => a.left)) - 0.01;
        const top = Math.min(...areas.map(a => a.top)) - 0.01;
        const right = Math.max(...areas.map(a => a.right)) + 0.01;
        const bottom = Math.max(...areas.map(a => a.bottom)) + 0.01;
        const members = zones.filter(zone => {
            const a = area(zone);
            return a.left >= left && a.top >= top && a.right <= right && a.bottom <= bottom;
        });
        const numbers = members.map(zone => zone.zoneNumber).sort((a, b) => a - b);
        const first = numbers[0];
        const last = numbers[numbers.length - 1];
        const isRange = numbers.length > 2 && last - first === numbers.length - 1;
        return {
            "icon": arrow,
            "text": isRange ? qsTr("Zones %1 to %2", "@info:status the window fills these zones").arg(first).arg(last) : qsTr("Zones %1", "@info:status the window fills these zones, a list of numbers").arg(numbers.join(", ")),
            "picked": members.map(id)
        };
    }

    /// The ids of @p ids in the spelling that the entries of `zones` use, for
    /// the picture. An id that has no entry is left out.

    function pick(ids: list<string>): var {
        const wanted = ids.map(id => normalizeUuid(id));
        return (zones ?? []).map(zone => String(zone.zoneId || zone.id || "")).filter(id => id !== "" && wanted.includes(normalizeUuid(id)));
    }

    /// The arrow for the direction in the reason. A move to a different screen
    /// or desktop has a prefix: "screen:left".
    function directionIcon(): string {
        switch (reason.slice(reason.lastIndexOf(":") + 1)) {
        case "left":
            return "arrowLeft";
        case "up":
            return "arrowUp";
        case "down":
            return "arrowDown";
        case "right":
            return "arrowRight";
        default:
            return "zones";
        }
    }

    // Helper function to normalize UUID format for comparison
    // Handles both "{uuid}" and "uuid" formats by stripping braces
    function normalizeUuid(uuid: string): string {
        if (!uuid)
            return "";

        const s = String(uuid);
        // Remove leading/trailing braces if present
        if (s.startsWith("{") && s.endsWith("}"))
            return s.substring(1, s.length - 1).toLowerCase();

        return s.toLowerCase();
    }

    // The strip entry of @p zoneId: the zone map with a column, or null on a
    // zone layout and for an id the map does not hold.
    function stripEntry(zoneId: string): var {
        if (!zoneId || !zones || zones.length === 0)
            return null;

        const normalizedTarget = normalizeUuid(zoneId);
        for (let i = 0; i < zones.length; i++) {
            const zone = zones[i];
            if (normalizeUuid(zone.zoneId || zone.id || "") !== normalizedTarget)
                continue;
            return zone.columnNumber > 0 && zone.columnCount >= zone.columnNumber ? zone : null;
        }
        return null;
    }

    // The 1-based column of @p zoneId on a scrolling strip, 0 when it has none.
    function getColumnNumber(zoneId: string): int {
        const entry = stripEntry(zoneId);
        return entry ? entry.columnNumber : 0;
    }

    // The number of columns of the strip that holds @p zoneId, 0 when it has none.
    function getColumnCount(zoneId: string): int {
        const entry = stripEntry(zoneId);
        return entry ? entry.columnCount : 0;
    }

    // The 1-based first column of the linked group of @p zoneId's column on a
    // scrolling strip, its own column when it stands alone, 0 when it has none.
    function getGroupColumnNumber(zoneId: string): int {
        const entry = stripEntry(zoneId);
        return entry && entry.groupColumnNumber > 0 ? entry.groupColumnNumber : (entry ? entry.columnNumber : 0);
    }

    // Helper function to get zone number from zone ID
    function getZoneNumber(zoneId: string): int {
        if (!zoneId || !zones || zones.length === 0)
            return -1;

        const normalizedTarget = normalizeUuid(zoneId);
        for (let i = 0; i < zones.length; i++) {
            const zone = zones[i];
            const id = zone.zoneId || zone.id || "";
            // Compare normalized UUIDs to handle format differences.
            // -1 (drop the number) when the record carries no zoneNumber:
            // both live producers stamp a positive one, and inventing a
            // display number from the array index would silently announce a
            // WRONG number if a producer ever stopped stamping the field
            // (zone identity is ids, never indices).
            if (normalizeUuid(id) === normalizedTarget)
                return zone.zoneNumber > 0 ? zone.zoneNumber : -1;
        }
        return -1;
    }
}
