// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Shaders settings: frame rate, audio spectrum capture, and audio analysis.
Item {
    id: root

    required property QtObject controller
    property PhosphorControl.ApplicationController settingsApp: null

    readonly property QtObject general: root.controller.parts.general
    readonly property QtObject edits: root.controller.parts.edits
    readonly property QtObject _page: root.controller

    property int _rev: 0

    readonly property bool _audioEnabled: PlacementContext.settings ? Boolean(PlacementContext.settings.enableAudioVisualizer) : false
    readonly property var _channelOptions: root.controller.options("audioChannelMode")

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _optionIndex(options, value): int {
        if (!options || options.length === 0)
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === value)
                return i;
        }
        return 0;
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root._page || !root._page.values)
            return false;
        const meta = root._page.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._page.values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _reset(anchor: string): void {
        if (root._page)
            root._page.resetAnchors([anchor]);
    }

    Connections {
        target: root._page

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            // ── Shader Effects ───────────────────────────────────────────
            SettingSection {
                id: shaderEffectsSection

                readonly property string searchAnchor: "shaderEffects"

                objectName: "sectionShaderEffects"
                text: PlacementI18n.i18n("Shader effects")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, shaderEffectsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, shaderEffectsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: frameRateRow

                        readonly property string searchAnchor: "frameRate"

                        objectName: "rowFrameRate"
                        text: PlacementI18n.i18n("Frame rate")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, frameRateRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, frameRateRow)

                        Style.Slider {
                            id: frameRateSlider

                            objectName: "frameRateSlider"
                            from: root.general.shaderFrameRateMin
                            to: root.general.shaderFrameRateMax
                            stepSize: 1
                            decimals: 0
                            suffix: PlacementI18n.i18nc("frames per second, unit appended to a slider value", "fps")
                            Accessible.name: PlacementI18n.i18n("Frame rate")
                            onMoved: PlacementContext.settings.shaderFrameRate = Math.round(value)

                            Binding {
                                target: frameRateSlider
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.shaderFrameRate : root.general.shaderFrameRateMin
                                when: !frameRateSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Audio Spectrum ───────────────────────────────────────────
            SettingSection {
                id: audioSpectrumSection

                readonly property string searchAnchor: "audioSpectrum"

                objectName: "sectionAudioSpectrum"
                text: PlacementI18n.i18n("Audio spectrum")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioSpectrumSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioSpectrumSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: audioSpectrumEnabledRow

                        readonly property string searchAnchor: "audioSpectrumEnabled"

                        objectName: "rowAudioSpectrumEnabled"
                        text: PlacementI18n.i18n("Capture audio spectrum")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioSpectrumEnabledRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioSpectrumEnabledRow)

                        Style.Switch {
                            id: audioVizSwitch

                            objectName: "audioSpectrumSwitch"
                            Accessible.name: PlacementI18n.i18n("Enable audio spectrum")
                            onToggled: PlacementContext.settings.enableAudioVisualizer = checked

                            Binding {
                                target: audioVizSwitch
                                property: "checked"
                                value: root._audioEnabled
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: spectrumBarsRow

                        readonly property string searchAnchor: "spectrumBars"

                        objectName: "rowSpectrumBars"
                        visible: root._audioEnabled
                        text: PlacementI18n.i18n("Spectrum bars")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, spectrumBarsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, spectrumBarsRow)

                        Style.Slider {
                            id: spectrumBarsSlider

                            objectName: "spectrumBarsSlider"
                            from: root.general.audioSpectrumBarCountMin
                            to: root.general.audioSpectrumBarCountMax
                            stepSize: 2
                            decimals: 0
                            Accessible.name: PlacementI18n.i18n("Spectrum bars")
                            onMoved: PlacementContext.settings.audioSpectrumBarCount = Math.round(value)

                            Binding {
                                target: spectrumBarsSlider
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.audioSpectrumBarCount : root.general.audioSpectrumBarCountMin
                                when: !spectrumBarsSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Audio Analysis (active while audio spectrum is on) ───────
            SettingSection {
                id: audioAnalysisSection

                readonly property string searchAnchor: "audioAnalysis"

                objectName: "sectionAudioAnalysis"
                visible: root._audioEnabled
                text: PlacementI18n.i18n("Audio analysis")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioAnalysisSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioAnalysisSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: audioNoiseReductionRow

                        readonly property string searchAnchor: "audioNoiseReduction"

                        objectName: "rowAudioNoiseReduction"
                        text: PlacementI18n.i18n("Noise reduction")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioNoiseReductionRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioNoiseReductionRow)

                        Style.Slider {
                            id: audioNoiseReductionSlider

                            objectName: "audioNoiseReductionSlider"
                            from: root.general.audioNoiseReductionMin
                            to: root.general.audioNoiseReductionMax
                            stepSize: 1
                            decimals: 0
                            Accessible.name: PlacementI18n.i18n("Noise reduction")
                            onMoved: PlacementContext.settings.audioNoiseReduction = Math.round(value)

                            Binding {
                                target: audioNoiseReductionSlider
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.audioNoiseReduction : root.general.audioNoiseReductionMin
                                when: !audioNoiseReductionSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioExtraSmoothingRow

                        readonly property string searchAnchor: "audioExtraSmoothing"

                        objectName: "rowAudioExtraSmoothing"
                        text: PlacementI18n.i18n("Extra smoothing")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioExtraSmoothingRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioExtraSmoothingRow)

                        Style.Slider {
                            id: audioExtraSmoothingSlider

                            objectName: "audioExtraSmoothingSlider"
                            from: root.general.audioExtraSmoothingMin
                            to: root.general.audioExtraSmoothingMax
                            stepSize: 1
                            decimals: 0
                            Accessible.name: PlacementI18n.i18n("Extra smoothing")
                            onMoved: PlacementContext.settings.audioExtraSmoothing = Math.round(value)

                            Binding {
                                target: audioExtraSmoothingSlider
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.audioExtraSmoothing : root.general.audioExtraSmoothingMin
                                when: !audioExtraSmoothingSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioAutosensRow

                        readonly property string searchAnchor: "audioAutosens"

                        objectName: "rowAudioAutosens"
                        text: PlacementI18n.i18n("Automatic gain")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioAutosensRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioAutosensRow)

                        Style.Switch {
                            id: audioAutosensSwitch

                            objectName: "audioAutosensSwitch"
                            Accessible.name: PlacementI18n.i18n("Automatic gain")
                            onToggled: PlacementContext.settings.audioAutosens = checked

                            Binding {
                                target: audioAutosensSwitch
                                property: "checked"
                                value: PlacementContext.settings ? Boolean(PlacementContext.settings.audioAutosens) : false
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioSensitivityRow

                        readonly property string searchAnchor: "audioSensitivity"

                        objectName: "rowAudioSensitivity"
                        text: PlacementI18n.i18n("Sensitivity")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioSensitivityRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioSensitivityRow)

                        Style.Slider {
                            id: audioSensitivitySlider

                            objectName: "audioSensitivitySlider"
                            from: root.general.audioSensitivityMin
                            to: root.general.audioSensitivityMax
                            stepSize: 1
                            decimals: 0
                            Accessible.name: PlacementI18n.i18n("Sensitivity")
                            onMoved: PlacementContext.settings.audioSensitivity = Math.round(value)

                            Binding {
                                target: audioSensitivitySlider
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.audioSensitivity : root.general.audioSensitivityMin
                                when: !audioSensitivitySlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioLowerCutoffRow

                        readonly property string searchAnchor: "audioLowerCutoff"

                        objectName: "rowAudioLowerCutoff"
                        text: PlacementI18n.i18n("Lowest frequency")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioLowerCutoffRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioLowerCutoffRow)

                        Style.Slider {
                            id: audioLowerCutoffSlider

                            objectName: "audioLowerCutoffSlider"
                            from: root.general.audioLowerCutoffHzMin
                            to: root.general.audioLowerCutoffHzMax
                            stepSize: 1
                            decimals: 0
                            suffix: PlacementI18n.i18nc("hertz, unit appended to a slider value", "Hz")
                            Accessible.name: PlacementI18n.i18n("Lowest frequency")
                            onMoved: PlacementContext.settings.audioLowerCutoffHz = Math.round(value)

                            Binding {
                                target: audioLowerCutoffSlider
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.audioLowerCutoffHz : root.general.audioLowerCutoffHzMin
                                when: !audioLowerCutoffSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioHigherCutoffRow

                        readonly property string searchAnchor: "audioHigherCutoff"

                        objectName: "rowAudioHigherCutoff"
                        text: PlacementI18n.i18n("Highest frequency")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioHigherCutoffRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioHigherCutoffRow)

                        Style.Slider {
                            id: audioHigherCutoffSlider

                            objectName: "audioHigherCutoffSlider"
                            from: root.general.audioHigherCutoffHzMin
                            to: root.general.audioHigherCutoffHzMax
                            stepSize: 1
                            decimals: 0
                            suffix: PlacementI18n.i18nc("hertz, unit appended to a slider value", "Hz")
                            Accessible.name: PlacementI18n.i18n("Highest frequency")
                            onMoved: PlacementContext.settings.audioHigherCutoffHz = Math.round(value)

                            Binding {
                                target: audioHigherCutoffSlider
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.audioHigherCutoffHz : root.general.audioHigherCutoffHzMin
                                when: !audioHigherCutoffSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioChannelModeRow

                        readonly property string searchAnchor: "audioChannelMode"

                        objectName: "rowAudioChannelMode"
                        text: PlacementI18n.i18n("Channels")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioChannelModeRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioChannelModeRow)

                        Style.ComboBox {
                            id: audioChannelModeCombo

                            objectName: "audioChannelModeCombo"
                            width: 180
                            model: root._channelOptions.map(o => o.text)
                            Accessible.name: PlacementI18n.i18n("Channels")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = root._optionIndex(root._channelOptions, PlacementContext.settings ? PlacementContext.settings.audioChannelMode : 0);
                            }
                            onActivated: idx => {
                                if (idx >= 0 && idx < root._channelOptions.length)
                                    PlacementContext.settings.audioChannelMode = root._channelOptions[idx].value;
                            }

                            Binding {
                                target: audioChannelModeCombo
                                property: "currentIndex"
                                value: root._optionIndex(root._channelOptions, PlacementContext.settings ? PlacementContext.settings.audioChannelMode : 0)
                                when: !audioChannelModeCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioReverseRow

                        readonly property string searchAnchor: "audioReverse"

                        objectName: "rowAudioReverse"
                        text: PlacementI18n.i18n("Reverse bar order")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioReverseRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioReverseRow)

                        Style.Switch {
                            id: audioReverseSwitch

                            objectName: "audioReverseSwitch"
                            Accessible.name: PlacementI18n.i18n("Reverse bar order")
                            onToggled: PlacementContext.settings.audioReverse = checked

                            Binding {
                                target: audioReverseSwitch
                                property: "checked"
                                value: PlacementContext.settings ? Boolean(PlacementContext.settings.audioReverse) : false
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioMonstercatRow

                        readonly property string searchAnchor: "audioMonstercat"

                        objectName: "rowAudioMonstercat"
                        text: PlacementI18n.i18n("Monstercat filter")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioMonstercatRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioMonstercatRow)

                        Style.Switch {
                            id: audioMonstercatSwitch

                            objectName: "audioMonstercatSwitch"
                            Accessible.name: PlacementI18n.i18n("Monstercat filter")
                            onToggled: PlacementContext.settings.audioMonstercat = checked

                            Binding {
                                target: audioMonstercatSwitch
                                property: "checked"
                                value: PlacementContext.settings ? Boolean(PlacementContext.settings.audioMonstercat) : false
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioWavesRow

                        readonly property string searchAnchor: "audioWaves"

                        objectName: "rowAudioWaves"
                        text: PlacementI18n.i18n("Wave filter")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioWavesRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioWavesRow)

                        Style.Switch {
                            id: audioWavesSwitch

                            objectName: "audioWavesSwitch"
                            Accessible.name: PlacementI18n.i18n("Wave filter")
                            onToggled: PlacementContext.settings.audioWaves = checked

                            Binding {
                                target: audioWavesSwitch
                                property: "checked"
                                value: PlacementContext.settings ? Boolean(PlacementContext.settings.audioWaves) : false
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: audioInputSourceRow

                        readonly property string searchAnchor: "audioInputSource"

                        objectName: "rowAudioInputSource"
                        text: PlacementI18n.i18n("Audio source")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            audioSourceField.focus = false;
                            root._reset(searchAnchor);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, audioInputSourceRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, audioInputSourceRow)

                        Style.TextField {
                            id: audioSourceField

                            objectName: "audioInputSourceField"
                            width: 200
                            height: Metrics.controlHeight
                            Accessible.name: PlacementI18n.i18n("Audio source")
                            onEditingFinished: {
                                if (!PlacementContext.settings)
                                    return;
                                if (root.edits)
                                    root.edits.beginExternal("shaders");
                                try {
                                    PlacementContext.settings.audioInputSource = text;
                                } finally {
                                    if (root.edits)
                                        root.edits.endExternal();
                                }
                            }

                            Binding {
                                target: audioSourceField
                                property: "text"
                                value: PlacementContext.settings ? String(PlacementContext.settings.audioInputSource || "") : ""
                                when: !audioSourceField.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
