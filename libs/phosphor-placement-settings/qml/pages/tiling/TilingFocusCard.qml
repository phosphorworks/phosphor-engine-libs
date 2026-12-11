// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The tiling Focus card, shared between the advanced
 * Tiling → Window page and the simple-mode Tiling page. The hosting page
 * passes its ConfigPage in, and each row binds its setting by anchor.
 */
SettingsCard {
    id: root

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
            description: PlacementI18n.i18n("Focus a window when it opens")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Focus newly opened windows")
                controller: root.controller
                anchor: "focusNewWindows"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Focus follows mouse")
            searchAnchor: "focusFollowsMouse"
            description: PlacementI18n.i18n("Moving the mouse pointer over a window gives it focus")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Focus follows mouse pointer")
                controller: root.controller
                anchor: "focusFollowsMouse"
            }
        }
    }
}
