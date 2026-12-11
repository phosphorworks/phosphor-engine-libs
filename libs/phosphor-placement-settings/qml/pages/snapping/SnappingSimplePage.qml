// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief The simple-mode snapping surface (SimpleOnly counterpart of the
 * Overlay → Behavior page).
 *
 * Leads with the everyday snapping decisions in one card: when the zone
 * overlay appears while dragging (always, or on a held trigger) and Snap
 * Assist (the fill-remaining-zones window picker). The shared
 * SnappingZoneSpanCard, SnappingWindowHandlingCard and SnappingFocusCard
 * follow, so multi-zone spanning, window handling and focus policy are here
 * too. These are the same components the advanced pages host. Left to advanced mode:
 * the overlay's tap-to-toggle latch, the Snap Assist hold trigger, display
 * filtering, overlay appearance, the zone selector, priority, shortcuts and
 * shaders.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage: each setting is bound by its
    // anchor through `controller.values`, and its range and choices come from
    // `controller.meta()` and `controller.options()`. The trigger lists come
    // from its `triggers` part (SnappingTriggers). The data of the page is
    // snappingSimplePageEntries() in pagedata.cpp. settingsApp is declared even though this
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

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Snapping")
            searchAnchor: "snappingSimple"
            // Matches every shared card below it, and the advanced
            // counterpart's lead card. A non-collapsible card at the top of a
            // page of collapsible ones reads as a broken affordance.
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Show zones on every drag")
                    searchAnchor: "simpleActivateOnEveryDrag"
                    description: PlacementI18n.i18n("Show the zone overlay on every window drag without requiring a modifier key or mouse button")

                    SettingsSwitch {
                        id: alwaysActivateSwitch

                        checked: root.controller.parts.triggers.alwaysActivateOnDrag
                        accessibleName: PlacementI18n.i18n("Show zones on every window drag")
                        onToggled: function (newValue) {
                            root.controller.parts.triggers.alwaysActivateOnDrag = newValue;
                        }
                    }
                }

                SettingsSeparator {}

                // Shared row: the same component the advanced Behavior page
                // hosts, so the dual-purpose inversion (with "Show zones on
                // every drag" on, the held trigger HIDES the overlay) is
                // stated once for both surfaces. The wording is this page's
                // own: simple mode talks about showing and hiding zones and
                // leaves "activate" to the advanced page.
                SnappingDragTriggerRow {
                    searchAnchor: "simpleHoldToActivate"
                    controller: root.controller
                    alwaysActive: alwaysActivateSwitch.checked
                    controlPreferredWidth: root.sliderPreferredWidth
                    activeTitle: PlacementI18n.i18n("Hold to hide zones")
                    inactiveTitle: PlacementI18n.i18n("Hold to show zones")
                    activeDescription: PlacementI18n.i18n("Hold a modifier or mouse button while dragging to hide the zone overlay")
                }

                SettingsSeparator {
                    enabled: !alwaysActivateSwitch.checked && !root.controller.values.triggersToggleMode
                }

                // Simple mode gets this row because the bug it fixes is most
                // likely to bite exactly the user who never opens the advanced
                // page: the trigger above is often a mouse button, and it lifts
                // before the drop. Gated on the toggleActivation SETTING rather
                // than on a switch, since simple mode does not show one.
                ConfigTriggerGraceRow {
                    title: PlacementI18n.i18n("Release grace period")
                    searchAnchor: "simpleReleaseGracePeriod"
                    description: PlacementI18n.i18n("How long the zones stay up after you let go of the trigger, so a window dropped just after letting go still snaps. Helps when the trigger is a mouse button released with the drop. Set 0 to turn it off.")
                    accessibleName: PlacementI18n.i18n("Release grace period for showing zones")
                    enabled: !alwaysActivateSwitch.checked && !root.controller.values.triggersToggleMode
                    controller: root.controller
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Snap Assist")
                    searchAnchor: "simpleSnapAssist"
                    description: PlacementI18n.i18n("Offer to fill the remaining empty zones after you snap a window")

                    ConfigSwitch {
                        id: snapAssistFeatureSwitch

                        accessibleName: PlacementI18n.i18n("Snap Assist")
                        controller: root.controller
                        anchor: "simpleSnapAssist"
                    }
                }

                SettingsSeparator {
                    enabled: snapAssistFeatureSwitch.checked
                }

                SettingsRow {
                    enabled: snapAssistFeatureSwitch.checked
                    title: PlacementI18n.i18n("Always show after snapping")
                    searchAnchor: "simpleAlwaysShowAfterSnapping"
                    description: PlacementI18n.i18n("Show the window picker after every snap, without waiting for you to hold anything")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Always show after snapping")
                        controller: root.controller
                        anchor: "simpleAlwaysShowAfterSnapping"
                    }
                }
            }
        }

        // The three cards below are the same components the advanced
        // Snapping pages host, so those rows cannot drift. In the card ABOVE,
        // the hold-trigger row is likewise shared, because its meaning
        // inverts with the switch and the runtime mirrors that inversion. The
        // remaining rows there are this page's own, binding the same settings
        // as the advanced Triggers and Snap Assist cards but with plainer
        // titles and without the advanced pages' extra qualifiers.
        SnappingZoneSpanCard {
            Layout.fillWidth: true
            controller: root.controller
            sliderPreferredWidth: root.sliderPreferredWidth
        }

        SnappingWindowHandlingCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        SnappingFocusCard {
            Layout.fillWidth: true
            controller: root.controller
        }
    }
}
