// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage, with the data
    // tilingBehaviorPageEntries() in pagedata.cpp. The rows bind each setting
    // by its anchor through it, and the trigger list through its `triggers`
    // part (TilingTriggers). settingsApp is declared even though this page
    // does not read it: PageHost passes it to every such page, and assigning
    // it to a page that lacks the property logs an error.
    required property QtObject controller
    required property ApplicationController settingsApp

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // =================================================================
        // Triggers Card
        // =================================================================
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Triggers")
            searchAnchor: "triggers"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Always re-insert on drag")
                    searchAnchor: "alwaysReinsertOnDrag"
                    description: PlacementI18n.i18n("Dynamically insert dragged windows into the autotile stack at the cursor position without requiring a modifier key or mouse button. The trigger below then floats the window instead.")

                    SettingsSwitch {
                        id: alwaysReinsertSwitch

                        checked: root.controller.parts.triggers.alwaysReinsertIntoStack
                        accessibleName: PlacementI18n.i18n("Always re-insert into stack on drag")
                        onToggled: function (newValue) {
                            root.controller.parts.triggers.alwaysReinsertIntoStack = newValue;
                        }
                    }
                }

                SettingsSeparator {}

                // Dual purpose, like the scrolling twin and the snapping
                // activation triggers (#249): with "Always re-insert on drag"
                // on, the same triggers keep a drag OUT of the stack so the
                // window drops as a floating one (discussion #1162).
                SettingsRow {
                    title: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Hold to float instead") : PlacementI18n.i18n("Hold to re-insert into stack")
                    searchAnchor: "holdToReinsert"
                    description: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Hold a modifier or mouse button while dragging a window to float it instead of inserting it into the autotile stack.") : PlacementI18n.i18n("Hold a modifier or mouse button while dragging a window to dynamically insert it into the autotile stack at the cursor position.")

                    ModifierAndMouseCheckBoxes {
                        width: TriggerLabels.editorPreferredWidth
                        acceptMode: acceptModeAll
                        // See the scrolling twin: the sentinel eats a stored
                        // slot that this list does not show.
                        reservedTriggerSlots: alwaysReinsertSwitch.checked ? 1 : 0
                        triggers: root.controller.parts.triggers.autotileDragInsertTriggers
                        defaultTriggers: root.controller.parts.triggers.defaultAutotileDragInsertTriggers
                        tooltipEnabled: false
                        onTriggersModified: triggers => {
                            root.controller.parts.triggers.autotileDragInsertTriggers = triggers;
                        }
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Toggle mode")
                    searchAnchor: "triggersToggleMode"
                    description: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Tap the trigger once to float the dragged window instead. Tap it again to insert it.") : PlacementI18n.i18n("Tap the re-insert trigger once to activate the stack preview. Tap it again to deactivate.")

                    ConfigSwitch {
                        id: insertToggleSwitch

                        accessibleName: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Toggle mode for floating instead of inserting") : PlacementI18n.i18n("Toggle mode for re-insert into stack")
                        controller: root.controller
                        anchor: "triggersToggleMode"
                    }
                }

                // Hold mode only, inverting with always re-insert, as on the
                // scrolling twin.
                SettingsSeparator {
                    enabled: !insertToggleSwitch.checked
                }

                ConfigTriggerGraceRow {
                    title: PlacementI18n.i18n("Release grace period")
                    searchAnchor: "releaseGracePeriod"
                    description: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("How long a window stays out of the stack after the trigger is released, so a window dropped just after letting go of the trigger still floats. Helps when the trigger is a mouse button released with the drop. Set 0 to turn it off.") : PlacementI18n.i18n("How long the stack preview stays active after the re-insert trigger is released, so a window dropped just after letting go of the trigger still lands in the stack. Helps when the trigger is a mouse button released with the drop. Set 0 to turn it off.")
                    accessibleName: alwaysReinsertSwitch.checked ? PlacementI18n.i18n("Release grace period for floating instead of inserting") : PlacementI18n.i18n("Release grace period for re-insert into stack")
                    enabled: !insertToggleSwitch.checked
                    controller: root.controller
                }
            }
        }

        // =================================================================
        // Window Handling Card (shared — also hosted on TilingSimplePage)
        // =================================================================
        TilingWindowHandlingCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        // =================================================================
        // Focus Card (shared — also hosted on TilingSimplePage)
        // =================================================================
        TilingFocusCard {
            Layout.fillWidth: true
            controller: root.controller
        }
    }
}
