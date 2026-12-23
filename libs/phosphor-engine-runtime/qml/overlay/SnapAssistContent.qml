// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.impl
import Phosphor.Components as Components
import Phosphor.Design

/**
 * Snap assist: after the user puts a window into a zone, each empty zone shows
 * the windows that can fill it. A press on a window puts it into that zone. A
 * press outside the windows closes the surface.
 *
 * The item is in the snapAssistSlot of PassiveOverlayModalSlots. The surface
 * does not take the keyboard. Escape is the global shortcut that cancels a
 * drag, and cancelSnap() then dismisses this surface.
 */
Item {
    id: root

    /// The SurfaceAnimator draws its transition on this item.
    property bool shaderAnchor: true
    property var emptyZones: []
    /// The windows, from candidatesToVariantList in snapassist.cpp: windowId,
    /// compositorHandle, caption (the title), appName, and one of iconName and
    /// iconSource.
    property var candidates: []
    // compositorHandle to URL. C++ writes it apart from `candidates`, so that
    // a picture that arrives does not create the cards again.
    property var thumbnails: ({})
    // C++ writes the same colors on each slot. A zone here is always empty, so
    // it does not use the highlight color.
    property color highlightColor: Components.ZoneColorDefaults.activeZoneColor
    property color inactiveColor: Components.ZoneColorDefaults.inactiveZoneColor
    property color borderColor: Components.ZoneColorDefaults.zoneBorderColor
    property real activeOpacity: 0.3
    property real inactiveOpacity: 0.45
    property int borderWidth: Metrics.lineWidth
    property int borderRadius: Metrics.radiusControl

    signal windowSelected(string windowId, string zoneId, string geometryJson)
    signal dismissRequested

    anchors.fill: parent

    Rectangle {
        anchors.fill: parent
        color: Theme.shade

        MouseArea {
            anchors.fill: parent
            onClicked: root.dismissRequested()
            Accessible.name: qsTr("Dismiss snap assist overlay")
            Accessible.role: Accessible.Button
            Accessible.onPressAction: root.dismissRequested()
        }
    }

    Repeater {
        model: root.emptyZones

        Rectangle {
            id: frame

            required property var modelData
            // Only true, 1 and "true" turn on the colors of the zone, as in
            // ZoneOverlayContent and RenderNodeOverlayContent.
            readonly property bool useCustom: modelData.useCustomColors === true || modelData.useCustomColors === 1 || (typeof modelData.useCustomColors === "string" && modelData.useCustomColors.toLowerCase() === "true")
            readonly property color fill: useCustom && modelData.inactiveColor ? modelData.inactiveColor : root.inactiveColor
            readonly property real fillOpacity: useCustom && modelData.inactiveOpacity !== undefined ? modelData.inactiveOpacity : root.inactiveOpacity
            readonly property int count: root.candidates.length
            // A small zone shows smaller pictures. SnapAssistSizing.h has the
            // largest size, and a compositor sizes its captures from it.
            readonly property real thumb: Math.max(96, Math.min(168, (width - 2 * Metrics.space16 - (count - 1) * Metrics.space12) / Math.max(1, Math.min(count, width > height ? 3 : 2))))

            x: modelData.x || 0
            y: modelData.y || 0
            width: modelData.width || 0
            height: modelData.height || 0
            visible: !!modelData.zoneId && count > 0
            radius: useCustom && modelData.borderRadius !== undefined ? modelData.borderRadius : root.borderRadius
            color: Qt.rgba(fill.r, fill.g, fill.b, fillOpacity)

            function take(windowId: string) {
                if (!windowId || !modelData.zoneId) {
                    root.dismissRequested();
                    return;
                }
                const geometry = modelData.x !== undefined && modelData.y !== undefined ? JSON.stringify({
                    "x": modelData.x,
                    "y": modelData.y,
                    "width": modelData.width,
                    "height": modelData.height
                }) : "{}";
                root.windowSelected(windowId, modelData.zoneId, geometry);
            }

            // The border is over the fill, as in ZoneItem. A border of the frame
            // itself is over the wallpaper, and a dark wallpaper hides it.
            Rectangle {
                objectName: "snapAssistZoneBorder"
                anchors.fill: parent
                radius: frame.radius
                color: "transparent"
                border.width: frame.useCustom && frame.modelData.borderWidth !== undefined ? frame.modelData.borderWidth : root.borderWidth
                border.color: frame.useCustom && frame.modelData.borderColor ? frame.modelData.borderColor : root.borderColor
            }

            // The Flow scrolls when a small zone has too many windows for its
            // height. A press between the windows still reaches the shade.
            Flickable {
                id: scroller

                readonly property int perRow: Math.max(1, Math.min(frame.count, Math.floor((frame.width - 2 * Metrics.space16 + Metrics.space12) / (frame.thumb + Metrics.space12))))

                anchors.centerIn: parent
                width: perRow * frame.thumb + (perRow - 1) * Metrics.space12
                height: Math.min(contentHeight, frame.height - 2 * Metrics.space16)
                contentWidth: width
                contentHeight: flow.implicitHeight
                clip: interactive
                interactive: contentHeight > height
                boundsBehavior: Flickable.StopAtBounds

                Flow {
                    id: flow

                    width: parent.width
                    spacing: Metrics.space12

                    Repeater {
                        model: root.candidates

                        WindowThumb {
                            id: thumb

                            required property var modelData
                            readonly property string thumbnail: (root.thumbnails && root.thumbnails[modelData.compositorHandle]) || ""

                            width: frame.thumb
                            height: Math.round(width * 0.62) + Metrics.lineRow + Metrics.space8
                            text: modelData.appName || modelData.caption || ""
                            Accessible.name: modelData.caption ? qsTr("Snap %1 to this zone").arg(modelData.caption) : qsTr("Snap window to this zone")
                            onClicked: frame.take(modelData.windowId || "")

                            // WindowThumb shows icons of the design system
                            // only, and its picture has no answer for a load
                            // that fails. So the picture and the icon of the
                            // app are here, in the frame of WindowThumb.
                            Item {
                                id: view

                                readonly property bool pictured: picture.status === Image.Ready

                                z: 1
                                x: Metrics.focusWidth
                                y: Metrics.focusWidth
                                width: parent.width - 2 * Metrics.focusWidth
                                height: parent.height - Metrics.lineRow - Metrics.space8 - 2 * Metrics.focusWidth

                                Image {
                                    id: picture

                                    anchors.fill: parent
                                    fillMode: Image.PreserveAspectFit
                                    source: thumb.thumbnail
                                }

                                IconImage {
                                    readonly property real edge: view.pictured ? Metrics.iconLarge : Math.min(48, Math.round(view.height * 0.5))

                                    x: view.pictured ? Metrics.space6 : (view.width - width) / 2
                                    y: view.pictured ? view.height - height - Metrics.space6 : (view.height - height) / 2
                                    width: edge
                                    height: edge
                                    sourceSize: Qt.size(edge, edge)
                                    name: thumb.modelData.iconName || ""
                                    source: thumb.modelData.iconSource || ""
                                    color: "transparent"
                                    Accessible.ignored: true
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
