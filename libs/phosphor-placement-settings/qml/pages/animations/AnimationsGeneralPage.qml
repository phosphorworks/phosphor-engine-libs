// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

/**
 * @brief Animations -> General: global defaults that apply to every event.
 *
 * The enable toggle and the curve / timing-mode / duration editor live in
 * the shared GlobalTimingDefaultsCard (also hosted by the simple-mode
 * Animations page). This page adds the sequencing and stagger rows to that
 * section as default children, plus the animation window filter below it.
 * Minimum distance is file-only and intentionally has no UI row.
 */
Item {
    id: page

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    readonly property var constants: page.controller.parts.animationConstants

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    objectName: "animationsGeneralPage"

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: content.implicitHeight + 2 * Metrics.pageMargin
        clip: true

        Column {
            id: content

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            InlineMessage {
                objectName: "animationsGeneralInfoBanner"
                width: parent.width
                kind: "info"
                text: PlacementI18n.i18n("These defaults apply to every animation event unless Transitions or Motion defines an override.")
            }

            GlobalTimingDefaultsCard {
                id: defaultsCard

                width: parent.width
                cardSettings: PlacementContext.settings
                controller: page.controller
                collapsible: true

                SettingRow {
                    id: multipleWindowsRow

                    readonly property string searchAnchor: "multipleWindows"

                    objectName: "row_multipleWindows"
                    width: parent.width
                    text: PlacementI18n.i18n("Multiple windows")

                    Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, multipleWindowsRow)
                    Component.onDestruction: SearchAnchors.unregisterAnchor(scroller, searchAnchor, multipleWindowsRow)

                    Style.ComboBox {
                        id: sequenceModeCombo

                        readonly property int cascadeMode: 1

                        objectName: "sequenceModeCombo"
                        width: 180
                        Accessible.name: PlacementI18n.i18n("Multiple windows")
                        enabled: defaultsCard.toggleChecked
                        model: [PlacementI18n.i18n("All at once"), PlacementI18n.i18n("One by one")]
                        onModelChanged: {
                            if (!popup.visible && count > 0)
                                currentIndex = PlacementContext.settings.animationSequenceMode;
                        }
                        onActivated: index => {
                            PlacementContext.settings.animationSequenceMode = index;
                        }

                        Binding {
                            target: sequenceModeCombo
                            property: "currentIndex"
                            value: PlacementContext.settings.animationSequenceMode
                            when: !sequenceModeCombo.popup.visible
                            restoreMode: Binding.RestoreNone
                        }

                        Binding {
                            target: sequenceModeCombo.popup
                            property: "leftMargin"
                            value: Metrics.space8
                            restoreMode: Binding.RestoreNone
                        }

                        Binding {
                            target: sequenceModeCombo.popup
                            property: "rightMargin"
                            value: Metrics.space8
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                SettingRow {
                    id: staggerDelayRow

                    readonly property string searchAnchor: "staggerDelay"

                    objectName: "row_staggerDelay"
                    width: parent.width
                    visible: PlacementContext.settings.animationSequenceMode === sequenceModeCombo.cascadeMode
                    text: PlacementI18n.i18n("Stagger delay")

                    Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, staggerDelayRow)
                    Component.onDestruction: SearchAnchors.unregisterAnchor(scroller, searchAnchor, staggerDelayRow)

                    Style.Slider {
                        id: staggerDelaySlider

                        objectName: "staggerDelaySlider"
                        Accessible.name: PlacementI18n.i18n("Stagger delay")
                        enabled: defaultsCard.toggleChecked
                        from: page.constants.staggerIntervalMin
                        to: page.constants.staggerIntervalMax
                        stepSize: 10
                        suffix: PlacementI18n.i18nc("milliseconds, unit appended to a slider value", "ms")
                        onMoved: PlacementContext.settings.animationStaggerInterval = Math.round(value)

                        Binding {
                            target: staggerDelaySlider
                            property: "value"
                            value: PlacementContext.settings.animationStaggerInterval
                            when: !staggerDelaySlider.pressed
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }

            AnimationWindowFilterCard {
                id: windowFilterCard

                width: parent.width
                controller: page.controller
            }
        }
    }
}
