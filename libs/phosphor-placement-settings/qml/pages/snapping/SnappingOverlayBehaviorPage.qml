// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

// Snapping → Overlay → Behavior. The drag-time zone overlay's activation:
// when it shows (triggers), multi-zone span, and which monitors it spans.
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage: each setting is bound by its
    // anchor through `controller.values`, and its range and choices come from
    // `controller.meta()` and `controller.options()`. The trigger lists come
    // from its `triggers` part (SnappingTriggers). The data of the page is
    // snappingOverlayBehaviorPageEntries() in pagedata.cpp. settingsApp is declared even though this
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
        // TRIGGERS
        // =================================================================
        SettingsCard {
            headerText: PlacementI18n.i18n("Triggers")
            searchAnchor: "triggers"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Activate on every drag")
                    searchAnchor: "activateOnEveryDrag"
                    description: PlacementI18n.i18n("Show the zone overlay on every window drag without requiring a modifier key or mouse button")

                    SettingsSwitch {
                        id: alwaysActivateSwitch

                        checked: root.controller.parts.triggers.alwaysActivateOnDrag
                        accessibleName: PlacementI18n.i18n("Activate on every window drag")
                        onToggled: function (newValue) {
                            root.controller.parts.triggers.alwaysActivateOnDrag = newValue;
                        }
                    }
                }

                SettingsSeparator {}

                // Shared row — also hosted on SnappingSimplePage. It owns the
                // dual-purpose inversion (#249): when "Activate on every drag"
                // is on, the same triggers DEACTIVATE the overlay. The Toggle
                // mode row below inverts with it (tap to flip off the
                // implicitly-on overlay).
                SnappingDragTriggerRow {
                    searchAnchor: "holdToActivate"
                    controller: root.controller
                    alwaysActive: alwaysActivateSwitch.checked
                    controlPreferredWidth: root.sliderPreferredWidth
                }

                SettingsSeparator {}

                SettingsRow {
                    readonly property string activeDescription: alwaysActivateSwitch.checked ? PlacementI18n.i18n("Tap the trigger once to hide the overlay, tap again to show it") : PlacementI18n.i18n("Tap the activation trigger once to show the overlay, tap again to hide it")

                    title: PlacementI18n.i18n("Toggle mode")
                    searchAnchor: "triggersToggleMode"
                    description: activeDescription

                    ConfigSwitch {
                        id: toggleActivationSwitch

                        accessibleName: PlacementI18n.i18n("Toggle mode")
                        controller: root.controller
                        anchor: "triggersToggleMode"
                    }
                }

                // Hold mode only: toggle mode has no release to extend, and
                // with "Activate on every drag" the trigger deactivates
                // while held, where a grace would prolong the suppression.
                SettingsSeparator {
                    enabled: !alwaysActivateSwitch.checked && !toggleActivationSwitch.checked
                }

                ConfigTriggerGraceRow {
                    title: PlacementI18n.i18n("Release grace period")
                    searchAnchor: "releaseGracePeriod"
                    description: PlacementI18n.i18n("How long the overlay stays active after the activation trigger is released, so a window dropped just after letting go of the trigger still snaps. Helps when the trigger is a mouse button released with the drop. Set 0 to turn it off.")
                    // Qualified: this page also hosts the zone span card's own
                    // grace row, so a bare "Release grace period" would give a
                    // screen reader two identical control names.
                    accessibleName: PlacementI18n.i18n("Release grace period for drag activation")
                    enabled: !alwaysActivateSwitch.checked && !toggleActivationSwitch.checked
                    controller: root.controller
                }
            }
        }

        // =================================================================
        // ZONE SPAN
        // =================================================================
        // Shared card — also hosted on SnappingSimplePage.
        SnappingZoneSpanCard {
            Layout.fillWidth: true
            controller: root.controller
            sliderPreferredWidth: root.sliderPreferredWidth
        }

        // =================================================================
        // DISPLAY
        // =================================================================
        SettingsCard {
            headerText: PlacementI18n.i18n("Display")
            searchAnchor: "display"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Show zones on all monitors")
                    searchAnchor: "showZonesOnAllMonitors"
                    description: PlacementI18n.i18n("Display zone overlays on every monitor while dragging a window")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Show zones on all monitors")
                        controller: root.controller
                        anchor: "showZonesOnAllMonitors"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Filter by aspect ratio")
                    searchAnchor: "filterByAspectRatio"
                    description: PlacementI18n.i18n("Only show layouts matching the current monitor's aspect ratio")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Filter layouts by aspect ratio")
                        controller: root.controller
                        anchor: "filterByAspectRatio"
                    }
                }
            }
        }
    }
}
