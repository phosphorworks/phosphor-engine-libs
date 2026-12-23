// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief Position and trigger-distance card for a zone selector variant.
 *
 * Shared by the snapping selector (ZoneSelectorSection) and the scrolling
 * strip selector (ScrollingZoneSelectorSection). The two pages give their
 * settings the same anchors and their overrides the same keys and sections,
 * so this card never touches variant-specific names.
 */
Item {
    id: root

    /// The ConfigPage of the host page, with its `scope` and `overrides` parts.
    required property QtObject controller
    /// The host's PerScreenOverrideHelper.
    required property QtObject scopeHelper
    required property bool featureEnabled
    readonly property int effectivePosition: scopeHelper.value("popupPosition", "Position")
    readonly property int effectiveTriggerDistance: scopeHelper.value("triggerDistance", "TriggerDistance")
    readonly property var triggerDistanceMeta: controller.meta("triggerDistance")

    Layout.fillWidth: true
    implicitHeight: positionCard.implicitHeight

    ScopedSettingsCard {
        id: positionCard

        anchors.fill: parent
        enabled: root.featureEnabled
        headerText: PlacementI18n.i18n("Position and trigger")
        searchAnchor: "positionTrigger"
        collapsible: true
        scope: root.controller.parts.scope
        scopeOverrides: root.controller.parts.overrides
        scopeSection: "position"

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.largeSpacing

            // Centered position picker with description
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: positionPicker.height + Kirigami.Units.gridUnit * 2

                PositionPicker {
                    id: positionPicker

                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.top
                    position: root.effectivePosition
                    onPositionSelected: function (newPosition) {
                        root.scopeHelper.write("popupPosition", "Position", newPosition);
                    }
                }

                Label {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: positionPicker.bottom
                    anchors.topMargin: Kirigami.Units.smallSpacing
                    text: PlacementI18n.i18n("Choose where the popup appears on screen")
                    opacity: 0.7
                    font.pointSize: SmallText.pointSize
                }
            }

            SettingsSeparator {}

            // Trigger distance
            SettingsRow {
                title: PlacementI18n.i18n("Trigger distance")
                searchAnchor: "triggerDistance"
                description: PlacementI18n.i18n("How close to the screen edge before the popup appears")

                RowLayout {
                    spacing: Kirigami.Units.smallSpacing

                    Slider {
                        id: triggerSlider

                        Layout.preferredWidth: Kirigami.Units.gridUnit * 10
                        from: root.triggerDistanceMeta.minimum
                        to: root.triggerDistanceMeta.maximum
                        stepSize: 10
                        Accessible.name: PlacementI18n.i18n("Trigger distance")
                        onMoved: root.scopeHelper.write("triggerDistance", "TriggerDistance", value)

                        Binding on value {
                            value: root.effectiveTriggerDistance
                            when: !triggerSlider.pressed
                            restoreMode: Binding.RestoreNone
                        }
                    }

                    Label {
                        text: PlacementI18n.i18nc("pixel-unit suffix after slider value", "%1 px", root.effectiveTriggerDistance)
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 3 + Kirigami.Units.largeSpacing
                        horizontalAlignment: Text.AlignRight
                        font: Kirigami.Theme.fixedWidthFont
                    }
                }
            }
        }
    }
}
