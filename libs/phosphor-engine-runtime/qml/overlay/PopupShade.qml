// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design

/**
 * The shade of the screen behind a popup card. A press on it asks to close the
 * popup. The effect that shows and hides a popup draws only the card, so the
 * shade has its own fade.
 */
Rectangle {
    id: root

    /// True while the popup hides.
    property bool closing: false
    property bool _shown: false

    signal pressed

    anchors.fill: parent
    color: Theme.shade
    opacity: _shown && !closing ? 1 : 0
    Accessible.role: Accessible.Button
    Accessible.onPressAction: root.pressed()
    Component.onCompleted: root._shown = true

    Behavior on opacity {
        NumberAnimation {
            duration: Motion.fade
        }
    }

    MouseArea {
        anchors.fill: parent
        onClicked: root.pressed()
        Accessible.ignored: true
    }
}
