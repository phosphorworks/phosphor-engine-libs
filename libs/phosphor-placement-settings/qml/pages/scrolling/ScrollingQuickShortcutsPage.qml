// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.placementsettings

// Scrolling > Quick Shortcuts: assign scrolling templates to the nine Meta+Alt+digit
// quick-layout slots.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject quickSlots: root.controller && root.controller.parts ? root.controller.parts.quickLayoutSlots : null

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            InlineMessage {
                width: parent.width
                kind: "info"
                text: PlacementI18n.i18n("Assign scrolling templates to keyboard shortcuts for quick switching.")
            }

            QuickLayoutSlotsCard {
                collapsible: false
                quickSlots: root.quickSlots
            }
        }
    }
}
