// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The Zone Span card, shared between the advanced Snapping →
 * Overlay → Behavior page and the simple-mode Snapping page. The hosting
 * page passes its ConfigPage in: the settings are bound by their anchors,
 * and the span modifier list comes from its `triggers` part.
 */
SettingsCard {
    id: card

    /// The ConfigPage of the hosting page.
    required property QtObject controller
    property int sliderPreferredWidth: Kirigami.Units.gridUnit * 16

    headerText: PlacementI18n.i18n("Zone span")
    searchAnchor: "zoneSpan"
    showToggle: true
    toggleChecked: card.controller.values.zoneSpan
    collapsible: true
    onToggleClicked: checked => {
        card.controller.values.zoneSpan = checked;
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("Span modifier")
            searchAnchor: "spanModifier"
            description: PlacementI18n.i18n("Hold a modifier or mouse button while dragging to paint across zones")

            ModifierAndMouseCheckBoxes {
                width: card.sliderPreferredWidth
                acceptMode: acceptModeAll
                triggers: card.controller.parts.triggers.zoneSpanTriggers
                defaultTriggers: card.controller.parts.triggers.defaultZoneSpanTriggers
                tooltipEnabled: false
                onTriggersModified: triggers => {
                    card.controller.parts.triggers.zoneSpanTriggers = triggers;
                }
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Toggle mode")
            searchAnchor: "zoneSpanToggleMode"
            description: PlacementI18n.i18n("Tap the span modifier once to start spanning, tap again to stop, instead of holding it")

            ConfigSwitch {
                id: spanToggleSwitch

                accessibleName: PlacementI18n.i18n("Zone span toggle mode")
                controller: card.controller
                anchor: "zoneSpanToggleMode"
            }
        }

        SettingsSeparator {
            enabled: !spanToggleSwitch.checked
        }

        ConfigTriggerGraceRow {
            title: PlacementI18n.i18n("Release grace period")
            searchAnchor: "zoneSpanReleaseGracePeriod"
            description: PlacementI18n.i18n("How long spanning stays active after the span modifier is released, so a window dropped just after letting go of it still takes the painted zones. Helps when the modifier is a mouse button released with the drop. Set 0 to turn it off.")
            accessibleName: PlacementI18n.i18n("Zone span release grace period")
            enabled: !spanToggleSwitch.checked
            controller: card.controller
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Edge threshold")
            searchAnchor: "edgeThreshold"
            description: PlacementI18n.i18n("Distance from zone edge for multi-zone selection")

            ConfigSpinBox {
                accessibleName: PlacementI18n.i18n("Edge threshold")
                controller: card.controller
                anchor: "edgeThreshold"
            }
        }
    }
}
