// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Animated box on a track rail, shared between EasingPreview and SpringPreview.
 *
 * Required properties:
 *   - boxSize: int, the side length of the animated box
 *
 * Read-only alias:
 *   - animBox: Rectangle, the animated box element (set .x from external timer)
 */
Item {
    id: root

    required property int boxSize
    readonly property alias animBox: animBox

    Accessible.name: PlacementI18n.i18n("Animation preview track")

    // Track rail
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: root.boxSize / 2
        anchors.rightMargin: root.boxSize / 2
        height: Metrics.space2
        radius: height / 2
        color: Theme.tint(Theme.muted, 0.45)
    }

    // Start marker
    Rectangle {
        x: root.boxSize / 2 - 1
        anchors.verticalCenter: parent.verticalCenter
        width: Metrics.space2
        height: Math.max(Metrics.space12, Math.round(root.boxSize * 0.75))
        radius: 1
        color: Theme.tint(Theme.muted, 0.45)
    }

    // End marker
    Rectangle {
        x: parent.width - root.boxSize / 2 - 1
        anchors.verticalCenter: parent.verticalCenter
        width: Metrics.space2
        height: Math.max(Metrics.space12, Math.round(root.boxSize * 0.75))
        radius: 1
        color: Theme.tint(Theme.muted, 0.45)
    }

    // Animated box
    Rectangle {
        id: animBox

        width: root.boxSize
        height: root.boxSize
        radius: Math.max(Metrics.space4, Math.round(root.boxSize / 5))
        y: (parent.height - height) / 2
        x: 0
        color: Theme.accent
    }
}
