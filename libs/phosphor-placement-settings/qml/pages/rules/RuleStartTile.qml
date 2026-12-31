// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design

/**
 * @brief A starting point of a new rule: a name and one sentence.
 *
 * A click selects the tile. A double-click or Return also goes to the next step.
 */
T.AbstractButton {
    id: tile

    required property string label
    required property string description
    required property bool selected

    signal activated

    implicitHeight: words.implicitHeight + 2 * Metrics.space12
    hoverEnabled: true
    onDoubleClicked: tile.activated()
    Keys.onReturnPressed: event => {
        if (!event.isAutoRepeat)
            tile.activated();
    }
    Keys.onEnterPressed: event => {
        if (!event.isAutoRepeat)
            tile.activated();
    }

    Accessible.role: Accessible.RadioButton
    Accessible.name: tile.label
    Accessible.description: tile.description
    Accessible.checked: tile.selected

    background: Rectangle {
        radius: Metrics.radiusCard
        color: Theme.card
        border.width: tile.selected ? 1.5 : 0
        border.color: Theme.accent

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: tile.hovered ? Theme.hover : "transparent"

            Behavior on color {
                Tint {}
            }
        }

        FocusRing {
            target: tile
            around: parent.radius
        }
    }

    contentItem: Item {
        Column {
            id: words

            x: Metrics.padCard
            y: Metrics.space12
            width: parent.width - 2 * Metrics.padCard

            Text {
                width: parent.width
                text: tile.label
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: Theme.text
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textRow
                font.weight: Metrics.weightStrong
            }

            Text {
                width: parent.width
                text: tile.description
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }
        }
    }
}
