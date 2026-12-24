// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Phosphor.Components as Components
import Phosphor.Design

/**
 * The layout picker, in the layoutPickerSlot of PassiveOverlayModalSlots. The
 * Loader of the slot creates this item again for every show, and the slot
 * forwards the data that snapassist.cpp writes.
 *
 * The surface does not take the keyboard. The arrow keys and Return are global
 * shortcuts, and C++ calls moveSelection() and confirmSelection() for them.
 * Escape is the global shortcut that cancels a drag, and cancelSnap() then
 * dismisses the picker.
 */
Item {
    id: root

    property var layouts: []
    property string activeLayoutId: ""
    // The id of the card that takes the template away from the screen
    // (PhosphorZones::NoScrollingTemplate in AssignmentEntry.h).
    readonly property string noTemplateId: "none"
    /// The direction of the strip of this screen, for the template cards.
    property bool stripAxisVertical: false
    // The bounds are symmetric about 1:1, so that a turned ultrawide screen
    // keeps its shape.
    property real screenAspectRatio: 16 / 9
    readonly property real safeAspectRatio: Math.max(0.25, Math.min(4, screenAspectRatio))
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
    /// The user cannot take a different layout. The title has the one lock.
    property bool locked: false

    // The surface takes input until its hide motion ends, so a second press
    // can arrive. The next show creates this item again with a new latch.
    property bool _dismissed: false

    /// The card of the cursor. The first move of the cursor replaces this
    /// binding.
    property int selectedIndex: Math.max(0, layouts.findIndex(layout => layout.id === activeLayoutId))

    readonly property int layoutCount: layouts.length
    // A narrow screen has fewer columns, because the cards scroll in the
    // vertical direction only.
    readonly property int maxColumns: Math.max(1, Math.floor((width - 2 * Metrics.space48 - 2 * Metrics.padCard + spacing) / (cardWidth + spacing)))
    readonly property int columns: Math.max(1, Math.min(maxColumns, layoutCount, Math.max(3, Math.min(5, Math.ceil(Math.sqrt(layoutCount))))))
    readonly property int rows: Math.ceil(layoutCount / columns)
    readonly property int previewWidth: 152
    readonly property int cardWidth: previewWidth + 2 * Metrics.space10
    readonly property int cardHeight: Metrics.space10 + Math.round(previewWidth / safeAspectRatio) + Metrics.space8 + Metrics.lineRow + Metrics.space8
    readonly property int spacing: Metrics.space4
    // The ring of the cursor is outside its card, and the scroll area clips.
    readonly property int ringRoom: Metrics.focusOffset
    readonly property int maxCardsHeight: Math.max(cardHeight + 2 * ringRoom, height - 2 * Metrics.space12 - 2 * Metrics.padCard - Metrics.space12 - titleRow.height)

    signal layoutSelected(string layoutId)
    /// True while the popup hides. The host sets it, and the shade fades out.
    property bool closing: false

    /// A press outside the card.
    signal dismissRequested

    function _requestDismiss() {
        if (_dismissed)
            return;

        _dismissed = true;
        root.dismissRequested();
    }

    /// Move the cursor. Both directions wrap, and a short last row wraps in
    /// its own width.
    function moveSelection(dx, dy) {
        if (layoutCount === 0 || locked)
            return;

        const row = (Math.floor(selectedIndex / columns) + dy + rows) % rows;
        const rowWidth = Math.min(columns, layoutCount - row * columns);
        const column = Math.min(selectedIndex % columns, rowWidth - 1);
        selectedIndex = row * columns + (column + dx + rowWidth) % rowWidth;
        _ensureSelectionVisible();
    }

    function confirmSelection() {
        if (!locked && selectedIndex >= 0 && selectedIndex < layoutCount)
            root.layoutSelected(layouts[selectedIndex].id);
    }

    // Only the keys and the first show scroll. The pointer moves the cursor to
    // a card that is already in view.
    function _ensureSelectionVisible() {
        if (!cardScroll.interactive)
            return;

        const top = Math.floor(selectedIndex / columns) * (cardHeight + spacing);
        const bottom = top + cardHeight + 2 * ringRoom;
        if (top < cardScroll.contentY)
            cardScroll.contentY = top;
        else if (bottom > cardScroll.contentY + cardScroll.height)
            cardScroll.contentY = bottom - cardScroll.height;
    }

    // The Grid gets its height in a polish pass, which can be after the
    // completion of this item. The first height shows the current card.
    property bool _revealed: false
    function _revealCurrent() {
        if (_revealed || cards.height <= 0)
            return;

        _revealed = true;
        _ensureSelectionVisible();
    }
    Component.onCompleted: Qt.callLater(root._revealCurrent)

    PopupShade {
        closing: root.closing
        onPressed: root._requestDismiss()
        Accessible.name: qsTr("Dismiss layout picker")
    }

    Components.PopupFrame {
        id: container

        anchors.centerIn: parent
        width: cardScroll.width + 2 * (Metrics.padCard - root.ringRoom)
        height: Metrics.padCard + titleRow.height + Metrics.space12 - root.ringRoom + cardScroll.height - root.ringRoom + Metrics.padCard
        backgroundColor: Theme.surface

        // A press between the cards does not reach the area below, which
        // dismisses the picker.
        MouseArea {
            anchors.fill: parent
            Accessible.ignored: true
        }

        Row {
            id: titleRow

            x: Metrics.padCard + Metrics.space10
            y: Metrics.padCard
            spacing: Metrics.space8

            PopupCardTitle {
                text: qsTr("Layouts")
            }

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.locked
                name: "lock"
                size: Metrics.iconSmall
                color: Theme.muted
                Accessible.role: Accessible.StaticText
                Accessible.name: qsTr("The layout is locked.")
            }
        }

        Flickable {
            id: cardScroll

            anchors.top: titleRow.bottom
            anchors.topMargin: Metrics.space12 - root.ringRoom
            anchors.horizontalCenter: parent.horizontalCenter
            // The scroll bar is at the side of the cards.
            width: contentWidth + (interactive ? bar.width : 0)
            height: Math.min(contentHeight, root.maxCardsHeight)
            contentWidth: cards.width + 2 * root.ringRoom
            contentHeight: cards.height + 2 * root.ringRoom
            clip: interactive
            interactive: contentHeight > root.maxCardsHeight
            boundsBehavior: Flickable.StopAtBounds
            onContentHeightChanged: Qt.callLater(root._revealCurrent)

            ScrollBar.vertical: ScrollBar {
                id: bar

                policy: ScrollBar.AsNeeded
            }

            Grid {
                id: cards

                x: root.ringRoom
                y: root.ringRoom
                columns: root.columns
                spacing: root.spacing

                Repeater {
                    model: root.layouts

                    OverlayLayoutCard {
                        id: card

                        required property int index
                        required property var modelData
                        readonly property bool isNone: modelData.id === root.noTemplateId

                        layout: modelData
                        chip: shapeName
                        previewWidth: root.previewWidth
                        ratio: root.safeAspectRatio
                        current: modelData.id === root.activeLayoutId
                        cursor: index === root.selectedIndex && !root.locked
                        enabled: !root.locked || current
                        // Category 2 is LayoutCategory::ScrollingTemplate.
                        stripAxisHint: isNone || (modelData.category !== 2 && modelData.isScrollingTemplate !== true) ? "none" : root.stripAxisVertical ? "vertical" : "horizontal"
                        highlightColor: root.highlightColor
                        inactiveColor: root.inactiveColor
                        borderColor: root.borderColor
                        activeOpacity: root.activeOpacity
                        inactiveOpacity: root.inactiveOpacity
                        fontFamily: root.fontFamily
                        fontSizeScale: root.fontSizeScale
                        fontWeight: root.fontWeight
                        fontItalic: root.fontItalic
                        fontUnderline: root.fontUnderline
                        fontStrikeout: root.fontStrikeout
                        onHoveredChanged: if (hovered && !root.locked)
                            root.selectedIndex = index
                        onClicked: {
                            root.selectedIndex = index;
                            root.confirmSelection();
                        }
                    }
                }
            }
        }
    }
}
