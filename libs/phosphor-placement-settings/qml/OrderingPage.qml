// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings as Settings
import Phosphor.Style as Style
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Shared priority-order page for snapping layouts, tiling algorithms, and
// scrolling templates. Supports drag-to-reorder, Alt+Up/Down keyboard moves,
// move up/down buttons, and reset to default order.
Settings.SettingsFlickable {
    id: root

    required property string headerText
    required property string infoText
    required property string emptyText
    required property string emptyExplanation
    required property string resetAccessibleName
    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp
    property QtObject order: controller && controller.parts ? controller.parts.order : null
    property Component headerComponent: null
    property bool hasCustomOrder: order ? order.hasCustomOrder() : false
    property string previewZonesKey: "zones"
    property string zoneCountKey: "zoneCount"
    property string nameKey: "displayName"
    property bool hideZeroBadge: false
    property string countNoun: "zone"

    property bool _completed: false
    property bool _rebuilding: false
    property bool _rebuildQueued: false
    property bool _movingLocally: false
    property var _zoneCache: ({})

    function _scheduleRebuild(): void {
        if (root._rebuildQueued)
            return;
        root._rebuildQueued = true;
        Qt.callLater(function () {
            if (typeof root === "undefined" || !root || !root._rebuildQueued)
                return;
            root._rebuildQueued = false;
            root.rebuildModel();
            root.hasCustomOrder = root.order ? root.order.hasCustomOrder() : false;
        });
    }

    onOrderChanged: {
        if (root._completed) {
            root.hasCustomOrder = root.order ? root.order.hasCustomOrder() : false;
            root._scheduleRebuild();
        }
    }
    onPreviewZonesKeyChanged: {
        if (root._completed)
            root._scheduleRebuild();
    }

    function _previewWindows(zones: var): var {
        const list = zones || [];
        const out = [];
        for (let i = 0; i < list.length; ++i) {
            const z = list[i];
            if (!z)
                continue;
            const g = z.relativeGeometry || ({});
            const x = z.x !== undefined ? Number(z.x) : Number(g.x || 0);
            const y = z.y !== undefined ? Number(z.y) : Number(g.y || 0);
            const w = z.width !== undefined ? Number(z.width) : Number(g.width || 0);
            const h = z.height !== undefined ? Number(z.height) : Number(g.height || 0);
            out.push({
                "x": x,
                "y": y,
                "w": w,
                "h": h,
                "selected": true
            });
        }
        return out;
    }

    function _countBadgeText(count: int): string {
        if (root.countNoun === "width")
            return PlacementI18n.i18np("%n width", "%n widths", count);
        return PlacementI18n.i18np("%n zone", "%n zones", count);
    }

    function rebuildModel(): void {
        root._rebuildQueued = false;
        root._rebuilding = true;
        orderContainer.resetDragState();
        orderModel.clear();
        const items = root.order ? root.order.items() : [];
        const cache = {};
        for (let i = 0; i < items.length; ++i) {
            const source = items[i];
            const key = root.previewZonesKey;
            const copy = {};
            for (const prop in source) {
                if (prop !== key)
                    copy[prop] = source[prop];
            }
            if (source[key])
                cache[source.id] = source[key];
            if (copy.description === undefined)
                copy.description = "";
            orderModel.append(copy);
        }
        root._zoneCache = cache;
        root._rebuilding = false;
    }

    // A drag keeps the index of its row, so the keyboard must not move a row during it.
    function moveLocal(from: int, to: int): void {
        if (orderContainer.isDragging)
            return;
        if (from < 0 || from >= orderModel.count || to < 0 || to >= orderModel.count || from === to)
            return;
        root._movingLocally = true;
        orderModel.move(from, to, 1);
        if (root.order)
            root.order.move(from, to);
        root._movingLocally = false;
    }

    objectName: "orderingPage"
    contentWidth: width
    naturalContentHeight: mainCol.implicitHeight + 2 * Metrics.pageMargin
    clip: true

    Component.onCompleted: {
        root._completed = true;
        root.rebuildModel();
        root.hasCustomOrder = root.order ? root.order.hasCustomOrder() : false;
    }

    Connections {
        target: root.order

        function onItemsChanged() {
            root.rebuildModel();
            root.hasCustomOrder = root.order ? root.order.hasCustomOrder() : false;
        }

        function onOrderChanged() {
            if (!root._rebuilding && !root._movingLocally)
                root.rebuildModel();
            root.hasCustomOrder = root.order ? root.order.hasCustomOrder() : false;
        }
    }

    Column {
        id: mainCol

        x: root.centeredContentX
        y: Metrics.space8
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        Loader {
            id: headerLoader

            width: parent.width
            active: root.headerComponent !== null
            visible: active
            height: active && item ? item.implicitHeight : 0
            sourceComponent: root.headerComponent
        }

        InlineMessage {
            objectName: "orderingInfoMessage"
            width: parent.width
            kind: "info"
            text: root.infoText
        }

        SettingSection {
            id: orderingSection

            objectName: "sectionOrdering"
            width: parent.width
            text: root.headerText

            Component.onCompleted: root.registerSearchAnchor("ordering", orderingSection)
            Component.onDestruction: root.unregisterSearchAnchor("ordering", orderingSection)

            trailing: PushButton {
                objectName: "orderingResetButton"
                flat: true
                icon.name: "restart"
                text: PlacementI18n.i18n("Reset to Default Order")
                enabled: root.hasCustomOrder
                Accessible.name: root.resetAccessibleName
                onClicked: {
                    if (root.order)
                        root.order.reset();
                }
            }

            Rectangle {
                width: parent.width
                implicitHeight: orderModel.count > 0 ? orderContainer.height + 2 * Metrics.space8 : emptyState.implicitHeight
                radius: Metrics.radiusCard
                color: Theme.card
                border.width: Metrics.lineWidth
                border.color: Theme.line

                Item {
                    id: orderContainer

                    readonly property real rowHeight: 68
                    property int dragFromIndex: -1
                    property int dropTargetIndex: -1
                    property bool isDragging: false
                    // The row that the pointer moves, and the place of the pointer in the view of the page.
                    property Item draggedRow: null
                    // The rows that are over the others: the dragged one, and each one on the way to its place.
                    property int liftedRows: 0
                    property real pointerY: 0
                    property real grabY: 0
                    // The highest and the lowest place of the pointer in this drag.
                    property real highestY: 0
                    property real lowestY: 0
                    readonly property real scrollTop: -root.topMargin
                    readonly property real scrollEnd: Math.max(scrollTop, root.contentHeight - root.height)
                    // The part of the full speed, from -1 to 1. It is higher nearer to the edge of the view. The pointer must
                    // move to the edge, so a drag that starts near an edge can go away from it.
                    readonly property real edgePull: {
                        if (!draggedRow)
                            return 0;
                        const above = Math.min(rowHeight - pointerY, lowestY - pointerY);
                        const below = Math.min(pointerY - (root.height - rowHeight), pointerY - highestY);
                        const depth = above > 0 ? -above : Math.max(0, below);
                        return Math.max(-1, Math.min(1, depth / rowHeight));
                    }

                    // Puts the row below the pointer. The page can move without a move of the pointer.
                    function followPointer(): void {
                        const y = mapFromItem(root, 0, pointerY).y - grabY;
                        draggedRow.y = Math.max(0, Math.min((orderModel.count - 1) * rowHeight, y));
                        dropTargetIndex = Math.max(0, Math.min(orderModel.count - 1, Math.floor(draggedRow.y / rowHeight + 0.5)));
                    }

                    // The full speed is ten rows in a second.
                    function scrollAtEdge(seconds: real): void {
                        const step = edgePull * 10 * rowHeight * Math.min(seconds, 0.05);
                        root.contentY = Math.max(scrollTop, Math.min(scrollEnd, root.contentY + step));
                    }

                    function resetDragState(): void {
                        draggedRow = null;
                        isDragging = false;
                        dragFromIndex = -1;
                        dropTargetIndex = -1;
                    }

                    objectName: "orderContainer"
                    x: Metrics.space8
                    y: Metrics.space8
                    width: Math.max(0, parent.width - 2 * Metrics.space8)
                    height: orderModel.count * rowHeight
                    visible: orderModel.count > 0
                    // The focus ring is outside its row, so the list does not clip at rest.
                    clip: liftedRows > 0

                    FrameAnimation {
                        objectName: "edgeScroll"
                        running: orderContainer.edgePull < 0 ? root.contentY > orderContainer.scrollTop : orderContainer.edgePull > 0 && root.contentY < orderContainer.scrollEnd
                        onTriggered: orderContainer.scrollAtEdge(frameTime)
                    }

                    Connections {
                        target: root

                        function onContentYChanged() {
                            if (orderContainer.draggedRow)
                                orderContainer.followPointer();
                        }
                    }

                    ListModel {
                        id: orderModel
                    }

                    Repeater {
                        id: repeater

                        model: orderModel

                        delegate: T.Control {
                            id: delegateRoot

                            required property int index
                            required property var model
                            readonly property real baseY: index * orderContainer.rowHeight
                            readonly property real visualOffset: {
                                if (!orderContainer.isDragging || index === orderContainer.dragFromIndex)
                                    return 0;
                                const from = orderContainer.dragFromIndex;
                                const to = orderContainer.dropTargetIndex;
                                if (from < 0 || to < 0)
                                    return 0;
                                if (from < to) {
                                    if (index > from && index <= to)
                                        return -orderContainer.rowHeight;
                                } else {
                                    if (index >= to && index < from)
                                        return orderContainer.rowHeight;
                                }
                                return 0;
                            }
                            readonly property string itemName: String(delegateRoot.model[root.nameKey] || "")
                            readonly property string itemDesc: String(delegateRoot.model.description || "")
                            readonly property int itemCount: Number(delegateRoot.model[root.zoneCountKey] || 0)
                            readonly property bool isDraggingRow: orderContainer.draggedRow === delegateRoot
                            // The row lies over other rows during the drag, and until it comes to its place after it.
                            property bool isLifted: false

                            function land(): void {
                                if (isLifted && !isDraggingRow && y === baseY + visualOffset)
                                    isLifted = false;
                            }

                            objectName: "orderingRow_" + delegateRoot.index
                            width: orderContainer.width
                            height: orderContainer.rowHeight
                            y: baseY + visualOffset
                            // The next row must not cover the focus ring.
                            z: isDraggingRow ? 3 : (isLifted ? 2 : (visualFocus ? 1 : 0))
                            padding: 0
                            hoverEnabled: true
                            focusPolicy: Qt.StrongFocus
                            activeFocusOnTab: true
                            onIsLiftedChanged: orderContainer.liftedRows += isLifted ? 1 : -1
                            Component.onDestruction: {
                                if (isLifted && orderContainer)
                                    orderContainer.liftedRows -= 1;
                            }
                            onYChanged: land()
                            // A row can be in its new place before its index changes. Then `y` does not change again.
                            onBaseYChanged: land()
                            Accessible.role: Accessible.ListItem
                            Accessible.name: PlacementI18n.i18nc("@info:accessibility reorderable priority row: name, position, total", "%1, position %2 of %3", delegateRoot.itemName, delegateRoot.index + 1, orderModel.count)

                            Keys.onPressed: event => {
                                if (!(event.modifiers & Qt.AltModifier) || (event.key !== Qt.Key_Up && event.key !== Qt.Key_Down) || orderContainer.isDragging)
                                    return;
                                const targetIdx = delegateRoot.index + (event.key === Qt.Key_Up ? -1 : 1);
                                if (targetIdx < 0 || targetIdx >= orderModel.count)
                                    return;
                                event.accepted = true;
                                root.moveLocal(delegateRoot.index, targetIdx);
                                Qt.callLater(function () {
                                    if (typeof repeater === "undefined" || !repeater || targetIdx < 0 || targetIdx >= repeater.count)
                                        return;
                                    const movedRow = repeater.itemAt(targetIdx);
                                    if (movedRow)
                                        movedRow.forceActiveFocus(Qt.TabFocusReason);
                                });
                            }

                            Behavior on y {
                                enabled: !delegateRoot.isDraggingRow

                                FlowSpring {}
                            }

                            background: Rectangle {
                                radius: Metrics.radiusControl
                                color: delegateRoot.isDraggingRow ? Theme.selected : (delegateRoot.hovered ? Theme.hover : "transparent")
                                border.width: delegateRoot.isDraggingRow ? Metrics.focusWidth : 0
                                border.color: Theme.accent

                                Behavior on color {
                                    Tint {}
                                }

                                // The color of a row is not opaque, and the text of other rows must not show through it.
                                Rectangle {
                                    objectName: "dragGround"
                                    anchors.fill: parent
                                    z: -1
                                    radius: parent.radius
                                    color: Qt.alpha(Theme.card, 1)
                                    visible: delegateRoot.isLifted
                                }

                                FocusRing {
                                    target: delegateRoot
                                    around: parent.radius
                                }

                                // Hairline divider between rows (hidden while dragging).
                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.bottom: parent.bottom
                                    anchors.leftMargin: Metrics.space12
                                    anchors.rightMargin: Metrics.space12
                                    height: Metrics.lineWidth
                                    color: Theme.line
                                    visible: delegateRoot.index < orderModel.count - 1 && !delegateRoot.isDraggingRow
                                }
                            }

                            contentItem: Item {
                                anchors.fill: parent

                                MouseArea {
                                    id: dragArea

                                    function endDrag(): void {
                                        // The scroll at the edge can stop between two pixels.
                                        if (delegateRoot.isDraggingRow)
                                            root.contentY = Math.round(root.contentY);
                                        orderContainer.resetDragState();
                                        delegateRoot.y = Qt.binding(() => delegateRoot.baseY + delegateRoot.visualOffset);
                                        delegateRoot.land();
                                    }

                                    anchors.fill: parent
                                    cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                    preventStealing: true
                                    onPressed: mouse => {
                                        orderContainer.grabY = mouse.y;
                                        orderContainer.dragFromIndex = delegateRoot.index;
                                        orderContainer.dropTargetIndex = delegateRoot.index;
                                        orderContainer.isDragging = true;
                                    }
                                    onReleased: {
                                        const from = orderContainer.dragFromIndex;
                                        const to = orderContainer.dropTargetIndex;
                                        endDrag();
                                        if (from >= 0 && to >= 0 && from !== to && from < orderModel.count && to < orderModel.count)
                                            root.moveLocal(from, to);
                                    }
                                    onCanceled: endDrag()
                                    onPositionChanged: mouse => {
                                        if (!orderContainer.isDragging)
                                            return;
                                        if (!delegateRoot.isDraggingRow && Math.abs(mouse.y - orderContainer.grabY) < Application.styleHints.startDragDistance)
                                            return;
                                        const y = mapToItem(root, mouse.x, mouse.y).y;
                                        const isStart = !delegateRoot.isDraggingRow;
                                        orderContainer.highestY = isStart ? y : Math.min(orderContainer.highestY, y);
                                        orderContainer.lowestY = isStart ? y : Math.max(orderContainer.lowestY, y);
                                        orderContainer.pointerY = y;
                                        orderContainer.draggedRow = delegateRoot;
                                        delegateRoot.isLifted = true;
                                        orderContainer.followPointer();
                                    }
                                }

                                // Leading cluster: grip handle, position number, mini preview.
                                Row {
                                    id: leadingCluster

                                    anchors.left: parent.left
                                    anchors.leftMargin: Metrics.space10
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: Metrics.space10

                                    Icon {
                                        anchors.verticalCenter: parent.verticalCenter
                                        name: "grip"
                                        size: Metrics.iconSmall
                                        color: (delegateRoot.hovered || delegateRoot.isDraggingRow) ? Theme.text : Theme.muted
                                    }

                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 24
                                        horizontalAlignment: Text.AlignRight
                                        text: (delegateRoot.index + 1) + "."
                                        textFormat: Text.PlainText
                                        color: Theme.muted
                                        font.family: Metrics.fontMono
                                        font.pixelSize: Metrics.textLabel
                                        font.weight: Metrics.weightStrongMono
                                    }

                                    Rectangle {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 84
                                        height: 46
                                        radius: Metrics.radiusInner
                                        color: Theme.desktop
                                        border.color: (delegateRoot.hovered || delegateRoot.isDraggingRow) ? Theme.accent : Theme.line
                                        border.width: (delegateRoot.hovered || delegateRoot.isDraggingRow) ? Metrics.focusWidth : Metrics.lineWidth

                                        Behavior on border.color {
                                            Tint {}
                                        }

                                        Loader {
                                            anchors.fill: parent
                                            anchors.margins: Metrics.space2
                                            active: width >= 24 && height >= 24

                                            sourceComponent: LayoutPreview {
                                                anchors.fill: parent
                                                windows: root._previewWindows(root._zoneCache[delegateRoot.model.id])
                                                gap: 1
                                                windowColor: Theme.field
                                            }
                                        }
                                    }
                                }

                                // Center text cluster: name + optional description with explicit width.
                                Column {
                                    anchors.left: leadingCluster.right
                                    anchors.leftMargin: Metrics.space12
                                    anchors.right: trailingCluster.left
                                    anchors.rightMargin: Metrics.space12
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: Metrics.space2

                                    Text {
                                        width: parent.width
                                        text: delegateRoot.itemName
                                        textFormat: Text.PlainText
                                        elide: Text.ElideRight
                                        color: Theme.text
                                        font.family: Metrics.fontUi
                                        font.pixelSize: Metrics.textBody
                                        font.weight: Metrics.weightStrong
                                    }

                                    Text {
                                        width: parent.width
                                        visible: delegateRoot.itemDesc.length > 0
                                        text: delegateRoot.itemDesc
                                        textFormat: Text.PlainText
                                        elide: Text.ElideRight
                                        color: Theme.muted
                                        font.family: Metrics.fontUi
                                        font.pixelSize: Metrics.textCaption
                                        font.weight: Metrics.weightBody
                                    }
                                }

                                // Trailing cluster: count badge + Move Up / Move Down buttons.
                                Row {
                                    id: trailingCluster

                                    anchors.right: parent.right
                                    anchors.rightMargin: Metrics.space10
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: Metrics.space6

                                    Chip {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: !root.hideZeroBadge || delegateRoot.itemCount > 0
                                        text: root._countBadgeText(delegateRoot.itemCount)
                                        tone: "accent"
                                    }

                                    IconButton {
                                        id: moveUpButton

                                        objectName: "moveUpButton_" + delegateRoot.index
                                        anchors.verticalCenter: parent.verticalCenter
                                        iconName: "arrowUp"
                                        enabled: delegateRoot.index > 0
                                        text: PlacementI18n.i18n("Move %1 up", delegateRoot.itemName)
                                        onClicked: {
                                            const handOff = activeFocus && !orderContainer.isDragging && delegateRoot.index - 1 === 0;
                                            root.moveLocal(delegateRoot.index, delegateRoot.index - 1);
                                            if (handOff)
                                                moveDownButton.forceActiveFocus(Qt.OtherFocusReason);
                                        }

                                        Style.ToolTip {
                                            delay: 500
                                            visible: moveUpButton.hovered
                                            text: PlacementI18n.i18n("Move up")
                                        }
                                    }

                                    IconButton {
                                        id: moveDownButton

                                        objectName: "moveDownButton_" + delegateRoot.index
                                        anchors.verticalCenter: parent.verticalCenter
                                        iconName: "arrowDown"
                                        enabled: delegateRoot.index < orderModel.count - 1
                                        text: PlacementI18n.i18n("Move %1 down", delegateRoot.itemName)
                                        onClicked: {
                                            const handOff = activeFocus && !orderContainer.isDragging && delegateRoot.index + 1 === orderModel.count - 1;
                                            root.moveLocal(delegateRoot.index, delegateRoot.index + 1);
                                            if (handOff)
                                                moveUpButton.forceActiveFocus(Qt.OtherFocusReason);
                                        }

                                        Style.ToolTip {
                                            delay: 500
                                            visible: moveDownButton.hovered
                                            text: PlacementI18n.i18n("Move down")
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                EmptyState {
                    id: emptyState

                    objectName: "orderingEmptyState"
                    width: parent.width
                    visible: orderModel.count === 0
                    iconName: "grid"
                    text: root.emptyText

                    Text {
                        width: Math.min(implicitWidth, Math.max(200, mainCol.width - 2 * Metrics.pageMargin))
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightBody
                        text: root.emptyExplanation
                    }
                }
            }
        }
    }
}
