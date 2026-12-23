// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Components as Components
import Phosphor.Design

/**
 * One column of the strip in the zone selector: its windows at the scale of
 * the preview, or a band of tabs above one window.
 *
 * The extent of a card along the strip is the share of its column. The same
 * formula is in stripCardPreviewWidth (ZoneSelectorLayout.h), which sizes the
 * popup, and in ZoneSelectorContent.qml, which places the line between two
 * columns. Change the three together.
 *
 * The card has no pointer handler. C++ (selector_strip.cpp) finds the cards by
 * `objectName` and `index`, reads their geometry and writes the target.
 *
 * The data of a window always has x, y, width, height and activeTab
 * (stripcardserialize.cpp). They are along and across the column, and this
 * card is the one place that turns them for a vertical strip.
 */
Item {
    id: card

    objectName: "stripColumnCard"

    required property var modelData
    required property int index

    property int previewWidth: 180
    property int previewHeight: 101
    property int zonePadding: 1
    property color highlightColor: Components.ZoneColorDefaults.previewActiveZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.previewInactiveZoneColor
    property color zoneBorderColor: Components.ZoneColorDefaults.previewZoneBorderColor
    property real activeOpacity: 0.3
    property real inactiveOpacity: 1
    property bool verticalAxis: false
    /// The part of the card that gets the window: -1 for none, 0 for a place
    /// before the windows, 1 for a place after them, 2 for a new tab.
    property int selectedHalf: -1

    readonly property int gap: Math.max(Metrics.space2, zonePadding)
    readonly property bool isTabbed: modelData.tabbed === true
    readonly property bool isActiveColumn: modelData.active === true
    readonly property bool isLinkedColumn: (modelData.link || 0) > 0
    readonly property var tiles: modelData.tiles || []
    // A column with no share gets the full width and not a width of 0.
    readonly property real widthFraction: modelData.widthFraction > 0 && modelData.widthFraction <= 1 ? modelData.widthFraction : 1
    readonly property int alongExtent: Math.max(8, Math.round((verticalAxis ? previewHeight : previewWidth) * widthFraction))
    readonly property color tileEdge: isActiveColumn ? Theme.text : isLinkedColumn ? Theme.tint(highlightColor, 0.7) : zoneBorderColor

    width: verticalAxis ? previewWidth : alongExtent
    height: verticalAxis ? alongExtent : previewHeight

    Accessible.role: Accessible.Graphic
    Accessible.name: isTabbed ? qsTr("%n tab", "@info:label tabbed column tab count", tiles.length) : qsTr("%n window", "@info:label column window count", tiles.length)

    // The opacity setting is the only alpha of a fill, as in ZonePreview.
    component Tile: Rectangle {
        property bool lit: false

        radius: Metrics.radiusInner
        color: {
            const base = lit ? card.highlightColor : card.inactiveColor;
            return Qt.rgba(base.r, base.g, base.b, lit ? card.activeOpacity : card.inactiveOpacity);
        }
        border.width: Metrics.lineWidth
        border.color: card.tileEdge
    }

    // The windows of a full column can reach past its end.
    Item {
        id: preview

        anchors.fill: parent
        clip: true

        Row {
            id: tabStrip

            visible: card.isTabbed
            width: parent.width
            // The band shows that the column has tabs. It is not a copy of the
            // tab indicator, which is too thin at this scale.
            height: visible ? Math.round(parent.height * 0.14) : 0
            spacing: card.gap

            Repeater {
                model: card.isTabbed ? card.tiles : []

                delegate: Tile {
                    required property var modelData

                    width: Math.max(4, (tabStrip.width - tabStrip.spacing * (card.tiles.length - 1)) / card.tiles.length)
                    height: tabStrip.height
                    radius: Metrics.space2
                    lit: modelData.activeTab === true
                }
            }
        }

        Tile {
            visible: card.isTabbed
            anchors.fill: parent
            anchors.topMargin: tabStrip.height + card.gap
        }

        Repeater {
            model: card.isTabbed ? [] : card.tiles

            delegate: Tile {
                required property var modelData

                readonly property real across: card.verticalAxis ? modelData.y : modelData.x
                readonly property real along: card.verticalAxis ? modelData.x : modelData.y
                readonly property real acrossSize: card.verticalAxis ? modelData.height : modelData.width
                readonly property real alongSize: card.verticalAxis ? modelData.width : modelData.height

                visible: modelData.width > 0 && modelData.height > 0
                x: across * preview.width
                y: along * preview.height
                // The last window ends at the edge of the card, and a gap is
                // between two windows only.
                width: Math.max(0, acrossSize * preview.width - (across + acrossSize < 0.99 ? card.gap : 0))
                height: Math.max(0, alongSize * preview.height - (along + alongSize < 0.99 ? card.gap : 0))
            }
        }
    }

    // The place that gets the window. The halves follow the direction in
    // which the windows of the column stack.
    Rectangle {
        readonly property bool whole: card.selectedHalf === 2

        visible: card.selectedHalf >= 0
        x: !whole && card.verticalAxis && card.selectedHalf === 1 ? card.width / 2 : 0
        y: !whole && !card.verticalAxis && card.selectedHalf === 1 ? card.height / 2 : 0
        width: !whole && card.verticalAxis ? card.width / 2 : card.width
        height: !whole && !card.verticalAxis ? card.height / 2 : card.height
        radius: Metrics.radiusInner
        color: Qt.rgba(card.highlightColor.r, card.highlightColor.g, card.highlightColor.b, card.activeOpacity)
        border.width: Metrics.focusWidth
        border.color: card.highlightColor
    }
}
