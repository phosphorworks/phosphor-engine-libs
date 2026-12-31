// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Spatial monitor scope selector.
 *
 * Draws the connected outputs as proportional rectangles in their real
 * screen-space arrangement (using each screen's x/y/width/height), plus an
 * optional "All Monitors" chip. Clicking a monitor emits screenPicked(name);
 * the "All Monitors" chip emits screenPicked("").
 *
 * The selected output highlights in the accent color; any output carrying
 * overrides shows a corner dot (polled via `overrides`). Labels lead with the
 * connector name (DP-2), with the full display label (vendor + model, or
 * resolution) in a tooltip when known.
 */
Item {
    id: root

    // Backing object. It must expose: `scopeScreenName` (string), `screens`
    // (variant list), `physicalScreenId(name)` and `physicalScreenResolution(id)`
    // (Q_INVOKABLE), plus the `screensChanged` signal the override-dot refresh
    // below relies on. The `scope` part of a per-monitor page (MonitorScope)
    // satisfies all of these.
    required property var appSettings
    // When true, collapse virtual screens ("id/vs:0") to their physical
    // parent, because per-monitor settings groups always scope by physical output.
    property bool physicalOnly: true
    // The overrides part of the page's domain (PerScreenOverrides) and the
    // section of the card: the dot of a screen shows
    // overrides.hasOverrides(screen, overridesSection). Without it, there are
    // no override dots.
    property QtObject overrides: null
    property string overridesSection: ""

    // Current selection, for the highlight. The default tracks the shared scope
    // for the chip-popover use; monitor-subject hosts (Monitor State, Virtual
    // Screens) rebind this to their own local target, retiring the default.
    property string selectedScreenName: appSettings.scopeScreenName
    // Show the "All Monitors" chip. Off for monitor-subject pickers that always
    // require a specific output (Monitor State, Virtual Screens).
    property bool showAll: true
    // Emitted when the user picks a tile ("" = All Monitors). The host decides
    // what to do with it (write the shared scope, or a local target).
    // DisplayMap itself writes nothing.
    signal screenPicked(string name)
    readonly property bool isPerScreen: selectedScreenName !== ""

    // ── Screen list (physical-collapsed copy of the raw screens payload) ──
    readonly property var _filteredScreens: {
        const all = appSettings.screens || [];
        if (!physicalOnly)
            return all;
        const seen = {};
        const result = [];
        for (let i = 0; i < all.length; i++) {
            const name = all[i].name || "";
            const physId = appSettings.physicalScreenId(name);
            if (!physId || seen[physId])
                continue;
            seen[physId] = true;
            const entry = {};
            for (const key in all[i])
                entry[key] = all[i][key];
            entry["name"] = physId;
            if (all[i].isVirtualScreen) {
                delete entry["isVirtualScreen"];
                delete entry["virtualIndex"];
                delete entry["virtualDisplayName"];
                delete entry["displayLabel"];
                delete entry["resolution"];
                const physRes = appSettings.physicalScreenResolution(physId);
                if (physRes.width > 0 && physRes.height > 0) {
                    entry["width"] = physRes.width;
                    entry["height"] = physRes.height;
                    entry["resolution"] = physRes.width + "\u00d7" + physRes.height;
                } else {
                    delete entry["width"];
                    delete entry["height"];
                }
                const vendorModel = [entry["manufacturer"], entry["model"]].filter(Boolean).join(" ");
                if (vendorModel) {
                    let rebuilt = vendorModel + (entry["resolution"] ? " (" + entry["resolution"] + ")" : "");
                    if (entry["connectorName"])
                        rebuilt += " \u00b7 " + entry["connectorName"];
                    entry["displayLabel"] = rebuilt;
                }
            }
            result.push(entry);
        }
        return result;
    }

    // ── Proportional layout maths ──
    readonly property real _mapHeight: 76
    readonly property real _maxMapWidth: 468
    readonly property var _tileRects: {
        const s = _filteredScreens;
        const n = s.length;
        if (n === 0)
            return [];

        let haveGeo = true;
        for (let i = 0; i < n; i++) {
            if (!(s[i].width > 0 && s[i].height > 0)) {
                haveGeo = false;
                break;
            }
        }

        if (haveGeo) {
            let minX = s[0].x;
            let minY = s[0].y;
            let maxX = s[0].x + s[0].width;
            let maxY = s[0].y + s[0].height;
            for (let j = 1; j < n; j++) {
                minX = Math.min(minX, s[j].x);
                minY = Math.min(minY, s[j].y);
                maxX = Math.max(maxX, s[j].x + s[j].width);
                maxY = Math.max(maxY, s[j].y + s[j].height);
            }
            const bw = maxX - minX;
            const bh = maxY - minY;
            if (bw > 0 && bh > 0) {
                let scale = _mapHeight / bh;
                if (bw * scale > _maxMapWidth)
                    scale = _maxMapWidth / bw;
                const rects = [];
                for (let k = 0; k < n; k++)
                    rects.push({
                        "x": (s[k].x - minX) * scale,
                        "y": (s[k].y - minY) * scale,
                        "w": s[k].width * scale,
                        "h": s[k].height * scale
                    });
                return rects;
            }
        }

        // Fallback: equal 16:9 tiles in a row.
        const tileH = _mapHeight;
        const tileW = Math.round(tileH * 16 / 9);
        const gap = Metrics.space4;
        const fb = [];
        for (let m = 0; m < n; m++)
            fb.push({
                "x": m * (tileW + gap),
                "y": 0,
                "w": tileW,
                "h": tileH
            });
        return fb;
    }
    readonly property real _contentW: {
        const r = _tileRects;
        let w = 0;
        for (let i = 0; i < r.length; i++)
            w = Math.max(w, r[i].x + r[i].w);
        return w;
    }
    readonly property real _contentH: {
        const r = _tileRects;
        let h = 0;
        for (let i = 0; i < r.length; i++)
            h = Math.max(h, r[i].y + r[i].h);
        return h;
    }

    // ── Override presence per screen (name -> bool) ──
    property var _overrides: ({})
    property bool _settled: false
    function _refreshOverrides() {
        if (overrides === null || !physicalOnly) {
            _overrides = {};
            return;
        }
        const s = _filteredScreens;
        const map = {};
        for (let i = 0; i < s.length; i++)
            map[s[i].name] = overrides.hasOverrides(s[i].name, overridesSection) === true;
        _overrides = map;
    }
    Component.onCompleted: {
        _refreshOverrides();
        Qt.callLater(() => {
            if (root)
                root._settled = true;
        });
    }
    onOverridesChanged: _refreshOverrides()
    onOverridesSectionChanged: _refreshOverrides()
    onPhysicalOnlyChanged: _refreshOverrides()

    implicitWidth: scopeRow.implicitWidth
    implicitHeight: scopeRow.implicitHeight

    Connections {
        target: root.overrides
        function onChanged() {
            root._refreshOverrides();
        }
    }

    Connections {
        target: root.appSettings
        function onScreensChanged() {
            root._refreshOverrides();
        }
    }

    Row {
        id: scopeRow

        anchors.horizontalCenter: parent.horizontalCenter
        spacing: Metrics.space12

        // "All Monitors" chip, the resting default when showAll is true.
        T.AbstractButton {
            id: allButton

            objectName: "displayMapAllMonitors"
            visible: root.showAll
            width: visible ? allContent.implicitWidth + 2 * Metrics.space16 : 0
            height: Math.max(root._contentH, root._mapHeight)
            anchors.verticalCenter: parent.verticalCenter
            hoverEnabled: true
            checked: !root.isPerScreen
            Accessible.role: Accessible.RadioButton
            Accessible.name: PlacementI18n.i18n("All Monitors")
            Accessible.checked: !root.isPerScreen
            Keys.onReturnPressed: root.screenPicked("")
            Keys.onEnterPressed: root.screenPicked("")
            onClicked: root.screenPicked("")

            background: Rectangle {
                radius: Metrics.radiusControl
                color: !root.isPerScreen ? Theme.tint(Theme.accent, 0.16) : allButton.hovered ? Theme.track : Theme.field
                border.width: !root.isPerScreen ? Metrics.focusWidth : Metrics.lineWidth
                border.color: !root.isPerScreen ? Theme.accent : Theme.line

                Behavior on color {
                    enabled: root._settled
                    Tint {}
                }
                Behavior on border.color {
                    enabled: root._settled
                    Tint {}
                }

                FocusRing {
                    target: allButton
                    around: parent.radius
                }
            }

            contentItem: Item {
                Column {
                    id: allContent

                    anchors.centerIn: parent
                    spacing: Metrics.space4

                    Icon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        name: "screen"
                        size: Metrics.iconSize
                        color: !root.isPerScreen ? Theme.text : Theme.muted
                    }

                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: PlacementI18n.i18n("All Monitors")
                        textFormat: Text.PlainText
                        color: !root.isPerScreen ? Theme.text : Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightStrong
                    }
                }
            }
        }

        // Proportional monitor map.
        Item {
            id: mapCanvas

            objectName: "displayMapCanvas"
            anchors.verticalCenter: parent.verticalCenter
            width: root._contentW
            height: root._contentH
            implicitWidth: root._contentW
            implicitHeight: root._contentH

            Repeater {
                id: tileRepeater

                model: root._filteredScreens

                delegate: T.AbstractButton {
                    id: tile

                    required property var modelData
                    required property int index
                    readonly property string screenName: modelData.name || ""
                    readonly property bool isSelected: root.selectedScreenName === screenName
                    readonly property bool hasOverride: root._overrides[screenName] === true
                    readonly property var rect: root._tileRects[index] || {
                        "x": 0,
                        "y": 0,
                        "w": 0,
                        "h": 0
                    }
                    readonly property string tipText: {
                        const parts = [];
                        if (tile.modelData.displayLabel)
                            parts.push(tile.modelData.displayLabel);
                        else if (tile.modelData.resolution)
                            parts.push(tile.modelData.resolution);
                        return parts.join("\n");
                    }

                    objectName: "displayMapTile_" + index
                    x: Math.round(rect.x) + Metrics.space2
                    y: Math.round(rect.y) + Metrics.space2
                    width: Math.max(24, Math.round(rect.w) - 2 * Metrics.space2)
                    height: Math.max(24, Math.round(rect.h) - 2 * Metrics.space2)
                    hoverEnabled: true
                    checked: isSelected
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: connectorLabel.text || PlacementI18n.i18n("Unknown monitor")
                    Accessible.checked: tile.isSelected
                    Keys.onReturnPressed: root.screenPicked(tile.screenName)
                    Keys.onEnterPressed: root.screenPicked(tile.screenName)
                    onClicked: root.screenPicked(tile.screenName)

                    background: Rectangle {
                        radius: Metrics.radiusControl
                        color: tile.isSelected ? Theme.tint(Theme.accent, 0.16) : tile.hovered ? Theme.track : Theme.field
                        border.width: tile.isSelected ? Metrics.focusWidth : Metrics.lineWidth
                        border.color: tile.isSelected ? Theme.accent : Theme.line

                        Behavior on color {
                            enabled: root._settled
                            Tint {}
                        }
                        Behavior on border.color {
                            enabled: root._settled
                            Tint {}
                        }

                        FocusRing {
                            target: tile
                            around: parent.radius
                        }
                    }

                    contentItem: Item {
                        // Primary badge.
                        Rectangle {
                            id: primaryBadge

                            visible: Boolean(tile.modelData.isPrimary) && tile.width >= implicitWidth + Metrics.space8
                            x: Metrics.space4
                            y: Metrics.space4
                            implicitWidth: primaryLabel.implicitWidth + Metrics.space8
                            implicitHeight: primaryLabel.implicitHeight + Metrics.space2
                            width: implicitWidth
                            height: implicitHeight
                            radius: height / 2
                            color: Theme.tint(Theme.accent, 0.22)

                            Text {
                                id: primaryLabel

                                anchors.centerIn: parent
                                text: PlacementI18n.i18nc("@label primary monitor badge", "Primary")
                                textFormat: Text.PlainText
                                color: Theme.text
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textCaption
                                font.weight: Metrics.weightStrong
                            }
                        }

                        // Override marker.
                        Rectangle {
                            visible: tile.hasOverride
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: Metrics.space4
                            width: Metrics.space8
                            height: Metrics.space8
                            radius: width / 2
                            color: Theme.accent
                            border.width: Metrics.lineWidth
                            border.color: Theme.card
                        }

                        // Connector-first label (DP-2); vendor + resolution in tooltip.
                        Text {
                            id: connectorLabel

                            x: Metrics.space4
                            y: primaryBadge.visible ? Math.max((parent.height - height) / 2, primaryBadge.y + primaryBadge.height + Metrics.space2) : (parent.height - height) / 2
                            width: Math.max(0, parent.width - 2 * Metrics.space4)
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            text: tile.modelData.connectorName || tile.modelData.displayLabel || tile.modelData.name || ""
                            textFormat: Text.PlainText
                            color: tile.isSelected ? Theme.text : Theme.muted
                            font.family: Metrics.fontMono
                            font.pixelSize: Metrics.textLabel
                            font.weight: tile.isSelected ? Metrics.weightStrongMono : Metrics.weightBody
                        }
                    }

                    T.ToolTip {
                        objectName: "displayMapTileToolTip_" + tile.index
                        visible: tile.hovered && tile.tipText !== ""
                        delay: 500
                        text: tile.tipText
                        implicitWidth: Math.max(implicitBackgroundWidth + leftInset + rightInset, implicitContentWidth + leftPadding + rightPadding)
                        implicitHeight: Math.max(implicitBackgroundHeight + topInset + bottomInset, implicitContentHeight + topPadding + bottomPadding)
                        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent | T.Popup.CloseOnReleaseOutsideParent
                        x: (tile.width - implicitWidth) / 2
                        y: -implicitHeight - Metrics.space6
                        margins: Metrics.space6
                        padding: Metrics.space6
                        horizontalPadding: Metrics.space10

                        contentItem: Text {
                            text: tile.tipText
                            textFormat: Text.PlainText
                            color: Theme.text
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textLabel
                            font.weight: Metrics.weightBody
                            wrapMode: Text.Wrap
                        }

                        background: Rectangle {
                            radius: Metrics.radiusControl - 2
                            color: Theme.track
                            border.width: Metrics.lineWidth
                            border.color: Theme.line
                        }
                    }
                }
            }
        }
    }
}
