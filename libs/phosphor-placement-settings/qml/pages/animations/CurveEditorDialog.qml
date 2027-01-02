// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/EasingCurve.js" as Easing
import "../../js/FocusReason.js" as FocusReason
import QtQuick
import QtQuick.Templates as T
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Modal popup dialog for full curve editing (drag-handle bezier or spring sliders).
 *
 * Spring axis uses (omega, zeta) per `PhosphorAnimation::Spring`. The
 * `Save as preset…` footer tool saves the working curve through
 * `AnimationsPageController::addUserPreset`, plus the duration the host passes
 * in. That is for easing mode only, since a spring has no duration the user
 * can see.
 */
T.Popup {
    id: root

    required property QtObject animations

    property string eventLabel: ""
    property int timingMode: CurvePresets.timingModeEasing
    property string easingCurve: CurvePresets.defaultEasingCurve
    // (omega, zeta): rad/s and damping ratio, per Spring.h
    property real springOmega: CurvePresets.defaultSpringOmega
    property real springZeta: CurvePresets.defaultSpringZeta
    /// Duration in milliseconds of the event being edited, stamped into a saved
    /// preset alongside the curve.
    property int duration: CurvePresets.defaultDurationMs

    /// Optional overlay parent and host item supplied by the caller.
    property Item overlayParent: null
    property Item hostItem: null
    property Item focusReturnItem: null
    property Item fallbackFocusItem: null

    // Working state, seeded onOpened and cleared onClosed.
    property string _workingCurve: ""
    property real _workingOmega: 0
    property real _workingZeta: 0
    property int _workingMode: CurvePresets.timingModeEasing
    property real _workingDuration: 0
    property bool _dirty: false
    property bool _savingPreset: false
    // The field for the name hands the reason on when it closes.
    property int _saveFocusReason: Qt.OtherFocusReason
    property Item _capturedFocusReturn: null

    readonly property Item _host: root.overlayParent ?? root.parent
    readonly property string title: root.eventLabel.length > 0 ? PlacementI18n.i18nc("@title:window", "Customize curve for %1", root.eventLabel) : PlacementI18n.i18nc("@title:window", "Customize curve")

    signal curveApplied(string curve)
    signal springApplied(real omega, real zeta)

    function _applyAndClose(): void {
        if (!root.opened)
            return;
        if (root._dirty) {
            if (root._workingMode === CurvePresets.timingModeEasing)
                root.curveApplied(root._workingCurve);
            else
                root.springApplied(root._workingOmega, root._workingZeta);
        }
        root.close();
    }

    function _savePreset(): void {
        if (!root.opened || !root._savingPreset)
            return;
        const trimmed = saveNameField.text.trim();
        if (trimmed.length === 0)
            return;

        const profile = {};
        if (root._workingMode === CurvePresets.timingModeEasing) {
            profile.curve = root._workingCurve;
            profile.duration = root._workingDuration;
        } else {
            profile.curve = "spring:" + root._workingOmega.toFixed(2) + "," + root._workingZeta.toFixed(2);
        }
        if (root.animations.addUserPreset(trimmed, profile)) {
            root._endSaving();
        }
    }

    function _endSaving(): void {
        const reason = FocusReason.handOn(dialogCard.Window.activeFocusItem);
        root._savingPreset = false;
        dialogCard.forceActiveFocus(reason);
    }

    function _focusSaveFieldLater(): void {
        if (!root || !root.opened || !root._savingPreset)
            return;
        saveNameField.forceActiveFocus(root._saveFocusReason);
    }

    objectName: "curveEditorDialog"
    modal: true
    dim: true
    focus: true
    padding: 0
    margins: Metrics.space8
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
    anchors.centerIn: parent
    width: {
        const preferred = 620;
        const avail = root._host && root._host.width > 0 ? Math.max(0, root._host.width - 2 * root.margins) : preferred;
        return Math.min(preferred, avail);
    }
    height: {
        const avail = root._host && root._host.height > 0 ? Math.max(0, root._host.height - 2 * root.margins) : dialogCard.implicitHeight;
        return Math.min(dialogCard.implicitHeight, avail);
    }

    Binding {
        target: root
        property: "parent"
        value: root.overlayParent
        when: root.overlayParent !== null
        restoreMode: Binding.RestoreNone
    }

    onVisibleChanged: PlacementWindow.holdHistoryInput(root.hostItem ?? root.parent, root, visible)
    Component.onDestruction: PlacementWindow.holdHistoryInput(root.hostItem ?? root.parent, root, false)

    onAboutToShow: {
        const win = dialogCard.Window.window;
        root._capturedFocusReturn = root.focusReturnItem ?? (win ? win.activeFocusItem : null);
    }

    onOpened: {
        root._savingPreset = false;
        root._workingCurve = root.easingCurve;
        root._workingOmega = root.springOmega;
        root._workingZeta = root.springZeta;
        root._workingMode = root.timingMode;
        root._workingDuration = root.duration;
        root._dirty = false;
        bodyFlickable.contentY = 0;
        dialogCard.forceActiveFocus();
    }

    onClosed: {
        root._workingCurve = "";
        root._workingOmega = 0;
        root._workingZeta = 0;
        root._dirty = false;
        root._savingPreset = false;
        const restoreTarget = root._capturedFocusReturn;
        root._capturedFocusReturn = null;
        root.focusReturnItem = null;
        if (restoreTarget && restoreTarget.parent && restoreTarget.Window.window !== null && restoreTarget.visible && restoreTarget.enabled) {
            restoreTarget.forceActiveFocus(Qt.OtherFocusReason);
        } else if (root.fallbackFocusItem && root.fallbackFocusItem.parent && root.fallbackFocusItem.Window.window !== null && root.fallbackFocusItem.visible && root.fallbackFocusItem.enabled) {
            root.fallbackFocusItem.forceActiveFocus(Qt.OtherFocusReason);
        }
    }

    background: Item {}

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    contentItem: DialogCard {
        id: dialogCard

        readonly property real _maxBodyHeight: {
            const chromeReserve = root._savingPreset ? 184 : 148;
            const avail = root._host && root._host.height > 0 ? Math.max(0, root._host.height - 2 * root.margins - chromeReserve) : 520;
            return avail;
        }

        objectName: "curveEditorCard"
        width: root.width
        title: root.title
        acceptText: PlacementI18n.i18n("Apply")
        rejectText: PlacementI18n.i18n("Cancel")
        onAccepted: root._applyAndClose()
        onRejected: root.close()

        tools: Row {
            spacing: Metrics.space6

            PushButton {
                id: saveAsPresetButton

                objectName: "saveAsPresetButton"
                anchors.verticalCenter: parent.verticalCenter
                flat: true
                icon.name: "star"
                text: PlacementI18n.i18n("Save as preset…")
                Accessible.name: PlacementI18n.i18n("Save current curve as preset")
                visible: !root._savingPreset
                onClicked: {
                    root._saveFocusReason = FocusReason.handOn(saveAsPresetButton.Window.activeFocusItem);
                    root._savingPreset = true;
                    saveNameField.text = "";
                    Qt.callLater(root._focusSaveFieldLater);
                }
            }

            Style.TextField {
                id: saveNameField

                objectName: "savePresetNameField"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._savingPreset
                width: 180
                Accessible.name: PlacementI18n.i18n("Preset name")
                placeholderText: PlacementI18n.i18n("Preset name…")
                Keys.onReturnPressed: event => {
                    event.accepted = true;
                    if (!event.isAutoRepeat)
                        root._savePreset();
                }
                Keys.onEnterPressed: event => {
                    event.accepted = true;
                    if (!event.isAutoRepeat)
                        root._savePreset();
                }
                Keys.onEscapePressed: event => {
                    event.accepted = true;
                    root._endSaving();
                }
            }

            TipIconButton {
                objectName: "confirmSavePresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._savingPreset
                iconName: "check"
                text: PlacementI18n.i18n("Save preset")
                enabled: saveNameField.text.trim().length > 0
                onClicked: root._savePreset()
            }

            TipIconButton {
                objectName: "cancelSavePresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._savingPreset
                iconName: "close"
                text: PlacementI18n.i18n("Cancel saving preset")
                onClicked: root._endSaving()
            }
        }

        Flickable {
            id: bodyFlickable

            width: parent.width
            height: Math.min(bodyColumn.implicitHeight, dialogCard._maxBodyHeight)
            contentWidth: width
            contentHeight: bodyColumn.implicitHeight
            flickableDirection: Flickable.VerticalFlick
            boundsBehavior: Flickable.StopAtBounds
            clip: true

            T.ScrollIndicator.vertical: Style.ScrollIndicator {}

            Column {
                id: bodyColumn

                width: bodyFlickable.width
                spacing: Metrics.gapLoose

                // ── Easing mode ─────────────────────────────────────────────
                EasingPreview {
                    id: easingPreviewInDialog

                    objectName: "easingPreviewInDialog"
                    width: parent.width
                    visible: root._workingMode === CurvePresets.timingModeEasing
                    curve: root._workingCurve
                    animationDuration: root._workingDuration
                    previewEnabled: root.visible && root._workingMode === CurvePresets.timingModeEasing
                    onCurveEdited: newCurve => {
                        root._workingCurve = newCurve;
                        root._dirty = true;
                    }
                }

                SettingGroup {
                    width: parent.width
                    visible: root._workingMode === CurvePresets.timingModeEasing

                    SettingRow {
                        width: parent.width
                        text: PlacementI18n.i18n("Preset")

                        Style.ComboBox {
                            id: dialogCurvePreset

                            objectName: "dialogCurvePresetCombo"
                            width: 196
                            Accessible.name: PlacementI18n.i18n("Easing preset")
                            displayText: currentIndex < 0 ? PlacementI18n.i18n("Custom") : currentText
                            model: CurvePresets.easingStyles.map(s => s.label)
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = CurvePresets.findIndices(root._workingCurve).styleIndex;
                            }
                            onActivated: index => {
                                const dirIdx = dialogDirection.currentIndex >= 0 ? dialogDirection.currentIndex : 1;
                                const curve = CurvePresets.curveForSelection(index, dirIdx);
                                if (curve) {
                                    root._workingCurve = curve;
                                    root._dirty = true;
                                }
                            }

                            Binding {
                                target: dialogCurvePreset
                                property: "currentIndex"
                                value: CurvePresets.findIndices(root._workingCurve).styleIndex
                                when: !dialogCurvePreset.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: dialogCurvePreset.popup
                                property: "width"
                                value: Math.max(dialogCurvePreset.width, 220)
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: dialogCurvePreset.popup
                                property: "x"
                                value: dialogCurvePreset.width - dialogCurvePreset.popup.width
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: dialogCurvePreset.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: dialogCurvePreset.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        text: PlacementI18n.i18n("Direction")
                        enabled: dialogCurvePreset.currentIndex > 0

                        Style.ComboBox {
                            id: dialogDirection

                            objectName: "dialogDirectionCombo"
                            width: 196
                            enabled: dialogCurvePreset.currentIndex > 0
                            Accessible.name: PlacementI18n.i18n("Easing direction")
                            model: CurvePresets.easingDirections.map(d => d.label)
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = CurvePresets.findIndices(root._workingCurve).dirIndex;
                            }
                            onActivated: index => {
                                const styleIdx = dialogCurvePreset.currentIndex;
                                if (styleIdx >= 0) {
                                    const curve = CurvePresets.curveForSelection(styleIdx, index);
                                    if (curve) {
                                        root._workingCurve = curve;
                                        root._dirty = true;
                                    }
                                }
                            }

                            Binding {
                                target: dialogDirection
                                property: "currentIndex"
                                value: CurvePresets.findIndices(root._workingCurve).dirIndex
                                when: !dialogDirection.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: dialogDirection.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: dialogDirection.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        visible: easingPreviewInDialog.curveType.indexOf("elastic") >= 0 || easingPreviewInDialog.curveType.indexOf("bounce") >= 0
                        text: easingPreviewInDialog.curveType.indexOf("elastic") >= 0 ? PlacementI18n.i18n("Overshoot") : PlacementI18n.i18n("Amplitude")

                        Style.Slider {
                            id: amplitudeSlider

                            readonly property bool isElastic: easingPreviewInDialog.curveType.indexOf("elastic") >= 0

                            objectName: "amplitudeSlider"
                            Accessible.name: isElastic ? PlacementI18n.i18n("Overshoot") : PlacementI18n.i18n("Amplitude")
                            from: isElastic ? Easing.minElasticPeak(easingPreviewInDialog.elasticPeriod) : 0.5
                            to: isElastic ? 2 : 3
                            stepSize: 0.05
                            format: v => amplitudeSlider.isElastic ? PlacementI18n.i18nc("a whole-number percentage", "%1%", "+" + Math.round((v - 1) * 100)) : v.toFixed(1)
                            onMoved: {
                                const ct = easingPreviewInDialog.curveType;
                                const amp = value.toFixed(2);
                                if (ct.indexOf("elastic") >= 0) {
                                    const per = easingPreviewInDialog.elasticPeriod.toFixed(2);
                                    root._workingCurve = ct + ":" + amp + "," + per;
                                } else {
                                    root._workingCurve = ct + ":" + amp + "," + easingPreviewInDialog.bouncesCount;
                                }
                                root._dirty = true;
                            }

                            Binding {
                                target: amplitudeSlider
                                property: "value"
                                value: easingPreviewInDialog.curveAmplitude
                                when: !amplitudeSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        visible: easingPreviewInDialog.curveType.indexOf("elastic") >= 0
                        text: PlacementI18n.i18n("Period")

                        Style.Slider {
                            id: periodSlider

                            objectName: "periodSlider"
                            Accessible.name: PlacementI18n.i18n("Period")
                            from: 0.1
                            to: 1
                            stepSize: 0.05
                            decimals: 2
                            onMoved: {
                                const ct = easingPreviewInDialog.curveType;
                                const amp = Easing.clampAmplitude(true, easingPreviewInDialog.curveAmplitude, value).toFixed(2);
                                root._workingCurve = ct + ":" + amp + "," + value.toFixed(2);
                                root._dirty = true;
                            }

                            Binding {
                                target: periodSlider
                                property: "value"
                                value: easingPreviewInDialog.elasticPeriod
                                when: !periodSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        visible: easingPreviewInDialog.curveType.indexOf("bounce") >= 0
                        text: PlacementI18n.i18n("Bounces")

                        Style.Slider {
                            id: bouncesSlider

                            objectName: "bouncesSlider"
                            Accessible.name: PlacementI18n.i18n("Bounces")
                            from: 1
                            to: 8
                            stepSize: 1
                            decimals: 0
                            onMoved: {
                                const ct = easingPreviewInDialog.curveType;
                                const amp = easingPreviewInDialog.curveAmplitude.toFixed(2);
                                root._workingCurve = ct + ":" + amp + "," + Math.round(value);
                                root._dirty = true;
                            }

                            Binding {
                                target: bouncesSlider
                                property: "value"
                                value: easingPreviewInDialog.bouncesCount
                                when: !bouncesSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }

                // ── Spring mode ─────────────────────────────────────────────
                SpringPreview {
                    id: springPreviewInDialog

                    objectName: "springPreviewInDialog"
                    width: parent.width
                    visible: root._workingMode === CurvePresets.timingModeSpring
                    omega: root._workingOmega
                    zeta: root._workingZeta
                    previewEnabled: root.visible && root._workingMode === CurvePresets.timingModeSpring
                }

                SettingGroup {
                    width: parent.width
                    visible: root._workingMode === CurvePresets.timingModeSpring

                    SettingRow {
                        width: parent.width
                        text: PlacementI18n.i18n("Preset")

                        Style.ComboBox {
                            id: springPresetCombo

                            objectName: "springPresetCombo"
                            width: 196
                            Accessible.name: PlacementI18n.i18n("Spring preset")
                            displayText: currentIndex < 0 ? PlacementI18n.i18n("Custom") : currentText
                            model: CurvePresets.springPresets.map(p => p.label)
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = CurvePresets.springPresetIndex(root._workingOmega, root._workingZeta);
                            }
                            onActivated: index => {
                                if (index >= 0 && index < CurvePresets.springPresets.length) {
                                    const p = CurvePresets.springPresets[index];
                                    root._workingOmega = p.omega;
                                    root._workingZeta = p.zeta;
                                    root._dirty = true;
                                }
                            }

                            Binding {
                                target: springPresetCombo
                                property: "currentIndex"
                                value: CurvePresets.springPresetIndex(root._workingOmega, root._workingZeta)
                                when: !springPresetCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: springPresetCombo.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: springPresetCombo.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        text: PlacementI18n.i18n("Speed (ω)")

                        Style.Slider {
                            id: springOmegaSlider

                            objectName: "springOmegaSlider"
                            Accessible.name: PlacementI18n.i18n("Speed")
                            from: root.animations.springOmegaMin
                            to: root.animations.springOmegaMax
                            stepSize: 0.5
                            decimals: 1
                            onMoved: {
                                root._workingOmega = value;
                                root._dirty = true;
                            }

                            Binding {
                                target: springOmegaSlider
                                property: "value"
                                value: root._workingOmega
                                when: !springOmegaSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        text: PlacementI18n.i18n("Damping ratio (ζ)")

                        Style.Slider {
                            id: springZetaSlider

                            objectName: "springZetaSlider"
                            Accessible.name: PlacementI18n.i18n("Damping ratio")
                            from: root.animations.springZetaMin
                            to: root.animations.springZetaMax
                            stepSize: 0.05
                            decimals: 2
                            onMoved: {
                                root._workingZeta = value;
                                root._dirty = true;
                            }

                            Binding {
                                target: springZetaSlider
                                property: "value"
                                value: root._workingZeta
                                when: !springZetaSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
