// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Tiling > General: live active-algorithm preview, Main area (per-screen),
// dynamic active-algorithm custom parameters, and All screens resize step.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property int _rev: root.controller ? root.controller.revision : 0
    readonly property var _screens: root.controller ? root.controller.screens : []
    readonly property string _currentScreen: root.controller ? root.controller.currentScreen : ""
    readonly property bool _currentScreenModified: {
        void root._rev;
        return root.controller ? root.controller.currentScreenModified : false;
    }
    readonly property string _activeAlgorithmName: root.controller ? root.controller.activeAlgorithmName : ""
    readonly property bool _activeSupportsSplitRatio: root.controller ? root.controller.activeSupportsSplitRatio : true
    readonly property bool _activeSupportsMasterCount: root.controller ? root.controller.activeSupportsMasterCount : true
    readonly property bool _activeSupportsSingleWindow: root.controller ? root.controller.activeSupportsSingleWindow : false
    readonly property var _customParams: root.controller ? root.controller.customParams : []
    readonly property var _previewWindows: root.controller ? root.controller.previewWindows : []

    readonly property var _splitRatioMeta: root.controller ? root.controller.meta("splitRatio") : ({})
    readonly property var _masterCountMeta: root.controller ? root.controller.meta("masterCount") : ({})
    readonly property var _maxWindowsMeta: root.controller ? root.controller.meta("maxWindows") : ({})
    readonly property var _splitRatioStepMeta: root.controller ? root.controller.meta("splitRatioStep") : ({})

    readonly property int _splitRatioPercent: {
        void root._rev;
        const fallback = Math.round(Number(root._splitRatioMeta.defaultValue ?? 0.5) * 100);
        if (!root.controller)
            return fallback;
        return Math.round(Number(root.controller.effectiveValue("splitRatio")) * 100);
    }
    readonly property int _masterCount: {
        void root._rev;
        const fallback = Number(root._masterCountMeta.defaultValue ?? 1);
        if (!root.controller)
            return fallback;
        return Math.round(Number(root.controller.effectiveValue("masterCount")));
    }
    readonly property int _maxWindows: {
        void root._rev;
        const fallback = Number(root._maxWindowsMeta.defaultValue ?? 5);
        if (!root.controller)
            return fallback;
        return Math.round(Number(root.controller.effectiveValue("maxWindows")));
    }
    readonly property int _singleWindowAspect: {
        void root._rev;
        if (!root.controller)
            return 0;
        return Math.round(Number(root.controller.effectiveValue("singleWindowAspect")));
    }
    readonly property int _splitRatioStepPercent: {
        void root._rev;
        const fallback = Math.round(Number(root._splitRatioStepMeta.defaultValue ?? 0.05) * 100);
        if (!root.controller)
            return fallback;
        return Math.round(Number(root.controller.effectiveValue("splitRatioStep")) * 100);
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        return root.controller ? root.controller.isRowModified(anchor) : false;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetRow(anchor);
    }

    function _setScoped(anchor: string, value): void {
        if (root.controller)
            root.controller.setScopedValue(anchor, value);
    }

    function _customParamValue(paramName: string): var {
        void root._rev;
        return root.controller ? root.controller.customParamValue(paramName) : undefined;
    }

    function _isCustomParamModified(paramName: string): bool {
        void root._rev;
        return root.controller ? root.controller.isCustomParamModified(paramName) : false;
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

            // ── Live active-algorithm preview card ───────────────────────
            Rectangle {
                id: previewCard

                objectName: "tilingPreviewCard"
                width: parent.width
                height: previewCardColumn.implicitHeight + 2 * Metrics.space12
                radius: Metrics.radiusCard
                color: Theme.card
                border.width: Metrics.lineWidth
                border.color: Theme.line

                Column {
                    id: previewCardColumn

                    x: Metrics.padCard
                    y: Metrics.space12
                    width: Math.max(0, parent.width - 2 * Metrics.padCard)
                    spacing: Metrics.space8

                    Text {
                        width: parent.width
                        visible: root._activeAlgorithmName.length > 0
                        text: root._activeAlgorithmName
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textCaption
                        font.weight: Metrics.weightStrong
                    }

                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.max(0, Math.min(parent.width, 264))
                        height: 148
                        radius: Metrics.radiusInner
                        color: Theme.desktop

                        LayoutPreview {
                            id: livePreview

                            readonly property bool _sized: width > 0 && height > 0

                            objectName: "tilingLivePreview"
                            x: Metrics.space6
                            y: Metrics.space6
                            width: Math.max(0, parent.width - 2 * Metrics.space6)
                            height: Math.max(0, parent.height - 2 * Metrics.space6)
                            windowColor: Theme.field
                            windows: _sized ? root._previewWindows : []
                        }
                    }
                }
            }

            // ── Main area (per-screen) ───────────────────────────────────
            SettingSection {
                id: mainAreaSection

                objectName: "sectionMainArea"
                text: qsTr("Main area")

                trailing: ScreenBar {
                    id: screenBar

                    objectName: "tilingScreenBar"
                    screens: root._screens
                    currentScreen: root._currentScreen
                    currentScreenModified: root._currentScreenModified
                    onScreenPicked: screenId => {
                        if (root.controller)
                            root.controller.currentScreen = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        if (root.controller)
                            root.controller.resetScreenOverrides(screenId);
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor("mainArea", mainAreaSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("mainArea", mainAreaSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: splitRatioRow

                        objectName: "rowSplitRatio"
                        enabled: root._activeSupportsSplitRatio
                        text: qsTr("Main area size")
                        modified: root._isModified("splitRatio")
                        onReset: root._reset("splitRatio")

                        Component.onCompleted: scroller.registerSearchAnchor("splitRatio", splitRatioRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("splitRatio", splitRatioRow)

                        Style.Slider {
                            id: splitRatioSlider

                            objectName: "splitRatioSlider"
                            from: Math.round(Number(root._splitRatioMeta.minimum ?? 0.1) * 100)
                            to: Math.round(Number(root._splitRatioMeta.maximum ?? 0.9) * 100)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("%")
                            Accessible.name: qsTr("Main area size")
                            onMoved: root._setScoped("splitRatio", Math.round(value) / 100)

                            Binding {
                                target: splitRatioSlider
                                property: "value"
                                value: root._splitRatioPercent
                                when: !splitRatioSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: masterCountRow

                        objectName: "rowMasterCount"
                        enabled: root._activeSupportsMasterCount
                        text: qsTr("Windows in main area")
                        modified: root._isModified("masterCount")
                        onReset: {
                            masterCountSpinBox.focus = false;
                            root._reset("masterCount");
                        }

                        Component.onCompleted: scroller.registerSearchAnchor("masterCount", masterCountRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("masterCount", masterCountRow)

                        Style.SpinBox {
                            id: masterCountSpinBox

                            objectName: "masterCountSpinBox"
                            from: Math.round(Number(root._masterCountMeta.minimum ?? 1))
                            to: Math.round(Number(root._masterCountMeta.maximum ?? 5))
                            Accessible.name: qsTr("Windows in main area")
                            onValueModified: root._setScoped("masterCount", value)

                            Binding {
                                target: masterCountSpinBox
                                property: "value"
                                value: root._masterCount
                                when: !masterCountSpinBox.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: maxWindowsRow

                        objectName: "rowMaxWindows"
                        text: qsTr("Maximum windows")
                        modified: root._isModified("maxWindows")
                        onReset: {
                            maxWindowsSpinBox.focus = false;
                            root._reset("maxWindows");
                        }

                        Component.onCompleted: scroller.registerSearchAnchor("maxWindows", maxWindowsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("maxWindows", maxWindowsRow)

                        Style.SpinBox {
                            id: maxWindowsSpinBox

                            objectName: "maxWindowsSpinBox"
                            from: Math.round(Number(root._maxWindowsMeta.minimum ?? 1))
                            to: Math.round(Number(root._maxWindowsMeta.maximum ?? 12))
                            Accessible.name: qsTr("Maximum windows")
                            onValueModified: root._setScoped("maxWindows", value)

                            Binding {
                                target: maxWindowsSpinBox
                                property: "value"
                                value: root._maxWindows
                                when: !maxWindowsSpinBox.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: singleWindowAspectRow

                        objectName: "rowSingleWindowAspect"
                        enabled: !root._activeSupportsSingleWindow
                        text: qsTr("Single window shape")
                        modified: root._isModified("singleWindowAspect")
                        onReset: root._reset("singleWindowAspect")

                        Component.onCompleted: scroller.registerSearchAnchor("singleWindowAspect", singleWindowAspectRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("singleWindowAspect", singleWindowAspectRow)

                        Segmented {
                            id: singleWindowAspectSegmented

                            objectName: "singleWindowAspectSegmented"
                            label: qsTr("Single window shape")
                            options: [
                                {
                                    "value": 0,
                                    "text": qsTr("Full width")
                                },
                                {
                                    "value": 1,
                                    "text": qsTr("16:9")
                                },
                                {
                                    "value": 2,
                                    "text": qsTr("21:9")
                                }
                            ]
                            onPicked: value => root._setScoped("singleWindowAspect", value)

                            Binding {
                                target: singleWindowAspectSegmented
                                property: "value"
                                value: root._singleWindowAspect
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Active algorithm custom parameters ───────────────────────
            SettingSection {
                id: algorithmParamsSection

                objectName: "sectionAlgorithmParameters"
                visible: root._customParams.length > 0
                text: root._activeAlgorithmName.length > 0 ? root._activeAlgorithmName : qsTr("Algorithm parameters")

                Component.onCompleted: scroller.registerSearchAnchor("algorithmParameters", algorithmParamsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("algorithmParameters", algorithmParamsSection)

                SettingGroup {
                    width: parent.width

                    Repeater {
                        model: root._customParams

                        SettingRow {
                            id: paramRow

                            required property var modelData
                            readonly property string paramName: String(modelData.name ?? "")
                            readonly property string paramType: String(modelData.type ?? "")
                            readonly property string paramLabel: String(modelData.label ?? paramName)
                            readonly property var enumOptions: modelData.enumOptions ?? []
                            readonly property real paramMin: modelData.minValue !== undefined ? Number(modelData.minValue) : 0
                            readonly property real paramMax: {
                                const mx = modelData.maxValue !== undefined ? Number(modelData.maxValue) : 1;
                                return mx > paramMin ? mx : paramMin + 1;
                            }
                            readonly property real paramRange: paramMax - paramMin
                            readonly property int paramScale: paramRange <= 1 ? 100 : (paramRange <= 10 ? 10 : 1)
                            readonly property var paramValue: root._customParamValue(paramName)

                            objectName: "rowCustomParam_" + paramName
                            text: paramLabel
                            modified: root._isCustomParamModified(paramName)
                            onReset: {
                                if (paramLoader.item && paramLoader.item.activeFocus)
                                    paramLoader.item.focus = false;
                                if (root.controller)
                                    root.controller.resetCustomParam(paramRow.paramName);
                            }

                            Loader {
                                id: paramLoader

                                sourceComponent: {
                                    if (paramRow.paramType === "bool")
                                        return boolParamComponent;
                                    if (paramRow.paramType === "enum")
                                        return paramRow.enumOptions.length > 3 ? enumComboParamComponent : enumSegmentedParamComponent;
                                    if (paramRow.paramType === "int")
                                        return intParamComponent;
                                    if (paramRow.paramType === "number" || paramRow.paramType === "double")
                                        return doubleParamComponent;
                                    if (paramRow.paramType === "string")
                                        return stringParamComponent;
                                    return null;
                                }
                            }

                            Component {
                                id: boolParamComponent

                                Style.Switch {
                                    id: paramSwitch

                                    Accessible.name: paramRow.paramLabel
                                    onToggled: {
                                        if (root.controller)
                                            root.controller.setCustomParam(paramRow.paramName, checked);
                                    }

                                    Binding {
                                        target: paramSwitch
                                        property: "checked"
                                        value: Boolean(paramRow.paramValue)
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            Component {
                                id: enumSegmentedParamComponent

                                Segmented {
                                    id: paramSegmented

                                    label: paramRow.paramLabel
                                    options: paramRow.enumOptions.map(opt => ({
                                                "value": String(opt),
                                                "text": String(opt)
                                            }))
                                    onPicked: value => {
                                        if (root.controller)
                                            root.controller.setCustomParam(paramRow.paramName, value);
                                    }

                                    Binding {
                                        target: paramSegmented
                                        property: "value"
                                        value: String(paramRow.paramValue ?? "")
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            Component {
                                id: enumComboParamComponent

                                Style.ComboBox {
                                    id: paramCombo

                                    implicitWidth: 180
                                    model: paramRow.enumOptions
                                    Accessible.name: paramRow.paramLabel
                                    onActivated: index => {
                                        if (root.controller && index >= 0 && index < paramRow.enumOptions.length)
                                            root.controller.setCustomParam(paramRow.paramName, String(paramRow.enumOptions[index]));
                                    }

                                    Binding {
                                        target: paramCombo
                                        property: "currentIndex"
                                        value: paramRow.enumOptions.indexOf(String(paramRow.paramValue ?? ""))
                                        when: !paramCombo.popup.visible
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            Component {
                                id: intParamComponent

                                Style.SpinBox {
                                    id: paramSpinBox

                                    from: Math.round(paramRow.paramMin)
                                    to: Math.round(paramRow.paramMax)
                                    Accessible.name: paramRow.paramLabel
                                    onValueModified: {
                                        if (root.controller)
                                            root.controller.setCustomParam(paramRow.paramName, value);
                                    }

                                    Binding {
                                        target: paramSpinBox
                                        property: "value"
                                        value: Math.round(Number(paramRow.paramValue ?? paramRow.paramMin))
                                        when: !paramSpinBox.activeFocus
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            Component {
                                id: doubleParamComponent

                                Style.Slider {
                                    id: paramSlider

                                    from: paramRow.paramScale === 100 ? Math.round(paramRow.paramMin * 100) : paramRow.paramMin
                                    to: paramRow.paramScale === 100 ? Math.round(paramRow.paramMax * 100) : paramRow.paramMax
                                    stepSize: paramRow.paramScale === 100 ? 1 : (paramRow.paramScale === 10 ? 0.1 : 1)
                                    decimals: paramRow.paramScale === 10 ? 1 : 0
                                    suffix: paramRow.paramScale === 100 ? qsTr("%") : ""
                                    Accessible.name: paramRow.paramLabel
                                    onMoved: {
                                        if (!root.controller)
                                            return;
                                        const raw = paramRow.paramScale === 100 ? Math.round(value) / 100 : (paramRow.paramScale === 10 ? Math.round(value * 10) / 10 : Math.round(value));
                                        const clamped = Math.min(paramRow.paramMax, Math.max(paramRow.paramMin, raw));
                                        root.controller.setCustomParam(paramRow.paramName, clamped);
                                    }

                                    Binding {
                                        target: paramSlider
                                        property: "value"
                                        value: {
                                            const num = Number(paramRow.paramValue ?? paramRow.paramMin);
                                            return paramRow.paramScale === 100 ? Math.round(num * 100) : num;
                                        }
                                        when: !paramSlider.pressed
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            Component {
                                id: stringParamComponent

                                Style.TextField {
                                    id: paramField

                                    readonly property string externalValue: String(paramRow.paramValue ?? "")
                                    property bool _edited: false

                                    implicitWidth: 180
                                    Accessible.name: paramRow.paramLabel
                                    onTextEdited: _edited = true
                                    onExternalValueChanged: _edited = false
                                    onEditingFinished: {
                                        if (_edited && root.controller) {
                                            _edited = false;
                                            root.controller.setCustomParam(paramRow.paramName, text);
                                        }
                                    }

                                    Binding {
                                        target: paramField
                                        property: "text"
                                        value: paramField.externalValue
                                        when: !paramField.activeFocus
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ── All screens ──────────────────────────────────────────────
            SettingSection {
                id: allScreensSection

                objectName: "sectionAllScreens"
                text: qsTr("All screens")

                Component.onCompleted: scroller.registerSearchAnchor("allScreens", allScreensSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("allScreens", allScreensSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: splitRatioStepRow

                        objectName: "rowSplitRatioStep"
                        text: qsTr("Resize step")
                        modified: root._isModified("splitRatioStep")
                        onReset: root._reset("splitRatioStep")

                        Component.onCompleted: scroller.registerSearchAnchor("splitRatioStep", splitRatioStepRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("splitRatioStep", splitRatioStepRow)

                        Style.Slider {
                            id: splitRatioStepSlider

                            objectName: "splitRatioStepSlider"
                            from: Math.round(Number(root._splitRatioStepMeta.minimum ?? 0.01) * 100)
                            to: Math.round(Number(root._splitRatioStepMeta.maximum ?? 0.25) * 100)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("%")
                            Accessible.name: qsTr("Resize step")
                            onMoved: root._setScoped("splitRatioStep", Math.round(value) / 100)

                            Binding {
                                target: splitRatioStepSlider
                                property: "value"
                                value: root._splitRatioStepPercent
                                when: !splitRatioStepSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
