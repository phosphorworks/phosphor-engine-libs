// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design

// Stand-in window card for decoration and animation shader previews.
//
// Publishes the shaderAnchor / shaderContentRect capture contract expected by
// SurfaceDecoration and AnimationPreviewPane, with a square opaque body so the
// active decoration pack owns corner rounding.
Item {
    id: root

    property string title: "Window"
    property color backgroundColor: Theme.surface
    readonly property real captureMargin: Math.ceil(Metrics.lineBody * 1.25)

    implicitWidth: Metrics.lineBody * 22
    implicitHeight: Metrics.lineBody * 14

    Item {
        id: captureItem

        property bool shaderAnchor: true
        property rect shaderContentRect: Qt.rect(frame.x, frame.y, frame.width, frame.height)

        objectName: "shaderAnchor"
        anchors.centerIn: parent
        width: root.width + root.captureMargin * 2
        height: root.height + root.captureMargin * 2

        Rectangle {
            anchors.fill: parent
            anchors.margins: root.captureMargin
            color: Qt.rgba(root.backgroundColor.r, root.backgroundColor.g, root.backgroundColor.b, 1.0)
        }

        Item {
            id: frame

            anchors.fill: parent
            anchors.margins: root.captureMargin
            clip: true

            Rectangle {
                id: titleBar

                width: parent.width
                height: Math.max(2, parent.height * 0.2)
                color: Theme.accent

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: titleBar.height * 0.4
                    anchors.right: parent.right
                    anchors.rightMargin: titleBar.height * 0.4
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.title
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    visible: titleBar.height >= 10
                    font.family: Metrics.fontUi
                    font.pixelSize: Math.max(4, titleBar.height * 0.5)
                    font.weight: Metrics.weightStrong
                    color: Theme.ink
                }
            }

            Column {
                anchors.top: titleBar.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: parent.height * 0.06
                spacing: parent.height * 0.05

                Repeater {
                    model: 4

                    Rectangle {
                        required property int index

                        width: parent.width * (index % 2 === 0 ? 0.92 : 0.64)
                        height: Math.max(1, root.height * 0.055)
                        radius: height / 2
                        color: Theme.text
                        opacity: 0.35
                    }
                }

                Rectangle {
                    width: parent.width * 0.45
                    height: Math.max(2, root.height * 0.16)
                    radius: Math.max(1, height * 0.15)
                    color: Theme.success
                }
            }
        }
    }
}
