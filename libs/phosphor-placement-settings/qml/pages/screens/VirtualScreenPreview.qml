// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Visual preview of virtual screen subdivisions with draggable dividers.
 *
 * Displays a scaled representation of the physical monitor with colored
 * rectangles for each virtual screen region. Supports both column (vertical)
 * and row (horizontal) dividers for grid layouts.
 */
Rectangle {
    id: previewRoot

    // ── Required properties ─────────────────────────────────────────────
    required property var pendingScreens
    required property int screenWidth
    required property int screenHeight
    required property int columns
    required property int rows
    // True when pendingScreens form a strict row-major columns x rows grid.
    // The divider handles assume that indexing, so they are only created
    // when this holds; non-grid configs render regions without dividers.
    required property bool isGrid
    // Keyboard nudge per arrow press on a focused divider: 1% of the axis.
    readonly property real keyboardStepFraction: 0.01
    // ── Font sizing ratios for region labels ────────────────────────────
    readonly property real titleFontScaleFraction: 0.125
    readonly property real detailFontScaleFraction: 0.1

    // ── Signals ─────────────────────────────────────────────────────────
    signal columnDividerMoved(int colIndex, real newFraction)
    signal rowDividerMoved(int rowIndex, real newFraction)

    color: Theme.desktop
    border.color: Theme.line
    border.width: Metrics.lineWidth
    radius: Metrics.radiusInner

    // "No subdivisions" label when empty.
    Text {
        objectName: "virtualScreenEmptyLabel"
        anchors.centerIn: parent
        visible: (previewRoot.pendingScreens || []).length === 0
        text: PlacementI18n.i18n("No subdivisions (full screen)")
        textFormat: Text.PlainText
        color: Theme.muted
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightBody
        font.italic: true
    }

    // Virtual screen region rectangles.
    Repeater {
        model: previewRoot.pendingScreens

        Rectangle {
            id: regionRect

            required property var modelData
            required property int index

            objectName: "virtualScreenRegion_" + index
            x: Math.round(modelData.x * previewRoot.width)
            y: Math.round(modelData.y * previewRoot.height)
            width: Math.max(0, Math.round(modelData.width * previewRoot.width))
            height: Math.max(0, Math.round(modelData.height * previewRoot.height))
            Accessible.name: modelData.displayName || PlacementI18n.i18n("Screen %1", index + 1)
            Accessible.role: Accessible.Pane
            color: Theme.tint(Theme.accent, 0.14)
            border.color: Theme.accent
            border.width: Metrics.markEdge
            radius: Math.max(2, Metrics.radiusInner - 2)
            clip: true

            Column {
                anchors.centerIn: parent
                width: Math.max(0, regionRect.width - Metrics.space16)
                spacing: Metrics.space2

                Text {
                    objectName: "virtualScreenRegionTitle_" + regionRect.index
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: regionRect.modelData.displayName || PlacementI18n.i18n("Screen %1", regionRect.index + 1)
                    textFormat: Text.PlainText
                    font.family: Metrics.fontUi
                    font.weight: Metrics.weightStrong
                    font.pixelSize: Math.max(Metrics.textCaption, Math.min(Metrics.textRow, Math.round(regionRect.width * previewRoot.titleFontScaleFraction)))
                    color: Theme.text
                    wrapMode: Text.Wrap
                }

                Text {
                    objectName: "virtualScreenRegionDetail_" + regionRect.index
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: {
                        const wpx = Math.round(regionRect.modelData.width * previewRoot.screenWidth);
                        const hpx = Math.round(regionRect.modelData.height * previewRoot.screenHeight);
                        const pct = Math.round(regionRect.modelData.width * 100);
                        if (previewRoot.rows > 1)
                            return PlacementI18n.i18nc("@info screen resolution in pixels", "%1\u00d7%2 px", wpx, hpx);

                        return PlacementI18n.i18nc("@info region width in pixels and as a percentage of the screen", "%1 px \u00b7 %2%", wpx, pct);
                    }
                    textFormat: Text.PlainText
                    font.family: Metrics.fontMono
                    font.pixelSize: Math.max(10, Math.min(Metrics.textCaption, Math.round(regionRect.width * previewRoot.detailFontScaleFraction)))
                    font.weight: Metrics.weightBody
                    color: Theme.muted
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    // ── Column dividers (vertical lines between adjacent columns) ────────
    Repeater {
        model: previewRoot.isGrid && previewRoot.columns > 1 ? previewRoot.columns - 1 : 0

        Item {
            id: colDividerHandle

            required property int index
            readonly property real dividerX: {
                if (index < previewRoot.pendingScreens.length - 1) {
                    const cell = previewRoot.pendingScreens[index];
                    return (cell.x + cell.width) * previewRoot.width;
                }
                return 0;
            }

            objectName: "columnDivider_" + index
            width: Metrics.space10
            x: Math.round(dividerX - width / 2)
            y: 0
            height: previewRoot.height
            activeFocusOnTab: true
            Keys.onLeftPressed: {
                if (previewRoot.width > 0)
                    previewRoot.columnDividerMoved(index, dividerX / previewRoot.width - previewRoot.keyboardStepFraction);
            }
            Keys.onRightPressed: {
                if (previewRoot.width > 0)
                    previewRoot.columnDividerMoved(index, dividerX / previewRoot.width + previewRoot.keyboardStepFraction);
            }
            Accessible.name: PlacementI18n.i18n("Column divider %1", index + 1)
            Accessible.description: PlacementI18n.i18n("Move with the left and right arrow keys")
            Accessible.role: Accessible.Separator
            Accessible.focusable: true

            // Visual divider line.
            Rectangle {
                anchors.centerIn: parent
                width: colDragArea.containsMouse || colDragArea.pressed || colDividerHandle.activeFocus ? 3 : 1
                height: Math.max(0, parent.height - Metrics.space4)
                radius: 1
                color: colDividerHandle.activeFocus ? Theme.focus : (colDragArea.containsMouse || colDragArea.pressed ? Theme.accent : Theme.muted)

                Behavior on width {
                    SnapSpring {}
                }

                Behavior on color {
                    Tint {}
                }
            }

            // Drag grip indicator.
            Rectangle {
                anchors.centerIn: parent
                width: 12
                height: 24
                radius: 4
                color: colDividerHandle.activeFocus ? Theme.tint(Theme.focus, 0.28) : (colDragArea.containsMouse || colDragArea.pressed ? Theme.tint(Theme.accent, 0.28) : Theme.card)
                border.width: Metrics.lineWidth
                border.color: colDividerHandle.activeFocus ? Theme.focus : (colDragArea.containsMouse || colDragArea.pressed ? Theme.accent : Theme.line)
                visible: previewRoot.height > 44

                Column {
                    anchors.centerIn: parent
                    spacing: Metrics.space2

                    Repeater {
                        model: 3

                        Rectangle {
                            width: 2
                            height: 2
                            radius: 1
                            color: Theme.text
                            opacity: 0.6
                        }
                    }
                }
            }

            MouseArea {
                id: colDragArea

                property real dragStartX: 0
                property real dragStartFraction: 0

                anchors.fill: parent
                anchors.margins: -Metrics.space4
                cursorShape: Qt.SplitHCursor
                hoverEnabled: true
                preventStealing: true
                onPressed: mouse => {
                    if (previewRoot.width <= 0)
                        return;
                    dragStartX = mouse.x + colDividerHandle.x;
                    dragStartFraction = colDividerHandle.dividerX / previewRoot.width;
                }
                onPositionChanged: mouse => {
                    if (!pressed || previewRoot.width <= 0)
                        return;

                    const globalX = mouse.x + colDividerHandle.x;
                    const deltaFraction = (globalX - dragStartX) / previewRoot.width;
                    previewRoot.columnDividerMoved(colDividerHandle.index, dragStartFraction + deltaFraction);
                }
            }
        }
    }

    // ── Row dividers (horizontal lines between adjacent rows) ────────────
    Repeater {
        model: previewRoot.isGrid && previewRoot.rows > 1 ? previewRoot.rows - 1 : 0

        Item {
            id: rowDividerHandle

            required property int index
            readonly property real dividerY: {
                const cellIndex = index * previewRoot.columns;
                if (cellIndex < previewRoot.pendingScreens.length) {
                    const cell = previewRoot.pendingScreens[cellIndex];
                    return (cell.y + cell.height) * previewRoot.height;
                }
                return 0;
            }

            objectName: "rowDivider_" + index
            x: 0
            y: Math.round(dividerY - height / 2)
            width: previewRoot.width
            height: Metrics.space10
            activeFocusOnTab: true
            Keys.onUpPressed: {
                if (previewRoot.height > 0)
                    previewRoot.rowDividerMoved(index, dividerY / previewRoot.height - previewRoot.keyboardStepFraction);
            }
            Keys.onDownPressed: {
                if (previewRoot.height > 0)
                    previewRoot.rowDividerMoved(index, dividerY / previewRoot.height + previewRoot.keyboardStepFraction);
            }
            Accessible.name: PlacementI18n.i18n("Row divider %1", index + 1)
            Accessible.description: PlacementI18n.i18n("Move with the up and down arrow keys")
            Accessible.role: Accessible.Separator
            Accessible.focusable: true

            // Visual divider line.
            Rectangle {
                anchors.centerIn: parent
                width: Math.max(0, parent.width - Metrics.space4)
                height: rowDragArea.containsMouse || rowDragArea.pressed || rowDividerHandle.activeFocus ? 3 : 1
                radius: 1
                color: rowDividerHandle.activeFocus ? Theme.focus : (rowDragArea.containsMouse || rowDragArea.pressed ? Theme.accent : Theme.muted)

                Behavior on height {
                    SnapSpring {}
                }

                Behavior on color {
                    Tint {}
                }
            }

            // Drag grip indicator (horizontal orientation).
            Rectangle {
                anchors.centerIn: parent
                width: 24
                height: 12
                radius: 4
                color: rowDividerHandle.activeFocus ? Theme.tint(Theme.focus, 0.28) : (rowDragArea.containsMouse || rowDragArea.pressed ? Theme.tint(Theme.accent, 0.28) : Theme.card)
                border.width: Metrics.lineWidth
                border.color: rowDividerHandle.activeFocus ? Theme.focus : (rowDragArea.containsMouse || rowDragArea.pressed ? Theme.accent : Theme.line)
                visible: previewRoot.width > 44

                Row {
                    anchors.centerIn: parent
                    spacing: Metrics.space2

                    Repeater {
                        model: 3

                        Rectangle {
                            width: 2
                            height: 2
                            radius: 1
                            color: Theme.text
                            opacity: 0.6
                        }
                    }
                }
            }

            MouseArea {
                id: rowDragArea

                property real dragStartY: 0
                property real dragStartFraction: 0

                anchors.fill: parent
                anchors.margins: -Metrics.space4
                cursorShape: Qt.SplitVCursor
                hoverEnabled: true
                preventStealing: true
                onPressed: mouse => {
                    if (previewRoot.height <= 0)
                        return;
                    dragStartY = mouse.y + rowDividerHandle.y;
                    dragStartFraction = rowDividerHandle.dividerY / previewRoot.height;
                }
                onPositionChanged: mouse => {
                    if (!pressed || previewRoot.height <= 0)
                        return;

                    const globalY = mouse.y + rowDividerHandle.y;
                    const deltaFraction = (globalY - dragStartY) / previewRoot.height;
                    previewRoot.rowDividerMoved(rowDividerHandle.index, dragStartFraction + deltaFraction);
                }
            }
        }
    }
}
