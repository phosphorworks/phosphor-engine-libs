// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.animation
import Phosphor.Components as Components
import Phosphor.Design

/**
 * One zone of the zone overlay: its fill, its border and its number. The
 * colors, the border and the font of the number are settings of the user.
 */
Item {
    id: zoneItem

    property int zoneNumber: 1
    property bool isHighlighted: false
    property bool showNumber: true
    property color highlightColor: Components.ZoneColorDefaults.activeZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.inactiveZoneColor
    property color borderColor: Components.ZoneColorDefaults.zoneBorderColor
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

    Accessible.role: Accessible.Graphic
    Accessible.name: qsTr("Zone %1").arg(zoneNumber)

    Rectangle {
        anchors.fill: parent
        radius: zoneItem.borderRadius
        // The opacity setting is the only alpha of the fill, as in the shader
        // overlay (FillA in overlay_data.cpp).
        color: {
            const base = zoneItem.isHighlighted ? zoneItem.highlightColor : zoneItem.inactiveColor;
            return Qt.rgba(base.r, base.g, base.b, 1);
        }
        opacity: zoneItem.isHighlighted ? zoneItem.activeOpacity : zoneItem.inactiveOpacity

        Behavior on color {
            PhosphorMotionAnimation {
                profile: "widget.zoneHighlight"
            }
        }

        Behavior on opacity {
            PhosphorMotionAnimation {
                profile: "widget.zoneHighlight"
            }
        }
    }

    // The border is apart from the fill, so that the opacity of the fill does
    // not make the border weak. A zone that gets the window has an edge in the
    // highlight color.
    Rectangle {
        anchors.fill: parent
        radius: zoneItem.borderRadius
        color: "transparent"
        border.width: zoneItem.isHighlighted && zoneItem.borderWidth > 0 ? Math.max(Metrics.focusWidth, zoneItem.borderWidth) : zoneItem.borderWidth
        border.color: zoneItem.isHighlighted ? Qt.alpha(zoneItem.highlightColor, 1) : zoneItem.borderColor

        Behavior on border.color {
            PhosphorMotionAnimation {
                profile: "widget.zoneHighlight"
            }
        }
    }

    Text {
        anchors.centerIn: parent
        visible: zoneItem.showNumber && zoneItem.width >= 48 && zoneItem.height >= 48
        text: zoneItem.zoneNumber
        textFormat: Text.PlainText
        // The size of ZoneFrame in the design system, times the setting.
        font.pixelSize: Math.max(Metrics.textHeading, Math.min(64, Math.min(zoneItem.width, zoneItem.height) * 0.22)) * zoneItem.fontSizeScale
        font.weight: zoneItem.fontWeight
        font.italic: zoneItem.fontItalic
        font.underline: zoneItem.fontUnderline
        font.strikeout: zoneItem.fontStrikeout
        font.family: zoneItem.fontFamily || Metrics.fontMono
        color: zoneItem.labelFontColor
        opacity: zoneItem.isHighlighted ? 1 : 0.7
        Accessible.ignored: true

        Behavior on opacity {
            PhosphorMotionAnimation {
                profile: "widget.zoneHighlight"
            }
        }
    }
}
