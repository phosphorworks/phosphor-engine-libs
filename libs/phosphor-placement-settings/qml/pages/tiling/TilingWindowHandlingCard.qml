// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The tiling Window Handling card, shared between the advanced
 * Tiling → Window page and the simple-mode Tiling page. The hosting page
 * passes its ConfigPage in, and each row binds its setting by anchor.
 */
SettingsCard {
    id: root

    /// The ConfigPage of the hosting page.
    required property QtObject controller

    /// True when the selected overflow choice can move windows to another
    /// desktop (AutotileOverflowBehavior::NextDesktop = 3 or
    /// NextScreenThenDesktop = 4).
    readonly property bool canMoveToDesktop: Number(root.controller.values.overflowBehavior) === 3 || Number(root.controller.values.overflowBehavior) === 4

    headerText: PlacementI18n.i18n("Window handling")
    searchAnchor: "windowHandling"
    collapsible: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("New window placement")
            searchAnchor: "newWindowPlacement"
            description: PlacementI18n.i18n("Where newly opened windows appear in the tiling order")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("New window placement")
                controller: root.controller
                anchor: "newWindowPlacement"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Respect minimum size")
            searchAnchor: "respectMinimumSize"
            description: PlacementI18n.i18n("Prevent windows from being resized below their minimum, which may leave gaps")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Respect window minimum size")
                controller: root.controller
                anchor: "respectMinimumSize"
            }
        }

        SettingsSeparator {}

        // Smart gaps is tiling-only and is a plain Setting (not part of
        // the rule-backed shared gap model on the Window Appearance page),
        // so it lives here with the tiling window-handling knobs.
        SettingsRow {
            title: PlacementI18n.i18n("Smart gaps")
            searchAnchor: "smartGaps"
            description: PlacementI18n.i18n("Remove all gaps when only one window is tiled")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Smart gaps")
                controller: root.controller
                anchor: "smartGaps"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Restore untiled windows to their previous position and size")
            searchAnchor: "restoreUntiledWindowsPosition"
            description: PlacementI18n.i18n("When an untiled (floated) window reopens, during the session or after a logout, it returns to the position, size and monitor it was last on instead of wherever the compositor would place it and whatever size the app asked for. A rule can override this either way, opting individual windows in or out.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Restore untiled windows to their previous position and size")
                controller: root.controller
                anchor: "restoreUntiledWindowsPosition"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Keep floating windows above")
            searchAnchor: "keepFloatingAbove"
            description: PlacementI18n.i18n("Keep the windows you float stacked above the tiled windows. A rule that sets a window layer takes precedence for the windows it matches.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Keep floating windows above")
                controller: root.controller
                anchor: "keepFloatingAbove"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Sticky windows")
            searchAnchor: "stickyWindows"
            description: PlacementI18n.i18n("How to handle windows that appear on all desktops")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Sticky windows")
                controller: root.controller
                anchor: "stickyWindows"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Drag behavior")
            searchAnchor: "dragBehavior"
            description: PlacementI18n.i18n("Float converts a dragged tile to free-floating. Reorder keeps it tiled and swaps it into the drop slot.")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Autotile drag behavior")
                Accessible.description: PlacementI18n.i18n("Selects how dragging a tiled window on an autotile screen behaves. Float converts it to free-floating and Reorder keeps it tiled, swapping it into the drop slot.")
                controller: root.controller
                anchor: "dragBehavior"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Overflow behavior")
            searchAnchor: "overflowBehavior"
            description: PlacementI18n.i18n("Float excess leaves extra windows floating. Unlimited tiles all windows. Move choices send overflow windows to another screen or desktop, or float them.")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Autotile overflow behavior")
                Accessible.description: PlacementI18n.i18n("Selects what happens to a new window when the layout is full.")
                controller: root.controller
                anchor: "overflowBehavior"
            }
        }

        SettingsSeparator {
            enabled: root.canMoveToDesktop
        }

        SettingsRow {
            enabled: root.canMoveToDesktop
            title: PlacementI18n.i18n("Show the moved window")
            searchAnchor: "overflowFollowWindow"
            description: PlacementI18n.i18n("When a window moves to another desktop, switch that screen to the desktop and focus the window.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Show the moved window")
                controller: root.controller
                anchor: "overflowFollowWindow"
            }
        }
    }
}
