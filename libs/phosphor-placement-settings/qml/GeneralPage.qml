// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage. settingsApp reaches the
    // ExtensionSlot of the host.
    required property QtObject controller
    required property ApplicationController settingsApp

    // The `general` part (GeneralPageController): the slider bounds and the
    // cava probe. The options of each picker come from
    // controller.options(anchor).
    readonly property QtObject general: root.controller.parts.general
    // The app-wide slices this page reads: the advanced mode, the edit
    // actions and the settings transfer.
    readonly property QtObject view: root.controller.parts.view
    readonly property QtObject edits: root.controller.parts.edits
    readonly property QtObject transfer: root.controller.parts.transfer

    // The settings of the session under a name of its own, for a child that
    // declares an `appSettings` property: `appSettings: appSettings` inside
    // that child would resolve to the child's own property.
    readonly property var settingsBackend: PlacementContext.settings

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        // Animations editor moved to its own top-level sidebar entry
        // (Settings → Animations → General). The General page used to
        // host an inline Animations card; that's been removed in the
        // animation-UI rework so there's a single place to edit motion
        // settings rather than two paths editing the same backing fields.

        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // =====================================================================
        // ON-SCREEN DISPLAY CARD
        // =====================================================================
        OsdCard {
            Layout.fillWidth: true
            controller: root.controller
            appSettings: root.settingsBackend
        }

        // The sections that other modules place after the on-screen display
        // card.
        ExtensionSlot {
            Layout.fillWidth: true
            settingsApp: root.settingsApp
            pageId: "placement:general"
            slot: "after:onScreenDisplay"
        }

        // =====================================================================
        // SHADER EFFECTS CARD
        // =====================================================================
        // The frame rate applies to all shader categories (overlay, animation,
        // surface decoration), so this card is global (moved here from
        // Snapping → Overlay Appearance). The card deliberately has no master
        // toggle: shader use is decided per layout (a layout whose shader is
        // "none" draws the rectangle overlay), so a global switch would gate
        // nothing the layouts don't already control. The audio spectrum knobs
        // live in their own card below (Shaders.Audio config group).
        SettingsCard {
            headerText: PlacementI18n.i18n("Shader Effects")
            searchAnchor: "shaderEffects"
            collapsible: true
            // Advanced-only: shader frame-rate tuning is a fine-grained
            // performance knob most users never touch.
            advancedOnly: true
            advancedMode: root.view.advancedMode

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Frame rate")
                    searchAnchor: "frameRate"
                    description: PlacementI18n.i18n("Target refresh rate for shader animations")

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Frame rate")
                        from: root.general.shaderFrameRateMin
                        to: root.general.shaderFrameRateMax
                        tickMarkStepSize: 30
                        value: PlacementContext.settings.shaderFrameRate
                        valueSuffix: " " + PlacementI18n.i18nc("frames per second, unit appended to a slider value", "fps")
                        labelWidth: Kirigami.Units.gridUnit * 4
                        onMoved: value => PlacementContext.settings.shaderFrameRate = Math.round(value)
                    }
                }
            }
        }

        // =====================================================================
        // AUDIO SPECTRUM CARD
        // =====================================================================
        // The enable switch and the bar count (Shaders.Audio), the part of CAVA
        // simple mode keeps. The switch is disabled while cava is missing, and
        // the bar count shows only while the switch is on and cava is present.
        // The values feed both runtimes (daemon overlays and the KWin effect)
        // plus this app's own shader preview. The remaining analysis knobs
        // (smoothing, gain, cutoffs, channels, filters, backend/source) are
        // advanced depth and live in the Audio Analysis card below.
        SettingsCard {
            headerText: PlacementI18n.i18n("Audio Spectrum")
            searchAnchor: "audioSpectrum"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Audio spectrum")
                    searchAnchor: "audioSpectrumEnabled"
                    // A missing cava is reported once, by the warning below.
                    description: PlacementI18n.i18n("Feed audio spectrum data to shaders that support it")

                    SettingsSwitch {
                        id: audioVizSwitch

                        enabled: root.general.cavaAvailable
                        checked: PlacementContext.settings.enableAudioVisualizer
                        accessibleName: PlacementI18n.i18n("Enable CAVA audio spectrum")
                        onToggled: function (newValue) {
                            PlacementContext.settings.enableAudioVisualizer = newValue;
                        }
                    }
                }

                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    type: Kirigami.MessageType.Warning
                    text: PlacementI18n.i18n("CAVA is not installed. Install the <b>cava</b> package to enable audio-reactive shader effects.")
                    visible: !root.general.cavaAvailable
                }

                // One gate per knob stack: disabling a container propagates to
                // every child, and SettingsRow/SettingsSeparator lead their
                // `visible:` binding with `enabled`, so rows AND separators
                // collapse together when the toggle is off (per-row gates left
                // the separators behind as orphaned divider lines).
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    enabled: audioVizSwitch.checked && root.general.cavaAvailable
                    // Hide as well as disable: the rows collapse themselves
                    // via `visible: enabled`, but a visible zero-height
                    // container still costs the parent a spacing slot.
                    visible: audioVizSwitch.checked && root.general.cavaAvailable

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Spectrum bars")
                        searchAnchor: "spectrumBars"
                        description: PlacementI18n.i18n("Number of frequency bands in the audio visualization")

                        SettingsSlider {
                            accessibleName: PlacementI18n.i18n("Spectrum bars")
                            from: root.general.audioSpectrumBarCountMin
                            to: root.general.audioSpectrumBarCountMax
                            stepSize: 2
                            tickMarkStepSize: 16
                            value: PlacementContext.settings.audioSpectrumBarCount
                            valueSuffix: ""
                            labelWidth: Kirigami.Units.gridUnit * 4
                            onMoved: value => PlacementContext.settings.audioSpectrumBarCount = Math.round(value)
                        }
                    }
                }
            }
        }

        // =====================================================================
        // AUDIO ANALYSIS CARD (advanced)
        // =====================================================================
        // The rest of the CAVA analysis parameter set, in its own card so one
        // advancedOnly flag governs the whole block instead of every row
        // carrying its own. The card is gated on the same enable switch and
        // cava presence as the bar-count stack above, and is hidden as well as
        // disabled for the same reason that stack is: a header-only card the
        // user cannot expand still costs the page a largeSpacing slot.
        //
        // The advancedOnly term inside `visible` is required, not redundant. A
        // consumer `visible:` binding REPLACES SettingsCard's own
        // `visible: !advancedOnly || advancedMode`, so
        // omitting it would put the card back in simple mode.
        SettingsCard {
            headerText: PlacementI18n.i18n("Audio Analysis")
            searchAnchor: "audioAnalysis"
            collapsible: true
            advancedOnly: true
            advancedMode: root.view.advancedMode
            visible: (!advancedOnly || advancedMode) && audioVizSwitch.checked && root.general.cavaAvailable

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Noise reduction")
                    searchAnchor: "audioNoiseReduction"
                    description: PlacementI18n.i18n("How smoothly the bars respond. Higher values are slower and calmer while lower values are fast and twitchy.")

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Noise reduction")
                        from: root.general.audioNoiseReductionMin
                        to: root.general.audioNoiseReductionMax
                        tickMarkStepSize: 10
                        value: PlacementContext.settings.audioNoiseReduction
                        valueSuffix: ""
                        labelWidth: Kirigami.Units.gridUnit * 4
                        onMoved: value => PlacementContext.settings.audioNoiseReduction = Math.round(value)
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Extra smoothing")
                    searchAnchor: "audioExtraSmoothing"
                    description: PlacementI18n.i18n("Additional smoothing applied on top of noise reduction")

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Extra smoothing")
                        from: root.general.audioExtraSmoothingMin
                        to: root.general.audioExtraSmoothingMax
                        tickMarkStepSize: 10
                        value: PlacementContext.settings.audioExtraSmoothing
                        labelWidth: Kirigami.Units.gridUnit * 4
                        onMoved: value => PlacementContext.settings.audioExtraSmoothing = Math.round(value)
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Automatic gain")
                    searchAnchor: "audioAutosens"
                    description: PlacementI18n.i18n("Continuously adjusts sensitivity so the bars fill the available range")

                    SettingsSwitch {
                        id: audioAutosensSwitch

                        checked: PlacementContext.settings.audioAutosens
                        accessibleName: PlacementI18n.i18n("Automatic gain")
                        onToggled: function (newValue) {
                            PlacementContext.settings.audioAutosens = newValue;
                        }
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Sensitivity")
                    searchAnchor: "audioSensitivity"
                    description: audioAutosensSwitch.checked ? PlacementI18n.i18n("Starting gain that automatic gain adapts from") : PlacementI18n.i18n("Fixed gain applied to the audio signal")

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Sensitivity")
                        from: root.general.audioSensitivityMin
                        to: root.general.audioSensitivityMax
                        tickMarkStepSize: 50
                        value: PlacementContext.settings.audioSensitivity
                        labelWidth: Kirigami.Units.gridUnit * 4
                        onMoved: value => PlacementContext.settings.audioSensitivity = Math.round(value)
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Lowest frequency")
                    searchAnchor: "audioLowerCutoff"
                    description: PlacementI18n.i18n("Sounds below this frequency are ignored")

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Lowest frequency")
                        from: root.general.audioLowerCutoffHzMin
                        to: root.general.audioLowerCutoffHzMax
                        tickMarkStepSize: 50
                        value: PlacementContext.settings.audioLowerCutoffHz
                        valueSuffix: " " + PlacementI18n.i18nc("hertz, unit appended to a slider value", "Hz")
                        labelWidth: Kirigami.Units.gridUnit * 4
                        onMoved: value => PlacementContext.settings.audioLowerCutoffHz = Math.round(value)
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Highest frequency")
                    searchAnchor: "audioHigherCutoff"
                    description: PlacementI18n.i18n("Sounds above this frequency are ignored")

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Highest frequency")
                        from: root.general.audioHigherCutoffHzMin
                        to: root.general.audioHigherCutoffHzMax
                        tickMarkStepSize: 1000
                        value: PlacementContext.settings.audioHigherCutoffHz
                        valueSuffix: " " + PlacementI18n.i18nc("hertz, unit appended to a slider value", "Hz")
                        labelWidth: Kirigami.Units.gridUnit * 4
                        onMoved: value => PlacementContext.settings.audioHigherCutoffHz = Math.round(value)
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Channels")
                    searchAnchor: "audioChannelMode"
                    description: PlacementI18n.i18n("Stereo shows left and right bars side by side. Mono collapses to one set of bars.")

                    WideComboBox {
                        Accessible.name: PlacementI18n.i18n("Channels")
                        textRole: "text"
                        valueRole: "value"
                        model: root.controller.options("audioChannelMode")
                        storedValue: PlacementContext.settings.audioChannelMode
                        onActivated: PlacementContext.settings.audioChannelMode = currentValue
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Reverse bar order")
                    searchAnchor: "audioReverse"
                    description: PlacementI18n.i18n("Flip the frequency order of the bars")

                    SettingsSwitch {
                        checked: PlacementContext.settings.audioReverse
                        accessibleName: PlacementI18n.i18n("Reverse bar order")
                        onToggled: function (newValue) {
                            PlacementContext.settings.audioReverse = newValue;
                        }
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Monstercat filter")
                    searchAnchor: "audioMonstercat"
                    description: PlacementI18n.i18n("Spreads each bar into its neighbors for a smoother outline")

                    SettingsSwitch {
                        checked: PlacementContext.settings.audioMonstercat
                        accessibleName: PlacementI18n.i18n("Monstercat filter")
                        onToggled: function (newValue) {
                            PlacementContext.settings.audioMonstercat = newValue;
                        }
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Wave filter")
                    searchAnchor: "audioWaves"
                    description: PlacementI18n.i18n("Rounds the spectrum into soft waves")

                    SettingsSwitch {
                        checked: PlacementContext.settings.audioWaves
                        accessibleName: PlacementI18n.i18n("Wave filter")
                        onToggled: function (newValue) {
                            PlacementContext.settings.audioWaves = newValue;
                        }
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Audio backend")
                    searchAnchor: "audioInputMethod"
                    description: PlacementI18n.i18n("Leave on Automatic unless capture fails with the detected backend")

                    WideComboBox {
                        Accessible.name: PlacementI18n.i18n("Audio backend")
                        textRole: "text"
                        valueRole: "value"
                        model: root.controller.options("audioInputMethod")
                        storedValue: PlacementContext.settings.audioInputMethod
                        onActivated: PlacementContext.settings.audioInputMethod = currentValue
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Audio source")
                    searchAnchor: "audioInputSource"
                    description: PlacementI18n.i18n("Capture device or monitor source. Keep it set to auto to follow the default output.")

                    TextField {
                        id: audioSourceField

                        // SettingsRow lays its default children out in a
                        // plain Row positioner, so Layout.* attached
                        // properties are ignored here — set the width
                        // directly or the field renders at implicit width.
                        width: Kirigami.Units.gridUnit * 12
                        Accessible.name: PlacementI18n.i18n("Audio source")
                        // editingFinished also fires on focus loss, and a page
                        // switch that does not move focus first (Ctrl+PgDown)
                        // hides this page AFTER the controller has made the
                        // next page active. Without the envelope, the commit
                        // would mark that next page dirty instead of this one.
                        onEditingFinished: {
                            root.edits.beginExternal("general");
                            PlacementContext.settings.audioInputSource = text;
                            root.edits.endExternal();
                        }

                        // Defer host-driven updates while the user is
                        // typing. A plain `text:` binding re-fires on every
                        // audioInputSourceChanged, focused or not, so it
                        // overwrote the edit in progress before the focus
                        // guard was ever consulted — the guard only started
                        // working once an unfocused change had severed the
                        // binding it was meant to hold back.
                        Binding on text {
                            value: PlacementContext.settings.audioInputSource
                            when: !audioSourceField.activeFocus
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }
        }

        // =====================================================================
        // LAYOUT ASSIGNMENT CARD
        // =====================================================================
        // Mode-neutral: the toggle governs the synthesized default for BOTH the
        // snapping and tiling engines, so it lives on the General page rather
        // than either mode's behavior page.
        SettingsCard {
            headerText: PlacementI18n.i18n("Layout assignment")
            collapsible: true
            searchAnchor: "layoutAssignment"

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Don't assign a layout by default")
                    searchAnchor: "suppressDefaultLayoutAssignment"
                    description: PlacementI18n.i18n("Snapping and tiling stay off until you assign a layout. A rule can re-enable the default per monitor.")

                    SettingsSwitch {
                        checked: PlacementContext.settings.suppressDefaultLayoutAssignment
                        accessibleName: PlacementI18n.i18n("Don't assign a layout by default")
                        onToggled: function (newValue) {
                            PlacementContext.settings.suppressDefaultLayoutAssignment = newValue;
                        }
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Layout switches")
                    searchAnchor: "sessionOnlyLayoutSwitches"
                    description: PlacementI18n.i18n("Remember saves a layout that you select with a shortcut, the layout picker or the zone selector. It also saves a mode change from the mode toggle. This session only keeps these changes until you log out. A layout that you assign on these pages is always saved.")

                    WideComboBox {
                        Accessible.name: PlacementI18n.i18n("Layout switches")
                        textRole: "text"
                        valueRole: "value"
                        model: [
                            {
                                "text": PlacementI18n.i18n("Remember"),
                                "value": false
                            },
                            {
                                "text": PlacementI18n.i18n("This session only"),
                                "value": true
                            }
                        ]
                        storedValue: PlacementContext.settings.sessionOnlyLayoutSwitches
                        onActivated: PlacementContext.settings.sessionOnlyLayoutSwitches = currentValue
                    }
                }
            }
        }

        // =====================================================================
        // WINDOW FILTERING CARD
        // =====================================================================
        // The global size filters previously hosted on the standalone
        // "Exclusions" page. The per-app and per-class lists that used to
        // live there have folded into Rules (Application-subject
        // Exclude rules), so the page itself was deleted; these global
        // knobs survive here because they apply to ALL windows uniformly
        // rather than matching specific applications. The card's transient
        // row is hidden: snapping and tiling have no transient-window
        // setting, because placement leaves dialogs and other transient
        // windows alone (window_filtering.cpp names the one fullscreen
        // exemption).
        WindowFilterCard {
            Layout.fillWidth: true

            showTransientRow: false

            minWidth: PlacementContext.settings.minimumWindowWidth
            minWidthFrom: root.general.minimumWindowWidthMin
            minWidthTo: root.general.minimumWindowWidthMax
            minWidthDescription: PlacementI18n.i18n("Windows narrower than this are excluded")
            minWidthDisabledDescription: PlacementI18n.i18n("Disabled (no width threshold)")
            minWidthAccessibleName: PlacementI18n.i18n("Minimum window width")
            onMinWidthModified: value => {
                PlacementContext.settings.minimumWindowWidth = value;
            }

            minHeight: PlacementContext.settings.minimumWindowHeight
            minHeightFrom: root.general.minimumWindowHeightMin
            minHeightTo: root.general.minimumWindowHeightMax
            minHeightDescription: PlacementI18n.i18n("Windows shorter than this are excluded")
            minHeightDisabledDescription: PlacementI18n.i18n("Disabled (no height threshold)")
            minHeightAccessibleName: PlacementI18n.i18n("Minimum window height")
            onMinHeightModified: value => {
                PlacementContext.settings.minimumWindowHeight = value;
            }
        }

        // =====================================================================
        // CONFIGURATION CARD
        // =====================================================================
        SettingsCard {
            headerText: PlacementI18n.i18n("Configuration")
            searchAnchor: "configuration"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Backup")
                    searchAnchor: "backup"
                    description: PlacementI18n.i18n("Export all settings to a file")

                    Button {
                        text: PlacementI18n.i18n("Export Settings")
                        icon.name: "document-export"
                        Accessible.name: text
                        onClicked: exportConfigDialog.open()
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Restore")
                    searchAnchor: "restore"
                    description: PlacementI18n.i18n("Import settings from a previously exported file")

                    Button {
                        text: PlacementI18n.i18n("Import Settings")
                        icon.name: "document-import"
                        Accessible.name: text
                        onClicked: importConfigDialog.open()
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Reset")
                    description: PlacementI18n.i18n("Restore every setting on every page to its default value")
                    searchAnchor: "resetDefaults"

                    Button {
                        text: PlacementI18n.i18n("Reset to Defaults")
                        icon.name: "document-revert"
                        Accessible.name: text
                        onClicked: defaultsConfirmDialog.open()
                    }
                }
            }
        }
    }

    // Asks before every setting goes back to its default. The reset is
    // staged, so Save or Discard ends it as any other edit.
    Kirigami.PromptDialog {
        id: defaultsConfirmDialog

        title: PlacementI18n.i18n("Restore Defaults")
        subtitle: PlacementI18n.i18n("Are you sure you want to reset all settings to their default values?")
        standardButtons: Kirigami.Dialog.NoButton
        customFooterActions: [
            Kirigami.Action {
                text: PlacementI18n.i18n("Restore Defaults")
                icon.name: "document-revert"
                onTriggered: {
                    defaultsConfirmDialog.close();
                    root.edits.resetAll();
                }
            },
            Kirigami.Action {
                text: PlacementI18n.i18n("Cancel")
                icon.name: "dialog-cancel"
                onTriggered: defaultsConfirmDialog.close()
            }
        ]
        // The back and forward input of the window must not leave the page
        // while the dialog is open.
        onVisibleChanged: PlacementWindow.holdHistoryInput(root, defaultsConfirmDialog, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, defaultsConfirmDialog, false)
    }

    FileDialog {
        id: exportConfigDialog

        title: PlacementI18n.i18n("Export Settings")
        nameFilters: [PlacementI18n.i18n("Settings files (*.json)"), PlacementI18n.i18n("All files (*)")]
        defaultSuffix: "json"
        fileMode: FileDialog.SaveFile
        // Success only. A failure toasts through the transfer's failed() with
        // the reason, which the bool cannot carry.
        onAccepted: {
            if (root.transfer.exportAll(FileUrl.toLocalFile(selectedFile)))
                PlacementWindow.showToast(root, PlacementI18n.i18n("Settings exported"));
        }
    }

    FileDialog {
        id: importConfigDialog

        title: PlacementI18n.i18n("Import Settings")
        nameFilters: [PlacementI18n.i18n("Settings files (*.json *.conf *.ini *.rc)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            if (root.transfer.importAll(FileUrl.toLocalFile(selectedFile)))
                PlacementWindow.showToast(root, PlacementI18n.i18n("Settings imported"));
        }
    }

    // Both transfers report their failures here rather than through the bool:
    // a refused path, a file that vanished, and a file that is not settings at
    // all are the same `false` and want different words.
    Connections {
        function onFailed(reason) {
            PlacementWindow.showToast(root, reason);
        }

        target: root.transfer
    }
}
