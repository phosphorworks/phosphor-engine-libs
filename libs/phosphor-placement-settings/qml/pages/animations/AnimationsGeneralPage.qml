// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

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
 * Animations page). This page adds the sequencing, stagger and
 * minimum-distance rows to that section as default children, plus the
 * animation window filter below it.
 */
Item {
    id: page

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    readonly property var constants: page.controller.parts.animationConstants
    property bool _syncingSpinBoxes: false
    property bool _writingMinDistance: false

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _parseThresholdSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        if (trimmed.toLowerCase() === PlacementI18n.i18n("Off").toLowerCase())
            return Math.max(minVal, Math.min(maxVal, 0));
        const pxUnit = PlacementI18n.i18nc("pixel unit", "px").toLowerCase();
        const cleaned = pxUnit.length > 0 && trimmed.toLowerCase().endsWith(pxUnit) ? trimmed.slice(0, trimmed.length - pxUnit.length).trim() : trimmed;
        try {
            const parsed = Number.fromLocaleString(locale, cleaned);
            if (isFinite(parsed))
                return Math.max(minVal, Math.min(maxVal, Math.round(parsed)));
        } catch (e) {}
        return fallback;
    }

    function _syncSpinEditor(spin: var, targetValue: int): void {
        if (!spin)
            return;
        try {
            page._syncingSpinBoxes = true;
            spin.focus = false;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
        } finally {
            page._syncingSpinBoxes = false;
        }
    }

    objectName: "animationsGeneralPage"

    Connections {
        target: PlacementContext.settings

        function onAnimationMinDistanceChanged() {
            if (!page._writingMinDistance && !page._syncingSpinBoxes)
                page._syncSpinEditor(minDistanceSpin, PlacementContext.settings.animationMinDistance);
        }
    }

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
                text: PlacementI18n.i18n("These defaults apply to every animation event unless a sub-page (Windows, OSDs, Desktops, etc.) defines its own override.")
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
                    Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, multipleWindowsRow)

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
                    Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, staggerDelayRow)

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

                SettingRow {
                    id: minimumDistanceRow

                    readonly property string searchAnchor: "minimumDistance"

                    objectName: "row_minimumDistance"
                    width: parent.width
                    text: PlacementI18n.i18n("Minimum distance")

                    Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, minimumDistanceRow)
                    Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, minimumDistanceRow)

                    Style.SpinBox {
                        id: minDistanceSpin

                        objectName: "minimumDistanceSpin"
                        width: 148
                        Accessible.name: PlacementI18n.i18n("Minimum distance")
                        enabled: defaultsCard.toggleChecked
                        from: page.constants.minDistanceMin
                        to: page.constants.minDistanceMax
                        stepSize: 5
                        editable: true
                        validator: null
                        suffix: value > 0 ? PlacementI18n.i18nc("pixel unit", "px") : ""
                        textFromValue: (value, locale) => value <= 0 ? PlacementI18n.i18n("Off") : Number(value).toLocaleString(locale, "f", 0)
                        valueFromText: (text, locale) => page._parseThresholdSpin(text, locale, minDistanceSpin.value, page.constants.minDistanceMin, page.constants.minDistanceMax)
                        onValueModified: {
                            if (page._syncingSpinBoxes)
                                return;
                            page._writingMinDistance = true;
                            try {
                                PlacementContext.settings.animationMinDistance = value;
                            } finally {
                                page._writingMinDistance = false;
                            }
                        }

                        Binding {
                            target: minDistanceSpin
                            property: "value"
                            value: PlacementContext.settings.animationMinDistance
                            when: !minDistanceSpin.activeFocus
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
