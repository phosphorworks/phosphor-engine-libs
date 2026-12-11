// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Scrolling → Quick Shortcuts: the nine Meta+Alt+digit slots as they
 * apply to scrolling monitors, each holding a scrolling template.
 *
 * The rows themselves are the shared QuickLayoutSlotsCard with the scrolling
 * slots, so the snapping and tiling pages stay row-for-row identical.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage. It has no settings, only the
    // quickLayoutSlots part of this mode. settingsApp is declared even though
    // this page does not read it: PageHost passes it to every such page, and
    // assigning it to a page that lacks the property logs an error.
    required property QtObject controller
    required property ApplicationController settingsApp

    contentHeight: mainCol.implicitHeight
    clip: true

    ColumnLayout {
        id: mainCol

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Information
            text: PlacementI18n.i18n("Assign scrolling templates to keyboard shortcuts for quick switching.")
            // Kirigami.InlineMessage defaults to visible: false.
            visible: true
        }

        // Quick Template Shortcuts
        Item {
            Layout.fillWidth: true
            implicitHeight: quickSlotsCard.implicitHeight

            QuickLayoutSlotsCard {
                id: quickSlotsCard

                anchors.fill: parent
                quickSlots: root.controller.parts.quickLayoutSlots
            }
        }
    }
}
