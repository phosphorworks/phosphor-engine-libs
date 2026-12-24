// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Phosphor.Components as Components
import Phosphor.Design

/**
 * The zone selector, in the zoneSelectorSlot of PassiveOverlayShell. It opens
 * while the user moves a window to an edge of the screen. It shows the layouts,
 * or the columns of the strip on a scrolling screen.
 *
 * The slot takes no input. C++ (selector.cpp and selector_strip.cpp) gets the
 * position of the pointer from the drag, finds the zone or the column below it
 * by the geometry of the items here, and writes the selection back.
 */
Item {
    id: root

    property var layouts: []
    property string activeLayoutId: ""
    property string selectedLayoutId: ""
    property int selectedZoneIndex: -1
    /// The strip of a scrolling screen. `selectedStripGap` is the place
    /// between two columns, from 0 to the number of columns.
    /// `selectedStripHalf` is a part of the column `selectedStripColumn`, see
    /// ZoneSelectorStripCard.
    property bool stripMode: false
    property var stripColumns: []
    property bool stripVerticalAxis: false
    property int selectedStripColumn: -1
    property int selectedStripGap: -1
    property int selectedStripHalf: -1
    property int minZoneSize: 8
    property int cursorX: -1
    property int cursorY: -1
    property int selectorPosition: 0
    // The measures below come from computeZoneSelectorLayout in
    // ZoneSelectorLayout.h, and C++ writes them for every show.
    property int indicatorWidth: 180
    property int indicatorHeight: 101
    property int indicatorSpacing: 4
    property int layoutColumns: 1
    property int contentWidth: 200
    property int contentHeight: 147
    property int containerTopMargin: 10
    property int containerSideMargin: 10
    property int containerWidth: 224
    property int containerHeight: 171
    property int scrollContentHeight: 147
    property int scrollContentWidth: 200
    property bool needsScrolling: false
    property bool needsHorizontalScrolling: false
    property int scaledPadding: 1
    // The ring that PopupFrame captures around the card stays on the screen.
    // This is the captureMargin of PopupFrame. The item `container` does not
    // exist yet when these bindings run for the first time.
    readonly property real _captureMargin: Math.ceil(Metrics.lineBody * 1.25)
    readonly property real effectiveTopMargin: Math.max(containerTopMargin, _captureMargin)
    readonly property real effectiveSideMargin: Math.max(containerSideMargin, _captureMargin)
    /// The user cannot use a zone of a different layout.
    property bool locked: false
    property color highlightColor: Components.ZoneColorDefaults.previewActiveZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.previewInactiveZoneColor
    property color borderColor: Components.ZoneColorDefaults.previewZoneBorderColor
    property string fontFamily: ""
    property real fontSizeScale: 1
    property int fontWeight: Metrics.weightStrong
    property bool fontItalic: false
    property bool fontUnderline: false
    property bool fontStrikeout: false
    property real activeOpacity: 0.3
    property real inactiveOpacity: 1
    readonly property color fadeColor: Theme.tint(container.backdropBlurred ? container.glassColor : Theme.surface, 0.95)
    readonly property int fadeExtent: Metrics.space16

    function applyScrollDelta(angleDeltaY) {
        var step = angleDeltaY / 120 * 0.1;
        if (root.needsScrolling) {
            var vBar = scrollView.ScrollBar.vertical;
            vBar.position = Math.max(0, Math.min(1 - vBar.size, vBar.position - step));
        } else if (root.needsHorizontalScrolling) {
            var hBar = scrollView.ScrollBar.horizontal;
            hBar.position = Math.max(0, Math.min(1 - hBar.size, hBar.position - step));
        }
    }

    anchors.fill: parent

    QtObject {
        id: autoScrollConstants

        readonly property int edgeMargin: Metrics.lineBody * 6
        readonly property real maxSpeed: 0.07
        readonly property int interval: 16
        readonly property real scrollThreshold: 0.01
    }

    Timer {
        id: autoScrollTimer

        interval: autoScrollConstants.interval
        repeat: true
        running: root.visible && (root.needsScrolling || root.needsHorizontalScrolling) && root.cursorX >= 0
        onTriggered: {
            var local = scrollView.mapFromItem(null, root.cursorX, root.cursorY);
            var lx = local.x;
            var ly = local.y;
            if (root.needsScrolling) {
                var vBar = scrollView.ScrollBar.vertical;
                if (ly >= 0 && ly < autoScrollConstants.edgeMargin) {
                    var topFactor = 1 - ly / autoScrollConstants.edgeMargin;
                    vBar.position = Math.max(0, vBar.position - autoScrollConstants.maxSpeed * topFactor);
                } else if (ly > scrollView.height - autoScrollConstants.edgeMargin && ly <= scrollView.height) {
                    var bottomFactor = 1 - (scrollView.height - ly) / autoScrollConstants.edgeMargin;
                    var maxPos = 1 - vBar.size;
                    vBar.position = Math.min(maxPos, vBar.position + autoScrollConstants.maxSpeed * bottomFactor);
                }
            }
            if (root.needsHorizontalScrolling) {
                var hBar = scrollView.ScrollBar.horizontal;
                if (lx >= 0 && lx < autoScrollConstants.edgeMargin) {
                    var leftFactor = 1 - lx / autoScrollConstants.edgeMargin;
                    hBar.position = Math.max(0, hBar.position - autoScrollConstants.maxSpeed * leftFactor);
                } else if (lx > scrollView.width - autoScrollConstants.edgeMargin && lx <= scrollView.width) {
                    var rightFactor = 1 - (scrollView.width - lx) / autoScrollConstants.edgeMargin;
                    var maxHPos = 1 - hBar.size;
                    hBar.position = Math.min(maxHPos, hBar.position + autoScrollConstants.maxSpeed * rightFactor);
                }
            }
        }
    }

    Components.PopupFrame {
        id: container

        width: root.containerWidth
        height: root.containerHeight
        backgroundColor: Theme.surface
        state: {
            switch (root.selectorPosition) {
            case 0:
                return "topLeft";
            case 1:
                return "top";
            case 2:
                return "topRight";
            case 3:
                return "left";
            case 4:
                return "center";
            case 5:
                return "right";
            case 6:
                return "bottomLeft";
            case 7:
                return "bottom";
            case 8:
                return "bottomRight";
            default:
                return "top";
            }
        }
        states: [
            State {
                name: "topLeft"

                AnchorChanges {
                    target: container
                    anchors.top: parent.top
                    anchors.bottom: undefined
                    anchors.left: parent.left
                    anchors.right: undefined
                    anchors.verticalCenter: undefined
                    anchors.horizontalCenter: undefined
                }

                PropertyChanges {
                    target: container
                    anchors.topMargin: root.effectiveTopMargin
                    anchors.leftMargin: root.effectiveSideMargin
                }
            },
            State {
                name: "top"

                AnchorChanges {
                    target: container
                    anchors.top: parent.top
                    anchors.bottom: undefined
                    anchors.left: undefined
                    anchors.right: undefined
                    anchors.verticalCenter: undefined
                    anchors.horizontalCenter: parent.horizontalCenter
                }

                PropertyChanges {
                    target: container
                    anchors.topMargin: root.effectiveTopMargin
                }
            },
            State {
                name: "topRight"

                AnchorChanges {
                    target: container
                    anchors.top: parent.top
                    anchors.bottom: undefined
                    anchors.left: undefined
                    anchors.right: parent.right
                    anchors.verticalCenter: undefined
                    anchors.horizontalCenter: undefined
                }

                PropertyChanges {
                    target: container
                    anchors.topMargin: root.effectiveTopMargin
                    anchors.rightMargin: root.effectiveSideMargin
                }
            },
            State {
                name: "left"

                AnchorChanges {
                    target: container
                    anchors.top: undefined
                    anchors.bottom: undefined
                    anchors.left: parent.left
                    anchors.right: undefined
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.horizontalCenter: undefined
                }

                PropertyChanges {
                    target: container
                    anchors.leftMargin: root.effectiveSideMargin
                }
            },
            State {
                name: "center"

                AnchorChanges {
                    target: container
                    anchors.top: undefined
                    anchors.bottom: undefined
                    anchors.left: undefined
                    anchors.right: undefined
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.horizontalCenter: parent.horizontalCenter
                }
            },
            State {
                name: "right"

                AnchorChanges {
                    target: container
                    anchors.top: undefined
                    anchors.bottom: undefined
                    anchors.left: undefined
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.horizontalCenter: undefined
                }

                PropertyChanges {
                    target: container
                    anchors.rightMargin: root.effectiveSideMargin
                }
            },
            State {
                name: "bottomLeft"

                AnchorChanges {
                    target: container
                    anchors.top: undefined
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: undefined
                    anchors.verticalCenter: undefined
                    anchors.horizontalCenter: undefined
                }

                PropertyChanges {
                    target: container
                    anchors.bottomMargin: root.effectiveTopMargin
                    anchors.leftMargin: root.effectiveSideMargin
                }
            },
            State {
                name: "bottom"

                AnchorChanges {
                    target: container
                    anchors.top: undefined
                    anchors.bottom: parent.bottom
                    anchors.left: undefined
                    anchors.right: undefined
                    anchors.verticalCenter: undefined
                    anchors.horizontalCenter: parent.horizontalCenter
                }

                PropertyChanges {
                    target: container
                    anchors.bottomMargin: root.effectiveTopMargin
                }
            },
            State {
                name: "bottomRight"

                AnchorChanges {
                    target: container
                    anchors.top: undefined
                    anchors.bottom: parent.bottom
                    anchors.left: undefined
                    anchors.right: parent.right
                    anchors.verticalCenter: undefined
                    anchors.horizontalCenter: undefined
                }

                PropertyChanges {
                    target: container
                    anchors.bottomMargin: root.effectiveTopMargin
                    anchors.rightMargin: root.effectiveSideMargin
                }
            }
        ]

        ScrollView {
            id: scrollView

            anchors.centerIn: parent
            width: root.contentWidth
            height: root.contentHeight
            clip: root.needsScrolling || root.needsHorizontalScrolling
            contentWidth: root.needsHorizontalScrolling ? root.scrollContentWidth : root.contentWidth
            contentHeight: root.needsScrolling ? root.scrollContentHeight : root.contentHeight
            ScrollBar.vertical.policy: root.needsScrolling ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
            ScrollBar.horizontal.policy: root.needsHorizontalScrolling ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff

            Item {
                id: scrollContentRoot

                width: root.needsHorizontalScrolling ? root.scrollContentWidth : root.contentWidth
                height: root.needsScrolling ? root.scrollContentHeight : root.contentHeight

                // The strip of a scrolling screen. The extent of each card
                // along the strip is the share of its column.
                Item {
                    id: stripLayer

                    objectName: "zoneSelectorStripLayer"
                    visible: root.stripMode
                    anchors.fill: parent
                    /// The extent of a card across the strip.
                    readonly property real cellCross: root.stripVerticalAxis ? root.indicatorWidth : root.indicatorHeight

                    /// The extent of card @p i along the strip. The formula is
                    /// the one of ZoneSelectorStripCard.
                    function stripCardExtent(i) {
                        const share = root.stripColumns[i] ? root.stripColumns[i].widthFraction : 0;
                        return Math.max(8, Math.round((root.stripVerticalAxis ? root.indicatorHeight : root.indicatorWidth) * (share > 0 && share <= 1 ? share : 1)));
                    }

                    /// The position of card @p i along the strip.
                    function stripCardOffset(i) {
                        let position = 0;
                        for (let j = 0; j < i; ++j)
                            position += stripCardExtent(j) + root.indicatorSpacing;
                        return position;
                    }

                    // One Grid is the row of a horizontal strip and the column
                    // of a vertical strip.
                    Grid {
                        id: stripRow

                        objectName: "zoneSelectorStripRow"
                        spacing: root.indicatorSpacing
                        rows: root.stripVerticalAxis ? Math.max(1, root.stripColumns.length) : 1
                        columns: root.stripVerticalAxis ? 1 : Math.max(1, root.stripColumns.length)

                        Repeater {
                            model: root.stripMode ? root.stripColumns : []

                            delegate: ZoneSelectorStripCard {
                                verticalAxis: root.stripVerticalAxis
                                previewWidth: root.indicatorWidth
                                previewHeight: root.indicatorHeight
                                zonePadding: root.scaledPadding
                                highlightColor: root.highlightColor
                                inactiveColor: root.inactiveColor
                                zoneBorderColor: root.borderColor
                                activeOpacity: root.activeOpacity
                                inactiveOpacity: root.inactiveOpacity
                                selectedHalf: root.selectedStripColumn === index ? root.selectedStripHalf : -1
                            }
                        }
                    }

                    // The line at the place of a new column. Line i is before
                    // card i, and the last line is after the last card. The
                    // strip and these positions run from left to right in
                    // every language, so mirroring stays off here.
                    Repeater {
                        model: root.stripMode && root.stripColumns.length > 0 ? root.stripColumns.length + 1 : 0

                        delegate: Rectangle {
                            required property int index

                            readonly property int thickness: 3
                            readonly property real along: {
                                if (index === 0)
                                    return 0;
                                const start = stripLayer.stripCardOffset(index) - root.indicatorSpacing;
                                return index === root.stripColumns.length ? start - thickness : start + (root.indicatorSpacing - thickness) / 2;
                            }

                            visible: root.selectedStripGap === index
                            x: root.stripVerticalAxis ? 0 : along
                            y: root.stripVerticalAxis ? along : 0
                            z: 10
                            width: root.stripVerticalAxis ? stripLayer.cellCross : thickness
                            height: root.stripVerticalAxis ? thickness : stripLayer.cellCross
                            radius: thickness / 2
                            color: root.highlightColor
                        }
                    }

                    // A strip with no column. The frame is the place for the
                    // first window.
                    ZoneFrame {
                        anchors.centerIn: parent
                        visible: root.stripColumns.length === 0
                        width: Math.min(parent.width, 200)
                        height: Math.min(parent.height, 104)
                        radius: Metrics.radiusControl
                        active: root.selectedStripGap === 0
                        Accessible.name: qsTr("No columns yet. Drop here to start the strip.", "@info strip selector empty state")

                        Icon {
                            anchors.centerIn: parent
                            name: "plus"
                            size: Metrics.iconLarge
                            color: parent.active ? Theme.text : Theme.muted
                        }
                    }
                }

                GridLayout {
                    id: contentGrid

                    visible: !root.stripMode
                    objectName: "zoneSelectorContentGrid"
                    width: parent.width
                    height: parent.height
                    columns: root.layoutColumns
                    rowSpacing: root.indicatorSpacing
                    columnSpacing: root.indicatorSpacing

                    Repeater {
                        model: root.layouts

                        // selector.cpp reads `index` from these cards.
                        delegate: OverlayLayoutCard {
                            required property int index
                            required property var modelData

                            layout: modelData
                            previewWidth: root.indicatorWidth
                            // The user can set a height that is not the shape
                            // of the screen.
                            ratio: root.indicatorHeight > 0 ? root.indicatorWidth / root.indicatorHeight : 16 / 9
                            hoverEnabled: false
                            current: modelData.id === root.activeLayoutId
                            locked: root.locked && !current
                            selectedZone: modelData.id === root.selectedLayoutId ? root.selectedZoneIndex : -1
                            zoneGap: Math.max(Metrics.space4, root.scaledPadding)
                            minZoneSize: root.minZoneSize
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
                            Layout.preferredWidth: implicitWidth
                            Layout.preferredHeight: implicitHeight
                        }
                    }
                }
            }
        }

        Rectangle {
            anchors.top: scrollView.top
            anchors.left: scrollView.left
            anchors.right: scrollView.right
            height: root.fadeExtent
            visible: root.needsScrolling && scrollView.ScrollBar.vertical.position > autoScrollConstants.scrollThreshold
            z: 10

            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: root.fadeColor
                }

                GradientStop {
                    position: 1
                    color: "transparent"
                }
            }
        }

        Rectangle {
            anchors.bottom: scrollView.bottom
            anchors.left: scrollView.left
            anchors.right: scrollView.right
            height: root.fadeExtent
            visible: root.needsScrolling && (scrollView.ScrollBar.vertical.position + scrollView.ScrollBar.vertical.size) < (1 - autoScrollConstants.scrollThreshold)
            z: 10

            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: "transparent"
                }

                GradientStop {
                    position: 1
                    color: root.fadeColor
                }
            }
        }

        Rectangle {
            anchors.top: scrollView.top
            anchors.bottom: scrollView.bottom
            anchors.left: scrollView.left
            width: root.fadeExtent
            visible: root.needsHorizontalScrolling && scrollView.ScrollBar.horizontal.position > autoScrollConstants.scrollThreshold
            z: 10

            gradient: Gradient {
                orientation: Gradient.Horizontal

                GradientStop {
                    position: 0
                    color: root.fadeColor
                }

                GradientStop {
                    position: 1
                    color: "transparent"
                }
            }
        }

        Rectangle {
            anchors.top: scrollView.top
            anchors.bottom: scrollView.bottom
            anchors.right: scrollView.right
            width: root.fadeExtent
            visible: root.needsHorizontalScrolling && (scrollView.ScrollBar.horizontal.position + scrollView.ScrollBar.horizontal.size) < (1 - autoScrollConstants.scrollThreshold)
            z: 10

            gradient: Gradient {
                orientation: Gradient.Horizontal

                GradientStop {
                    position: 0
                    color: "transparent"
                }

                GradientStop {
                    position: 1
                    color: root.fadeColor
                }
            }
        }

        Text {
            anchors.centerIn: parent
            text: qsTr("No layouts available", "@info zone selector empty state")
            textFormat: Text.PlainText
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textBody
            font.weight: Metrics.weightBody
            visible: !root.stripMode && root.layouts.length === 0
        }
    }
}
