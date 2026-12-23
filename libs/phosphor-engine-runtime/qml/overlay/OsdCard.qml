// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Components as Components
import Phosphor.Design

/**
 * The card that every on-screen display of the engine shows: the `Osd` of the
 * design system at the bottom of the screen, in the center.
 *
 * The surface pack draws the corners, the border and the glow, so the `Osd`
 * has no edge of its own. PopupFrame gives the pack its capture item.
 *
 * `text` is one name or one sentence. A sentence that is too long for one line
 * wraps to a second line. A name below a picture elides.
 */
Item {
    id: root

    property string iconName
    property string text
    /// "error" for an action that the engine did not complete.
    property string kind
    /// True when the card shows a picture above its row. The row is then the
    /// caption of the picture.
    property bool pictured: false
    property int displayDuration: 1500
    /// The part of the screen at its bottom edge that a panel or a dock
    /// reserves. The card stays above it.
    property real bottomInset: 0
    property alias leading: osd.leading
    property alias trailing: extra.data
    default property alias picture: osd.picture

    /// The widest line of text that the card shows.
    readonly property real textRoom: Math.max(1, Math.min(pictured ? 420 : Metrics.readingWidth, width - 2 * Metrics.space48))
    readonly property bool wraps: !pictured && metrics.advanceWidth > textRoom

    /// The card asks its host to hide it: its time is over, or the user
    /// pressed it. The shell host forwards this to the overlay service, which
    /// runs the hide animation of the slot.
    signal dismissRequested

    /// Start the time of the card again. C++ calls this after every show.
    function restartDismissTimer() {
        dismiss.restart();
    }

    anchors.fill: parent
    Accessible.role: kind === "error" ? Accessible.AlertMessage : Accessible.Notification
    Accessible.name: text

    // The timer and a press can both ask for the dismiss. OsdDismissable
    // makes one request of them.
    OsdDismissable {
        id: dismiss

        interval: root.displayDuration
        onRequest: root.dismissRequested()
    }

    TextMetrics {
        id: metrics

        text: root.text
        elide: Text.ElideRight
        elideWidth: root.textRoom
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textRow
        font.weight: Metrics.weightStrong
    }

    Components.PopupFrame {
        id: container

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.max(Metrics.space48, root.bottomInset + Metrics.space24, captureMargin)
        width: Math.ceil(osd.implicitWidth)
        height: Math.ceil(osd.implicitHeight)
        backgroundColor: Theme.surface
        backdropRadius: root.pictured ? Metrics.radiusSurface : Metrics.barHeight / 2

        Osd {
            id: osd

            anchors.fill: parent
            edge: false
            // The PopupFrame draws the body, solid or glass.
            color: "transparent"
            // The card says the same text, also when it wraps.
            Accessible.ignored: true
            iconName: root.iconName
            kind: root.kind
            text: root.pictured ? metrics.elidedText : root.wraps ? "" : root.text

            trailing: Row {
                id: extra

                spacing: Metrics.space10

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.wraps
                    width: root.textRoom
                    text: root.text
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: Theme.text
                    font: metrics.font
                }
            }
        }
    }

    // The surface takes no input while no modal slot is up (see
    // anyInputGrabbing in shellhost_bridge.cpp), so the timer is the usual
    // dismiss. A press arrives here only while a picker is open.
    MouseArea {
        anchors.fill: container
        onClicked: dismiss.fire()
        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Dismiss notification")
        Accessible.onPressAction: dismiss.fire()
    }
}
