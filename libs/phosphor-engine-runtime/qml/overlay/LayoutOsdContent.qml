// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Components as Components
import Phosphor.Design

/**
 * The layout display: the picture of a layout and its name. The picture shows
 * the kind of the layout, so no text names the kind.
 *
 * C++ writes the data on the slot of PassiveOverlayShell, and the shell binds
 * it to these properties. SurfaceAnimator owns the show and hide motion.
 */
OsdCard {
    id: root

    property string layoutName
    property var zones: []
    // Data of a tiling algorithm.
    property bool showMasterDot: false
    property int masterCount: 1
    property bool producesOverlappingZones: false
    property string zoneNumberDisplay: "all"
    /// "none" for a layout, "horizontal" or "vertical" for the strip of a
    /// scrolling screen. The arrows of the picture then show its direction.
    property string stripAxisHint: "none"
    /// Why a strip has nothing to show. A screen reader reads it. The picture
    /// shows the icon of a strip in its place.
    property string stripEmptyCaption
    // The bounds are symmetric about 1:1, so that a turned ultrawide screen
    // keeps its shape.
    property real screenAspectRatio: 16 / 9
    property string aspectRatioClass: "any"
    readonly property real previewAspectRatio: {
        switch (aspectRatioClass) {
        case "standard":
            return 16 / 9;
        case "ultrawide":
            return 21 / 9;
        case "super-ultrawide":
            return 32 / 9;
        case "portrait":
            return 9 / 16;
        default:
            return Math.max(0.25, Math.min(4, screenAspectRatio));
        }
    }
    // The zone colors and the font of the zone numbers are settings of the
    // user. The overlay service resolves them.
    property color highlightColor: Components.ZoneColorDefaults.previewActiveZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.previewInactiveZoneColor
    property color borderColor: Components.ZoneColorDefaults.previewZoneBorderColor
    property real inactiveOpacity: 1
    property string fontFamily
    property real fontSizeScale: 1
    property int fontWeight: Metrics.weightStrong
    property bool fontItalic: false
    property bool fontUnderline: false
    property bool fontStrikeout: false
    property bool locked: false

    readonly property bool _emptyStrip: stripEmptyCaption !== ""

    pictured: true
    iconName: locked ? "lock" : ""
    text: layoutName
    Accessible.name: _emptyStrip ? qsTr("%1, %2", "accessible name of the scrolling strip OSD when the strip is empty; %1 is the card name, %2 the reason").arg(layoutName).arg(stripEmptyCaption) : locked ? qsTr("%1 (Locked)").arg(layoutName) : layoutName

    Rectangle {
        id: well

        // The height of a screen in portrait is the limit. A shape that is
        // still narrower gets a narrower picture.
        readonly property real fullWidth: 232

        height: Math.round(Math.min(fullWidth / root.previewAspectRatio, fullWidth * 16 / 9))
        width: Math.round(height * root.previewAspectRatio)
        radius: Metrics.radiusControl
        color: Theme.desktop

        Components.ZonePreview {
            anchors.fill: parent
            anchors.margins: Metrics.space4
            visible: !root._emptyStrip
            // A zone smaller than minZoneSize is drawn at that size and can
            // reach past the picture.
            clip: true
            zones: root.zones
            stripAxisHint: root.stripAxisHint
            stripAxisHintColor: Theme.text
            highlightColor: root.highlightColor
            inactiveColor: root.inactiveColor
            borderColor: root.borderColor
            zonePadding: Metrics.space4
            edgeGap: 0
            // ZonePreview shows no number in a zone below 16 pixels.
            minZoneSize: 16
            producesOverlappingZones: root.producesOverlappingZones
            zoneNumberDisplay: root.zoneNumberDisplay
            inactiveOpacity: root.inactiveOpacity
            fontFamily: root.fontFamily || Metrics.fontMono
            fontSizeScale: root.fontSizeScale
            fontWeight: root.fontWeight
            fontItalic: root.fontItalic
            fontUnderline: root.fontUnderline
            fontStrikeout: root.fontStrikeout
            showMasterDot: root.showMasterDot
            masterCount: root.masterCount
            animationDuration: Motion.fadeFast
        }

        Icon {
            anchors.centerIn: parent
            visible: root._emptyStrip
            rotation: root.stripAxisHint === "vertical" ? 90 : 0
            name: "scrolling"
            size: Metrics.iconLarge
            color: Theme.muted
            opacity: 0.5
        }
    }
}
