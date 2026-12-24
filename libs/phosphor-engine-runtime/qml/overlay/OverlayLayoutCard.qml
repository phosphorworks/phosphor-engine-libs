// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Components as Components
import Phosphor.Design

/**
 * One layout in the layout picker or in the zone selector: the card of the
 * design system with the zones in the colors of the user.
 *
 * The card shows a picture, the full name and a check on the current layout.
 * The picture shows the kind of the layout and its shape. `shapeName` is the
 * chip of a layout for another shape of screen, for a list that shows it.
 *
 * The card draws the picture with ZonePreview and not with the preview of
 * LayoutCard, for two reasons. The zone colors and the font of the numbers are
 * settings of the user. The zone selector also finds the zone below the
 * pointer by the geometry of the ZonePreview delegates (see selector.cpp).
 */
LayoutCard {
    id: card

    /// The layout map of the overlay service.
    required property var layout
    /// The zone below the pointer, or -1.
    property int selectedZone: -1
    /// A name of Phosphor.Design's Icons for a card that has no zones.
    property string placeholderIcon: ""
    /// "none", "horizontal" or "vertical", see ZonePreview.
    property string stripAxisHint: "none"
    property real zoneGap: Metrics.space4
    property int minZoneSize: 8
    property color highlightColor: Components.ZoneColorDefaults.previewActiveZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.previewInactiveZoneColor
    property color borderColor: Components.ZoneColorDefaults.previewZoneBorderColor
    property real activeOpacity: 0.3
    property real inactiveOpacity: 1
    property string fontFamily: ""
    property real fontSizeScale: 1
    property int fontWeight: Metrics.weightStrong
    property bool fontItalic: false
    property bool fontUnderline: false
    property bool fontStrikeout: false

    /// The shape of a layout that is for another shape of screen, such as "21:9". Else empty.
    readonly property string shapeName: !_otherShape ? "" : ({
            "standard": "16:9",
            "ultrawide": "21:9",
            "super-ultrawide": "32:9",
            "portrait": "9:16"
        })[layout.aspectRatioClass] ?? ""

    // A class is a range of shapes, so the engine compares them (`recommended`).
    readonly property bool _otherShape: layout.recommended === false && (layout.aspectRatioClass || "any") !== "any"
    readonly property bool _dim: !enabled || locked
    // A layout for a different shape of screen keeps its shape in the picture.
    readonly property real _layoutRatio: {
        switch (layout.aspectRatioClass) {
        case "standard":
            return 16 / 9;
        case "ultrawide":
            return 21 / 9;
        case "super-ultrawide":
            return 32 / 9;
        case "portrait":
            return 9 / 16;
        default:
            return ratio;
        }
    }

    text: layout.displayName || ""
    focusPolicy: Qt.NoFocus
    Accessible.name: chip === "" ? text : qsTr("%1, %2", "layout card: name, shape of screen").arg(text).arg(chip)

    // The place of the picture in LayoutCard.
    Item {
        id: well

        x: Metrics.space10
        y: Metrics.space10
        z: 1
        width: card.previewWidth
        height: Math.round(card.previewWidth / card.ratio)

        Components.ZonePreview {
            readonly property real roomWidth: well.width - 2 * Metrics.space2
            readonly property real roomHeight: well.height - 2 * Metrics.space2
            // Only a layout for another shape of screen keeps its shape here. The others fill the room.
            readonly property bool ownShape: card._otherShape

            anchors.centerIn: parent
            width: ownShape ? Math.round(Math.min(roomWidth, roomHeight * card._layoutRatio)) : roomWidth
            height: ownShape ? Math.round(Math.min(roomHeight, roomWidth / card._layoutRatio)) : roomHeight
            visible: card.placeholderIcon === ""
            opacity: card._dim ? Theme.disabled : 1
            zones: card.layout.zones || []
            selectedZoneIndex: card.selectedZone
            showMasterDot: card.layout.isAutotile === true && card.layout.supportsMasterCount === true
            producesOverlappingZones: card.layout.producesOverlappingZones === true
            zoneNumberDisplay: card.layout.zoneNumberDisplay || "all"
            stripAxisHint: card.stripAxisHint
            stripAxisHintColor: Theme.text
            zonePadding: card.zoneGap
            edgeGap: Metrics.space2
            minZoneSize: card.minZoneSize
            highlightColor: card.highlightColor
            inactiveColor: card.inactiveColor
            borderColor: card.borderColor
            activeOpacity: card.activeOpacity
            inactiveOpacity: card.inactiveOpacity
            fontFamily: card.fontFamily || Metrics.fontMono
            fontSizeScale: card.fontSizeScale
            fontWeight: card.fontWeight
            fontItalic: card.fontItalic
            fontUnderline: card.fontUnderline
            fontStrikeout: card.fontStrikeout
        }

        Icon {
            anchors.centerIn: parent
            visible: card.locked || card.placeholderIcon !== ""
            name: card.locked ? "lock" : card.placeholderIcon
            size: Metrics.iconLarge
            color: card.locked ? Theme.text : Theme.muted
        }
    }
}
