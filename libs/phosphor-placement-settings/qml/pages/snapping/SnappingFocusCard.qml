// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The snapping Focus card, shared between the advanced
 * Snapping → Window page and the simple-mode Snapping page. The hosting
 * page passes its ConfigPage in, and each row binds its setting by anchor.
 */
SettingsCard {
    id: card

    /// The ConfigPage of the hosting page.
    required property QtObject controller

    headerText: PlacementI18n.i18n("Focus")
    searchAnchor: "focus"
    collapsible: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("Focus new windows")
            searchAnchor: "focusNewWindows"
            description: PlacementI18n.i18n("Focus a window when it is automatically placed into a zone on open")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Focus newly placed windows")
                controller: card.controller
                anchor: "focusNewWindows"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Focus follows mouse")
            searchAnchor: "focusFollowsMouse"
            description: PlacementI18n.i18n("Moving the mouse pointer over a snapped window gives it focus")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Snapped window focus follows mouse pointer")
                controller: card.controller
                anchor: "focusFollowsMouse"
            }
        }
    }
}
