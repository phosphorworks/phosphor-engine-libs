// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The snapping Window Handling card, shared between the advanced
 * Snapping → Window page and the simple-mode Snapping page. The hosting
 * page passes its ConfigPage in, and each row binds its setting by anchor.
 */
SettingsCard {
    id: card

    /// The ConfigPage of the hosting page.
    required property QtObject controller

    /// True when the selected overflow choice can move windows to another
    /// desktop (SnappingOverflowBehavior::NextDesktop = 3 or
    /// NextScreenThenDesktop = 4).
    readonly property bool canMoveToDesktop: Number(card.controller.values.snappingOverflowBehavior) === 3 || Number(card.controller.values.snappingOverflowBehavior) === 4

    headerText: PlacementI18n.i18n("Window handling")
    searchAnchor: "windowHandling"
    collapsible: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("Re-snap on resolution change")
            searchAnchor: "reSnapOnResolutionChange"
            description: PlacementI18n.i18n("Move windows back to their zones after the screen resolution changes")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Re-snap on resolution change")
                controller: card.controller
                anchor: "reSnapOnResolutionChange"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Open new windows in the last-used zone")
            searchAnchor: "openNewWindowsInLastUsedZone"
            description: PlacementI18n.i18n("Snap every newly opened window into whichever zone you most recently snapped a window into")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Open new windows in the last-used zone")
                controller: card.controller
                anchor: "openNewWindowsInLastUsedZone"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Auto-assign new windows for all layouts")
            searchAnchor: "autoAssignNewWindowsAllLayouts"
            description: PlacementI18n.i18n("Fill the first empty zone when a new window opens. When on, this overrides each layout's individual auto-assign toggle and applies to every layout.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Auto-assign new windows for all layouts")
                controller: card.controller
                anchor: "autoAssignNewWindowsAllLayouts"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Overflow behavior")
            searchAnchor: "snappingOverflowBehavior"
            description: PlacementI18n.i18n("When auto-assign fills every zone, Leave on this screen uses normal fallback. Move choices send the window to another screen or desktop with an empty zone.")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Snapping overflow behavior")
                Accessible.description: PlacementI18n.i18n("Selects what happens to a new window when auto-assign is on and every zone is full.")
                controller: card.controller
                anchor: "snappingOverflowBehavior"
            }
        }

        SettingsSeparator {
            enabled: card.canMoveToDesktop
        }

        SettingsRow {
            enabled: card.canMoveToDesktop
            title: PlacementI18n.i18n("Show the moved window")
            searchAnchor: "snappingOverflowFollowWindow"
            description: PlacementI18n.i18n("When a window moves to another desktop, switch that screen to the desktop and focus the window.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Show the moved window")
                controller: card.controller
                anchor: "snappingOverflowFollowWindow"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Restore size on unsnap")
            searchAnchor: "restoreSizeOnUnsnap"
            description: PlacementI18n.i18n("Return a window to its original size when dragged out of a zone")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Restore original size on unsnap")
                controller: card.controller
                anchor: "restoreSizeOnUnsnap"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Restore windows to their previous zone")
            searchAnchor: "restoreWindowsToPreviousZone"
            description: PlacementI18n.i18n("When an app reopens, during the session or after a logout, return it to the zone it was last snapped in")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Restore windows to their previous zone")
                controller: card.controller
                anchor: "restoreWindowsToPreviousZone"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Restore unsnapped windows to their previous position and size")
            searchAnchor: "restoreUnsnappedWindowsPosition"
            description: PlacementI18n.i18n("When an unsnapped window reopens, during the session or after a logout, it returns to the position, size and monitor it was last on instead of wherever the compositor would place it and whatever size the app asked for. A rule can override this either way, opting individual windows in or out.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Restore unsnapped windows to their previous position and size")
                controller: card.controller
                anchor: "restoreUnsnappedWindowsPosition"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Keep floating windows above")
            searchAnchor: "keepFloatingAbove"
            description: PlacementI18n.i18n("Keep the windows you float stacked above the windows snapped into zones. A rule that sets a window layer takes precedence for the windows it matches.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Keep floating windows above")
                controller: card.controller
                anchor: "keepFloatingAbove"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Unfloat to a zone when there is no previous zone")
            searchAnchor: "unfloatToZoneFallback"
            description: PlacementI18n.i18n("When you unfloat a window with no zone to return to on its monitor and desktop, snap it to a fallback zone (last used, then first empty, then the first zone) instead of leaving it floating.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Unfloat to a zone when there is no previous zone")
                controller: card.controller
                anchor: "unfloatToZoneFallback"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Sticky windows")
            searchAnchor: "stickyWindows"
            description: PlacementI18n.i18n("How to handle windows that appear on all desktops")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Sticky windows")
                controller: card.controller
                anchor: "stickyWindows"
            }
        }
    }
}
