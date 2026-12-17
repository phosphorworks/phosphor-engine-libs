// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The scrolling drag re-insert Triggers card, the peer of the
 * Triggers card on the Tiling → Window page. The trigger list and its
 * derived always-re-insert switch go through the `triggers` part of the
 * page (ScrollingTriggers), because the AlwaysActive sentinel lives inside
 * the stored list. The other rows bind their settings by anchor.
 */
SettingsCard {
    id: root

    /// The ConfigPage of the hosting page.
    required property QtObject controller
    // Width for the SettingsRow control slot comes from TriggerLabels, which
    // every trigger editor host shares. Below ~640 px of row width the slot
    // clamp cuts the widget's right edge; shared pre-existing behavior with
    // the tiling twin.

    headerText: PlacementI18n.i18n("Triggers")
    searchAnchor: "scrollingTriggers"
    collapsible: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("Always re-insert on drag")
            searchAnchor: "scrollingAlwaysReinsertOnDrag"
            description: PlacementI18n.i18n("Dragged windows re-insert into the scroll strip at the cursor position without requiring a modifier key or mouse button. The trigger below then floats the window instead.")

            SettingsSwitch {
                id: alwaysReinsertSwitch

                checked: root.controller.parts.triggers.alwaysReinsertIntoStrip
                accessibleName: PlacementI18n.i18n("Always re-insert into strip on drag")
                onToggled: function (newValue) {
                    root.controller.parts.triggers.alwaysReinsertIntoStrip = newValue;
                }
            }
        }

        SettingsSeparator {}

        // Dual purpose, like the snapping activation triggers (#249): with
        // "Always re-insert on drag" on, the same triggers keep a drag OUT of
        // the strip so the window drops as a floating one (discussion #1162).
        // The Toggle mode row below inverts with it.
        SettingsRow {
            title: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Hold to float instead") : PlacementI18n.i18n("Hold to re-insert into strip")
            searchAnchor: "scrollingHoldToReinsert"
            description: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Hold a modifier or mouse button while dragging a window to float it instead of re-inserting it into the strip.") : PlacementI18n.i18n("Hold a modifier or mouse button while dragging a window to insert it into the strip under the cursor. It becomes a new column, or stacks into the column it lands on.")

            ModifierAndMouseCheckBoxes {
                width: TriggerLabels.editorPreferredWidth
                acceptMode: acceptModeAll
                // The always-active sentinel occupies one of the four stored
                // slots and is stripped out of the list below, so Add has to
                // stop one early or the merge silently drops the newest chip.
                reservedTriggerSlots: alwaysReinsertSwitch.checked ? 1 : 0
                triggers: root.controller.parts.triggers.scrollingDragInsertTriggers
                defaultTriggers: root.controller.parts.triggers.defaultScrollingDragInsertTriggers
                tooltipEnabled: false
                onTriggersModified: triggers => {
                    root.controller.parts.triggers.scrollingDragInsertTriggers = triggers;
                }
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Toggle mode")
            searchAnchor: "scrollingTriggersToggleMode"
            description: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Tap the trigger once to float the dragged window instead. Tap it again to re-insert it.") : PlacementI18n.i18n("Tap the re-insert trigger once to activate the strip preview. Tap it again to deactivate.")

            ConfigSwitch {
                id: insertToggleSwitch

                accessibleName: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Toggle mode for floating instead of re-inserting") : PlacementI18n.i18n("Toggle mode for re-insert into strip")
                controller: root.controller
                anchor: "scrollingTriggersToggleMode"
            }
        }

        // Hold mode only, since toggle mode has no release to extend. With
        // "Always re-insert on drag" the grace extends the keep-out instead,
        // so the row inverts with the trigger row above.
        SettingsSeparator {
            enabled: !insertToggleSwitch.checked
        }

        ConfigTriggerGraceRow {
            title: PlacementI18n.i18n("Release grace period")
            searchAnchor: "scrollingReleaseGracePeriod"
            description: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("How long a window stays out of the strip after the trigger is released, so a window dropped just after letting go of the trigger still floats. Helps when the trigger is a mouse button released with the drop. Set 0 to turn it off.") : PlacementI18n.i18n("How long the strip preview stays active after the re-insert trigger is released, so a window dropped just after letting go of the trigger still lands in the strip. Helps when the trigger is a mouse button released with the drop. Set 0 to turn it off.")
            accessibleName: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Release grace period for floating instead of re-inserting") : PlacementI18n.i18n("Release grace period for re-insert into strip")
            enabled: !insertToggleSwitch.checked
            controller: root.controller
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Link columns on side drop")
            searchAnchor: "scrollingDropSideLinks"
            description: PlacementI18n.i18n("Dropping a window in a column's inner side band links it with that column so they center and move together. Turn this off to create a standalone column unless you drop inside an existing linked group.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Link columns on side drop")
                controller: root.controller
                anchor: "scrollingDropSideLinks"
            }
        }
    }
}
