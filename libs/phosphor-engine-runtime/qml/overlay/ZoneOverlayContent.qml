// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.animation
import Phosphor.Components as Components
import Phosphor.Design

/**
 * Zone overlay content body — Item version of the legacy ZoneOverlay.qml,
 * hosted inside the unified PassiveOverlayShell's mainOverlay slot when
 * the screen is using the rectangle-based (non-shader) overlay path.
 */
Item {
    id: root

    property var zones: []
    property string highlightedZoneId: ""
    property var highlightedZoneIds: []
    property bool showNumbers: true
    property var previewZones: []
    property color highlightColor: Components.ZoneColorDefaults.activeZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.inactiveZoneColor
    property color borderColor: Components.ZoneColorDefaults.zoneBorderColor
    /// The fill and the edge of a zone in the picture of the preview mode.
    property color pictureInactiveColor: Components.ZoneColorDefaults.previewInactiveZoneColor
    property color pictureBorderColor: Components.ZoneColorDefaults.previewZoneBorderColor
    property color labelFontColor: Theme.text
    property string fontFamily: ""
    property real fontSizeScale: 1
    property int fontWeight: Metrics.weightStrong
    property bool fontItalic: false
    property bool fontUnderline: false
    property bool fontStrikeout: false
    property real activeOpacity: 0.3
    property real inactiveOpacity: 0.45
    property int borderWidth: Metrics.lineWidth
    property int borderRadius: Metrics.radiusCard
    property bool _idled: false
    /// The zones of the picture. A zone has its place on the screen in pixels, and the picture needs the relative one.
    readonly property var _pictureZones: (previewZones || []).map(zone => Object.assign({}, zone, zone.relativeGeometry))

    function flash() {
        flashAnimation.start();
    }

    function hasCustomColors(zoneData) {
        var v = zoneData.useCustomColors;
        return v === true || v === 1 || (typeof v === "string" && v.toLowerCase() === "true");
    }

    function isZoneHighlighted(zoneData) {
        // isHighlighted is C++-guaranteed bool: overlay_data.cpp writes
        // zone->isHighlighted() and patchZonesWithHighlight() re-stamps it
        // as a real bool on every slot push, so raw truthiness (unlike the
        // strict useCustomColors contract) is safe here. Mirrored in
        // RenderNodeOverlayContent.isZoneHighlighted().
        if (zoneData.isHighlighted)
            return true;

        if (!zoneData.id)
            return false;

        if (zoneData.id === highlightedZoneId)
            return true;

        for (var i = 0; i < highlightedZoneIds.length; i++) {
            if (highlightedZoneIds[i] === zoneData.id)
                return true;
        }
        return false;
    }

    anchors.fill: parent

    Item {
        id: content

        anchors.fill: parent
        visible: !root._idled

        Text {
            anchors.centerIn: parent
            visible: root.zones.length === 0
            text: qsTr("This layout has no zones.")
            textFormat: Text.PlainText
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textHeading
            font.weight: Metrics.weightBody
        }

        Repeater {
            // The model is the number of zones, not the list. The daemon writes
            // a new `zones` list on every highlight change, and a new list as
            // the model makes the Repeater destroy and create every delegate.
            // A new delegate starts at its end values, so the highlight
            // Behaviors in ZoneItem never run. With the count as the model,
            // each delegate stays while the count stays, and reads its zone
            // from the list by index.
            model: root.zones.length

            delegate: Loader {
                required property int index
                readonly property var modelData: root.zones[index] ?? ({})

                x: modelData.x !== undefined ? modelData.x : 0
                y: modelData.y !== undefined ? modelData.y : 0
                width: modelData.width !== undefined ? modelData.width : 0
                height: modelData.height !== undefined ? modelData.height : 0
                sourceComponent: (modelData.overlayDisplayMode === 1) ? layoutPreviewComponent : zoneRectComponent
            }
        }

        Component {
            id: zoneRectComponent

            ZoneItem {
                property var modelData: parent ? parent.modelData : ({})
                property int zoneIndex: parent ? parent.index : 0
                property bool useCustom: root.hasCustomColors(modelData)

                anchors.fill: parent
                zoneNumber: modelData.zoneNumber || (zoneIndex + 1)
                isHighlighted: root.isZoneHighlighted(modelData)
                showNumber: root.showNumbers
                highlightColor: (useCustom && modelData.highlightColor) ? modelData.highlightColor : root.highlightColor
                inactiveColor: (useCustom && modelData.inactiveColor) ? modelData.inactiveColor : root.inactiveColor
                borderColor: (useCustom && modelData.borderColor) ? modelData.borderColor : root.borderColor
                labelFontColor: root.labelFontColor
                fontFamily: root.fontFamily
                fontSizeScale: root.fontSizeScale
                fontWeight: root.fontWeight
                fontItalic: root.fontItalic
                fontUnderline: root.fontUnderline
                fontStrikeout: root.fontStrikeout
                activeOpacity: (useCustom && modelData.activeOpacity !== undefined) ? modelData.activeOpacity : root.activeOpacity
                inactiveOpacity: (useCustom && modelData.inactiveOpacity !== undefined) ? modelData.inactiveOpacity : root.inactiveOpacity
                borderWidth: (useCustom && modelData.borderWidth !== undefined) ? modelData.borderWidth : root.borderWidth
                borderRadius: (useCustom && modelData.borderRadius !== undefined) ? modelData.borderRadius : root.borderRadius
            }
        }

        Component {
            id: layoutPreviewComponent

            Item {
                property var modelData: parent ? parent.modelData : ({})
                property int zoneIndex: parent ? parent.index : 0

                anchors.fill: parent

                Item {
                    id: previewContainer

                    property real previewWidth: Math.min(parent.width * 0.6, 120)
                    property real screenAspect: (root.width > 0 && root.height > 0) ? (root.width / root.height) : (16 / 9)
                    property real previewHeight: previewWidth / screenAspect

                    anchors.centerIn: parent
                    width: previewWidth
                    height: previewHeight

                    Rectangle {
                        objectName: "previewCard"
                        /// True while the host draws a blur behind the card. Only the host writes it.
                        property bool backdropBlurred: false

                        anchors.fill: parent
                        anchors.margins: -Metrics.space6
                        radius: Metrics.radiusControl
                        color: backdropBlurred ? Theme.shellSurface : Theme.surface
                        border.color: Theme.line
                        border.width: Metrics.lineWidth
                    }

                    Components.ZonePreview {
                        anchors.fill: parent
                        zones: root._pictureZones
                        // Only the zone below the pointer has the accent color, in its own picture.
                        selectedZoneIndex: root.isZoneHighlighted(modelData) ? zoneIndex : -1
                        showZoneNumbers: root.showNumbers
                        zonePadding: Metrics.space4
                        edgeGap: 0
                        minZoneSize: 8
                        activeOpacity: root.activeOpacity
                        inactiveOpacity: 1
                        highlightColor: root.highlightColor
                        inactiveColor: root.pictureInactiveColor
                        borderColor: root.pictureBorderColor
                        labelFontColor: root.labelFontColor
                        fontFamily: root.fontFamily
                        fontSizeScale: root.fontSizeScale
                        fontWeight: root.fontWeight
                        fontItalic: root.fontItalic
                        fontUnderline: root.fontUnderline
                        fontStrikeout: root.fontStrikeout
                    }
                }
            }
        }

        Rectangle {
            id: flashOverlay

            anchors.fill: parent
            color: root.highlightColor
            opacity: 0
            visible: opacity > 0

            SequentialAnimation {
                id: flashAnimation

                PhosphorMotionAnimation {
                    target: flashOverlay
                    properties: "opacity"
                    from: 0.3
                    to: 0
                    profile: "widget.zoneOverlayFlash"
                }
            }
        }
    }
}
