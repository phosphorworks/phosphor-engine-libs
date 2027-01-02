// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import org.phosphor.placementsettings

// One pack in a tab of the Library page. A press opens the dialog of the pack.
T.AbstractButton {
    id: root

    required property var effect
    /// The app uses the pack at one place or more.
    property bool inUse: false

    readonly property int _paramCount: root.effect && root.effect.parameters ? root.effect.parameters.length : 0
    readonly property bool _mine: Boolean(root.effect && root.effect.isUserEffect)

    objectName: root.effect ? "libraryPackCard_" + root.effect.id : "libraryPackCard"
    implicitWidth: 240
    implicitHeight: 84
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    text: root.effect ? String(root.effect.name || root.effect.id || "") : ""
    Accessible.role: Accessible.Button
    Accessible.name: root.text
    Accessible.description: {
        const parts = [params.text];
        if (root._mine)
            parts.push(mineChip.text);
        if (root.inUse)
            parts.push(useChip.text);
        return parts.join(", ");
    }

    Keys.forwardTo: HeldKeys
    Keys.onReturnPressed: event => {
        event.accepted = true;
        if (!event.isAutoRepeat)
            root.clicked();
    }
    Keys.onEnterPressed: event => {
        event.accepted = true;
        if (!event.isAutoRepeat)
            root.clicked();
    }

    background: Rectangle {
        radius: Metrics.radiusCard
        color: Theme.card

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: root.hovered ? Theme.hover : "transparent"

            Behavior on color {
                Tint {}
            }
        }

        FocusRing {
            target: root
            around: parent.radius
        }
    }

    contentItem: Item {
        Text {
            id: title

            x: Metrics.padCard
            y: Metrics.space12
            width: Math.min(implicitWidth, parent.width - 2 * Metrics.padCard - (mineChip.visible ? mineChip.width + Metrics.space8 : 0))
            text: root.text
            textFormat: Text.PlainText
            elide: Text.ElideRight
            color: Theme.text
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textBody
            font.weight: Metrics.weightStrong
        }

        Chip {
            id: mineChip

            anchors.left: title.right
            anchors.leftMargin: Metrics.space8
            anchors.verticalCenter: title.verticalCenter
            visible: root._mine
            text: PlacementI18n.i18nc("@info the user installed this pack", "Mine")
            iconName: "user"
        }

        Text {
            id: params

            x: Metrics.padCard
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Metrics.space12
            text: PlacementI18n.i18np("%n parameter", "%n parameters", root._paramCount)
            textFormat: Text.PlainText
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textLabel
            font.weight: Metrics.weightBody
        }

        Chip {
            id: useChip

            anchors.right: parent.right
            anchors.rightMargin: Metrics.padCard
            anchors.bottom: parent.bottom
            anchors.bottomMargin: Metrics.space10
            visible: root.inUse
            text: PlacementI18n.i18nc("@info the app uses this pack", "In use")
            iconName: "check"
            tone: "accent"
        }
    }
}
