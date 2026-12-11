// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

// Snapping → Window → Behavior. How snapped WINDOWS behave: snap-assist (the
// fill-empty-zones picker) and window-handling (restore on login, re-snap on
// resolution change, sticky handling, …).
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage: each setting is bound by its
    // anchor through `controller.values`, and its range and choices come from
    // `controller.meta()` and `controller.options()`. The trigger lists come
    // from its `triggers` part (SnappingTriggers). The data of the page is
    // snappingWindowBehaviorPageEntries() in pagedata.cpp. settingsApp is declared even though this
    // page does not read it: PageHost passes it to every such page, and
    // assigning it to a page that lacks the property logs an error.
    required property QtObject controller
    required property ApplicationController settingsApp
    readonly property int sliderPreferredWidth: Kirigami.Units.gridUnit * 16

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // =================================================================
        // SNAP ASSIST
        // =================================================================
        SettingsCard {
            headerText: PlacementI18n.i18n("Snap Assist")
            searchAnchor: "snapAssist"
            showToggle: true
            toggleChecked: root.controller.values.snapAssist
            collapsible: true
            onToggleClicked: checked => {
                root.controller.values.snapAssist = checked;
            }

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Always show after snapping")
                    searchAnchor: "alwaysShowAfterSnapping"
                    description: PlacementI18n.i18n("Show a window picker after every snap to fill remaining empty zones")

                    ConfigSwitch {
                        id: snapAssistAlwaysSwitch

                        accessibleName: PlacementI18n.i18n("Always show after snapping")
                        controller: root.controller
                        anchor: "alwaysShowAfterSnapping"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Hold to enable")
                    searchAnchor: "holdToEnable"
                    description: PlacementI18n.i18n("Hold this modifier when releasing a window to show the picker for that snap only")
                    enabled: !snapAssistAlwaysSwitch.checked

                    ModifierAndMouseCheckBoxes {
                        width: root.sliderPreferredWidth
                        acceptMode: acceptModeAll
                        triggers: root.controller.parts.triggers.snapAssistTriggers
                        defaultTriggers: root.controller.parts.triggers.defaultSnapAssistTriggers
                        tooltipEnabled: false
                        onTriggersModified: triggers => {
                            root.controller.parts.triggers.snapAssistTriggers = triggers;
                        }
                    }
                }

                SettingsSeparator {
                    enabled: !snapAssistAlwaysSwitch.checked
                }

                ConfigTriggerGraceRow {
                    title: PlacementI18n.i18n("Release grace period")
                    searchAnchor: "snapAssistReleaseGracePeriod"
                    description: PlacementI18n.i18n("How long after the trigger is released a drop still counts as holding it. The picker is decided at the moment you let go of the window, which is when a trigger held by the same hand has usually lifted already. Set 0 to turn it off.")
                    accessibleName: PlacementI18n.i18n("Release grace period for the snap assist picker")
                    enabled: !snapAssistAlwaysSwitch.checked
                    controller: root.controller
                }
            }
        }

        // =================================================================
        // WINDOW HANDLING (shared card — also hosted on SnappingSimplePage)
        // =================================================================
        SnappingWindowHandlingCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        // =================================================================
        // FOCUS (shared card — also hosted on SnappingSimplePage)
        // =================================================================
        SnappingFocusCard {
            Layout.fillWidth: true
            controller: root.controller
        }
    }
}
