// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// QtQuick is load-bearing here: the Accessible attached type on the combo
// boxes below comes from it, not from Layouts or Kirigami.
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The scrolling Window Handling card, the peer of
 * TilingWindowHandlingCard and SnappingWindowHandlingCard. The hosting page
 * passes its ConfigPage in, and each row binds its setting by anchor. App-wide
 * only like its two siblings: per-context insert position is a rules job (the
 * SetScrollInsertPosition context action).
 *
 * Smart gaps lives here rather than being borrowed from tiling: the gap
 * VALUES are shared and mode-neutral, but whether a single column drops them
 * is per-mode behavior, and scrolling keeps its own under Scrolling.
 */
SettingsCard {
    id: root

    /// The ConfigPage of the hosting page.
    required property QtObject controller

    headerText: PlacementI18n.i18n("Window handling")
    searchAnchor: "scrollingWindowHandling"
    collapsible: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("New window placement")
            searchAnchor: "scrollingNewWindowPlacement"
            description: PlacementI18n.i18n("Where a new window's column enters the strip. Restored windows and per-window rules keep their own position.")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("New window placement")
                controller: root.controller
                anchor: "scrollingNewWindowPlacement"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Group windows of the same application as tabs")
            searchAnchor: "scrollingGroupSameAppAsTabs"
            description: PlacementI18n.i18n("When a window opens and the strip already holds a window of the same application, the new window joins that window's column as a tab instead of taking a column of its own. The column it joins is turned into tabs if it is not already. Per-window rules still take precedence.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Group windows of the same application as tabs")
                controller: root.controller
                anchor: "scrollingGroupSameAppAsTabs"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Smart gaps")
            searchAnchor: "scrollingSmartGaps"
            description: PlacementI18n.i18n("Remove the outer gaps while the strip holds a single column, so that column sits against the screen edge at its own width")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Smart gaps")
                controller: root.controller
                anchor: "scrollingSmartGaps"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Respect minimum size")
            searchAnchor: "scrollingRespectMinimumSize"
            description: PlacementI18n.i18n("Keep columns at least as wide and tall as their windows' minimum size, and grow a column to fit a window that stays larger than it. Both can push other windows off screen.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Respect window minimum size")
                controller: root.controller
                anchor: "scrollingRespectMinimumSize"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Center short columns")
            searchAnchor: "scrollingCenterShortColumns"
            description: PlacementI18n.i18n("Center the windows in a column that does not fill the screen, rather than leaving the unused space at the end of the column")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Center short columns")
                controller: root.controller
                anchor: "scrollingCenterShortColumns"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Restore columns on login")
            searchAnchor: "scrollingRestoreStripsOnLogin"
            description: PlacementI18n.i18n("When windows reopen after a restart, rebuild their columns with the same order, widths, and tab groups")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Restore columns on login")
                controller: root.controller
                anchor: "scrollingRestoreStripsOnLogin"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Restore floated windows to their previous position and size")
            searchAnchor: "scrollingRestoreFloatedOnLogin"
            description: PlacementI18n.i18n("When a floated window reopens, it returns to the position and size it had before, rather than being placed by the compositor. A rule can override this either way, opting individual windows in or out.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Restore floated windows to their previous position and size")
                controller: root.controller
                anchor: "scrollingRestoreFloatedOnLogin"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Keep floating windows above")
            searchAnchor: "scrollingKeepFloatingAbove"
            description: PlacementI18n.i18n("Keep the windows you float stacked above the columns of the strip. A rule that sets a window layer takes precedence for the windows it matches.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Keep floating windows above")
                controller: root.controller
                anchor: "scrollingKeepFloatingAbove"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Sticky windows")
            searchAnchor: "scrollingStickyWindows"
            description: PlacementI18n.i18n("How to handle windows that are shown on all virtual desktops")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Sticky window handling")
                controller: root.controller
                anchor: "scrollingStickyWindows"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Width adjustment step")
            searchAnchor: "scrollingColumnWidthStep"
            description: PlacementI18n.i18n("How far the increase and decrease column width shortcuts resize a column per press, as a share of the strip")

            ConfigIntPercentSlider {
                accessibleName: PlacementI18n.i18n("Column width adjustment step")
                controller: root.controller
                anchor: "scrollingColumnWidthStep"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Height adjustment step")
            searchAnchor: "scrollingWindowHeightStep"
            description: PlacementI18n.i18n("How far the increase and decrease window height shortcuts resize a window per press, as a share of the work area across the strip")

            ConfigIntPercentSlider {
                accessibleName: PlacementI18n.i18n("Window height adjustment step")
                controller: root.controller
                anchor: "scrollingWindowHeightStep"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("View scroll step")
            searchAnchor: "scrollingViewScrollStep"
            description: PlacementI18n.i18n("How far one notch of Meta+Shift+wheel moves the strip without changing focus, as a share of the work area along the strip")

            ConfigIntPercentSlider {
                accessibleName: PlacementI18n.i18n("View scroll step")
                controller: root.controller
                anchor: "scrollingViewScrollStep"
            }
        }
    }
}
