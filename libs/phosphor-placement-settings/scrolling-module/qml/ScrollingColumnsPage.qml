// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Scrolling > Columns: New columns (per-screen overridable), width/height
// preset lists, and resize steps.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property int _rev: root.controller ? root.controller.revision : 0
    readonly property var _consts: root.controller ? root.controller.constants : ({})

    readonly property int _widthKindProportion: Number(_consts.widthKindProportion ?? 0)
    readonly property int _widthKindFixed: Number(_consts.widthKindFixed ?? 1)
    readonly property int _widthKindClientDecides: Number(_consts.widthKindClientDecides ?? 2)
    readonly property int _widthKindPreset: Number(_consts.widthKindPreset ?? 3)
    readonly property int _heightKindAuto: Number(_consts.heightKindAuto ?? 0)
    readonly property int _heightKindFixed: Number(_consts.heightKindFixed ?? 1)
    readonly property int _heightKindPreset: Number(_consts.heightKindPreset ?? 2)
    readonly property int _heightKindClientDecides: Number(_consts.heightKindClientDecides ?? 3)

    readonly property var _widthKindOptions: [
        {
            "value": root._widthKindProportion,
            "text": qsTr("Proportion of strip")
        },
        {
            "value": root._widthKindFixed,
            "text": qsTr("Fixed")
        },
        {
            "value": root._widthKindPreset,
            "text": qsTr("Preset")
        },
        {
            "value": root._widthKindClientDecides,
            "text": qsTr("Window decides")
        }
    ]

    readonly property var _heightKindOptions: [
        {
            "value": root._heightKindAuto,
            "text": qsTr("Share evenly")
        },
        {
            "value": root._heightKindFixed,
            "text": qsTr("Fixed")
        },
        {
            "value": root._heightKindPreset,
            "text": qsTr("Preset")
        },
        {
            "value": root._heightKindClientDecides,
            "text": qsTr("Window decides")
        }
    ]

    readonly property int _effectiveWidthKind: {
        void root._rev;
        return root.controller ? Number(root.controller.effectiveValue("defaultColumnWidthKind")) : 0;
    }
    readonly property real _effectiveWidthValue: {
        void root._rev;
        return root.controller ? Number(root.controller.effectiveValue("defaultColumnWidthValue")) : 0.5;
    }
    readonly property int _effectiveWidthPresetIndex: {
        void root._rev;
        return root.controller ? Number(root.controller.effectiveValue("defaultColumnWidthPresetIndex")) : 0;
    }
    readonly property int _effectiveColumnDisplay: {
        void root._rev;
        return root.controller ? Number(root.controller.effectiveValue("defaultColumnDisplay")) : 0;
    }
    readonly property int _effectiveHeightKind: {
        void root._rev;
        return root.controller ? Number(root.controller.effectiveValue("defaultWindowHeightKind")) : 0;
    }
    readonly property real _effectiveHeightValue: {
        void root._rev;
        return root.controller ? Number(root.controller.effectiveValue("defaultWindowHeightValue")) : 600;
    }
    readonly property int _effectiveHeightPresetIndex: {
        void root._rev;
        return root.controller ? Number(root.controller.effectiveValue("defaultWindowHeightPresetIndex")) : 0;
    }
    readonly property var _widthPresets: {
        void root._rev;
        return root.controller ? root.controller.presetPercents("presetColumnWidths") : [];
    }
    readonly property var _heightPresets: {
        void root._rev;
        return root.controller ? root.controller.presetPercents("presetWindowHeights") : [];
    }
    readonly property int _columnWidthStep: {
        void root._rev;
        return root._values ? Number(root._values.columnWidthStep) : 10;
    }
    readonly property int _windowHeightStep: {
        void root._rev;
        return root._values ? Number(root._values.windowHeightStep) : 10;
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        return root.controller ? root.controller.isModifiedFromDefault(anchor) : false;
    }

    function _clearSizingSpinFocus(): void {
        if (fixedWidthSpin.activeFocus)
            fixedWidthSpin.focus = false;
        if (fixedHeightSpin.activeFocus)
            fixedHeightSpin.focus = false;
    }

    function _resetEffective(anchor: string): void {
        root._clearSizingSpinFocus();
        if (root.controller)
            root.controller.resetEffectiveAnchor(anchor);
    }

    function _resetGlobal(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _setEffective(anchor: string, value): void {
        if (root.controller)
            root.controller.setEffectiveValue(anchor, value);
    }

    function _setValue(anchor: string, value): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _presetOptionLabels(percents: var): var {
        const out = [];
        for (let i = 0; i < percents.length; ++i)
            out.push(qsTr("%1 (%2%)").arg(i + 1).arg(percents[i]));
        return out;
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

            // ── New columns ──────────────────────────────────────────────
            SettingSection {
                id: newColumnsSection

                objectName: "sectionNewColumns"
                text: qsTr("New columns")

                trailing: ScreenBar {
                    id: columnsScreenBar

                    objectName: "columnsScreenBar"
                    visible: root.controller !== null && root.controller.screenItems.length > 0
                    screens: root.controller ? root.controller.screenItems : []
                    currentScreen: root.controller ? root.controller.selectedScreen : ""
                    currentScreenModified: {
                        void root._rev;
                        return root.controller ? Boolean(root.controller.currentScreenModified) : false;
                    }
                    onScreenPicked: screenId => {
                        if (root.controller)
                            root.controller.selectedScreen = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        root._clearSizingSpinFocus();
                        if (root.controller)
                            root.controller.clearScreenSizingOverrides(screenId);
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor("newColumns", newColumnsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("newColumns", newColumnsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: defaultColumnWidthKindRow

                        objectName: "rowDefaultColumnWidthKind"
                        text: qsTr("Default column width")
                        modified: root._isModified("defaultColumnWidthKind")
                        onReset: root._resetEffective("defaultColumnWidthKind")

                        Component.onCompleted: scroller.registerSearchAnchor("defaultColumnWidthKind", defaultColumnWidthKindRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("defaultColumnWidthKind", defaultColumnWidthKindRow)

                        Style.ComboBox {
                            id: widthKindCombo

                            objectName: "defaultColumnWidthKindCombo"
                            implicitWidth: 200
                            model: root._widthKindOptions.map(o => o.text)
                            Accessible.name: qsTr("Default column width")
                            onActivated: index => {
                                if (index >= 0 && index < root._widthKindOptions.length)
                                    root._setEffective("defaultColumnWidthKind", root._widthKindOptions[index].value);
                            }

                            Binding {
                                target: widthKindCombo
                                property: "currentIndex"
                                value: Math.max(0, root._widthKindOptions.findIndex(o => o.value === root._effectiveWidthKind))
                                when: !widthKindCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: defaultColumnWidthValueRow

                        objectName: "rowDefaultColumnWidthValue"
                        text: qsTr("Column width")
                        visible: root._effectiveWidthKind !== root._widthKindPreset
                        enabled: root._effectiveWidthKind === root._widthKindProportion || root._effectiveWidthKind === root._widthKindFixed
                        modified: root._isModified("defaultColumnWidthValue")
                        onReset: root._resetEffective("defaultColumnWidthValue")

                        Component.onCompleted: scroller.registerSearchAnchor("defaultColumnWidthValue", defaultColumnWidthValueRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("defaultColumnWidthValue", defaultColumnWidthValueRow)

                        Item {
                            implicitWidth: root._effectiveWidthKind === root._widthKindFixed ? fixedWidthSpin.implicitWidth : proportionWidthSlider.implicitWidth
                            implicitHeight: root._effectiveWidthKind === root._widthKindFixed ? fixedWidthSpin.implicitHeight : proportionWidthSlider.implicitHeight

                            Style.Slider {
                                id: proportionWidthSlider

                                objectName: "defaultColumnWidthProportionSlider"
                                visible: root._effectiveWidthKind !== root._widthKindFixed
                                from: Number(root._consts.proportionMinPercent ?? 5)
                                to: Number(root._consts.proportionMaxPercent ?? 100)
                                stepSize: 1
                                decimals: 0
                                suffix: qsTr("%")
                                Accessible.name: qsTr("Column width")
                                onMoved: root._setEffective("defaultColumnWidthValue", Math.round(value) / 100.0)

                                Binding {
                                    target: proportionWidthSlider
                                    property: "value"
                                    value: Math.round(Math.max(0.05, Math.min(1.0, root._effectiveWidthValue)) * 100)
                                    when: !proportionWidthSlider.pressed
                                    restoreMode: Binding.RestoreNone
                                }
                            }

                            Style.SpinBox {
                                id: fixedWidthSpin

                                objectName: "defaultColumnWidthFixedSpin"
                                visible: root._effectiveWidthKind === root._widthKindFixed
                                from: Number(root._consts.fixedWidthMin ?? 100)
                                to: Number(root._consts.fixedWidthMax ?? 10000)
                                stepSize: Number(root._consts.fixedWidthStep ?? 10)
                                suffix: qsTr("px")
                                Accessible.name: qsTr("Fixed column width")
                                onValueModified: root._setEffective("defaultColumnWidthValue", value)

                                Binding {
                                    target: fixedWidthSpin
                                    property: "value"
                                    value: Math.round(root._effectiveWidthValue)
                                    when: !fixedWidthSpin.up.pressed && !fixedWidthSpin.down.pressed
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }
                    }

                    SettingRow {
                        id: defaultColumnWidthPresetRow

                        objectName: "rowDefaultColumnWidthPresetIndex"
                        text: qsTr("Width preset")
                        visible: root._effectiveWidthKind === root._widthKindPreset
                        modified: root._isModified("defaultColumnWidthPresetIndex")
                        onReset: root._resetEffective("defaultColumnWidthPresetIndex")

                        Component.onCompleted: scroller.registerSearchAnchor("defaultColumnWidthPresetIndex", defaultColumnWidthPresetRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("defaultColumnWidthPresetIndex", defaultColumnWidthPresetRow)

                        Style.ComboBox {
                            id: widthPresetCombo

                            objectName: "defaultColumnWidthPresetCombo"
                            implicitWidth: 160
                            model: root._presetOptionLabels(root._widthPresets)
                            Accessible.name: qsTr("Width preset")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = Math.max(0, Math.min(count - 1, root._effectiveWidthPresetIndex));
                            }
                            onActivated: index => {
                                if (index >= 0)
                                    root._setEffective("defaultColumnWidthPresetIndex", index);
                            }

                            Binding {
                                target: widthPresetCombo
                                property: "currentIndex"
                                value: Math.max(0, Math.min(root._widthPresets.length - 1, root._effectiveWidthPresetIndex))
                                when: !widthPresetCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: defaultColumnDisplayRow

                        objectName: "rowDefaultColumnDisplay"
                        text: qsTr("Open new columns as")
                        modified: root._isModified("defaultColumnDisplay")
                        onReset: root._resetEffective("defaultColumnDisplay")

                        Component.onCompleted: scroller.registerSearchAnchor("defaultColumnDisplay", defaultColumnDisplayRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("defaultColumnDisplay", defaultColumnDisplayRow)

                        Segmented {
                            id: defaultColumnDisplaySegmented

                            objectName: "defaultColumnDisplaySegmented"
                            label: qsTr("Open new columns as")
                            options: [
                                {
                                    "value": 0,
                                    "text": qsTr("Normal")
                                },
                                {
                                    "value": 1,
                                    "text": qsTr("Tabbed")
                                }
                            ]
                            onPicked: value => root._setEffective("defaultColumnDisplay", value)

                            Binding {
                                target: defaultColumnDisplaySegmented
                                property: "value"
                                value: root._effectiveColumnDisplay
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: defaultWindowHeightKindRow

                        objectName: "rowDefaultWindowHeightKind"
                        text: qsTr("Default window height")
                        modified: root._isModified("defaultWindowHeightKind")
                        onReset: root._resetEffective("defaultWindowHeightKind")

                        Component.onCompleted: scroller.registerSearchAnchor("defaultWindowHeightKind", defaultWindowHeightKindRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("defaultWindowHeightKind", defaultWindowHeightKindRow)

                        Style.ComboBox {
                            id: heightKindCombo

                            objectName: "defaultWindowHeightKindCombo"
                            implicitWidth: 200
                            model: root._heightKindOptions.map(o => o.text)
                            Accessible.name: qsTr("Default window height")
                            onActivated: index => {
                                if (index >= 0 && index < root._heightKindOptions.length)
                                    root._setEffective("defaultWindowHeightKind", root._heightKindOptions[index].value);
                            }

                            Binding {
                                target: heightKindCombo
                                property: "currentIndex"
                                value: Math.max(0, root._heightKindOptions.findIndex(o => o.value === root._effectiveHeightKind))
                                when: !heightKindCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: defaultWindowHeightValueRow

                        objectName: "rowDefaultWindowHeightValue"
                        text: qsTr("Window height")
                        visible: root._effectiveHeightKind !== root._heightKindPreset
                        enabled: root._effectiveHeightKind === root._heightKindFixed
                        modified: root._isModified("defaultWindowHeightValue")
                        onReset: root._resetEffective("defaultWindowHeightValue")

                        Component.onCompleted: scroller.registerSearchAnchor("defaultWindowHeightValue", defaultWindowHeightValueRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("defaultWindowHeightValue", defaultWindowHeightValueRow)

                        Style.SpinBox {
                            id: fixedHeightSpin

                            objectName: "defaultWindowHeightFixedSpin"
                            from: Number(root._consts.fixedHeightMin ?? 100)
                            to: Number(root._consts.fixedHeightMax ?? 10000)
                            stepSize: Number(root._consts.fixedHeightStep ?? 10)
                            suffix: qsTr("px")
                            Accessible.name: qsTr("Window height")
                            onValueModified: root._setEffective("defaultWindowHeightValue", value)

                            Binding {
                                target: fixedHeightSpin
                                property: "value"
                                value: Math.round(root._effectiveHeightValue)
                                when: !fixedHeightSpin.up.pressed && !fixedHeightSpin.down.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: defaultWindowHeightPresetRow

                        objectName: "rowDefaultWindowHeightPresetIndex"
                        text: qsTr("Height preset")
                        visible: root._effectiveHeightKind === root._heightKindPreset
                        modified: root._isModified("defaultWindowHeightPresetIndex")
                        onReset: root._resetEffective("defaultWindowHeightPresetIndex")

                        Component.onCompleted: scroller.registerSearchAnchor("defaultWindowHeightPresetIndex", defaultWindowHeightPresetRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("defaultWindowHeightPresetIndex", defaultWindowHeightPresetRow)

                        Style.ComboBox {
                            id: heightPresetCombo

                            objectName: "defaultWindowHeightPresetCombo"
                            implicitWidth: 160
                            model: root._presetOptionLabels(root._heightPresets)
                            Accessible.name: qsTr("Height preset")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = Math.max(0, Math.min(count - 1, root._effectiveHeightPresetIndex));
                            }
                            onActivated: index => {
                                if (index >= 0)
                                    root._setEffective("defaultWindowHeightPresetIndex", index);
                            }

                            Binding {
                                target: heightPresetCombo
                                property: "currentIndex"
                                value: Math.max(0, Math.min(root._heightPresets.length - 1, root._effectiveHeightPresetIndex))
                                when: !heightPresetCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Presets ──────────────────────────────────────────────────
            SettingSection {
                id: presetsSection

                objectName: "sectionPresets"
                text: qsTr("Presets")

                Component.onCompleted: scroller.registerSearchAnchor("scrollingPresets", presetsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("scrollingPresets", presetsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: presetColumnWidthsRow

                        objectName: "rowPresetColumnWidths"
                        text: qsTr("Widths")
                        modified: root._isModified("presetColumnWidths")
                        onReset: root._resetGlobal("presetColumnWidths")

                        Component.onCompleted: scroller.registerSearchAnchor("presetColumnWidths", presetColumnWidthsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("presetColumnWidths", presetColumnWidthsRow)
                    }

                    Item {
                        width: parent.width
                        implicitHeight: widthPresetsEditor.implicitHeight + Metrics.space12

                        ScrollingPresetListEditor {
                            id: widthPresetsEditor

                            objectName: "presetColumnWidthsEditor"
                            width: parent.width
                            controller: root.controller
                            anchor: "presetColumnWidths"
                            label: qsTr("Widths")
                            maxEntries: Number(root._consts.presetMaxEntries ?? 16)
                        }
                    }

                    SettingRow {
                        id: presetWindowHeightsRow

                        objectName: "rowPresetWindowHeights"
                        text: qsTr("Heights")
                        modified: root._isModified("presetWindowHeights")
                        onReset: root._resetGlobal("presetWindowHeights")

                        Component.onCompleted: scroller.registerSearchAnchor("presetWindowHeights", presetWindowHeightsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("presetWindowHeights", presetWindowHeightsRow)
                    }

                    Item {
                        width: parent.width
                        implicitHeight: heightPresetsEditor.implicitHeight + Metrics.space12

                        ScrollingPresetListEditor {
                            id: heightPresetsEditor

                            objectName: "presetWindowHeightsEditor"
                            width: parent.width
                            controller: root.controller
                            anchor: "presetWindowHeights"
                            label: qsTr("Heights")
                            maxEntries: Number(root._consts.presetMaxEntries ?? 16)
                        }
                    }
                }
            }

            // ── Resize steps ─────────────────────────────────────────────
            SettingSection {
                id: resizeStepsSection

                objectName: "sectionResizeSteps"
                text: qsTr("Resize steps")

                Component.onCompleted: scroller.registerSearchAnchor("resizeSteps", resizeStepsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("resizeSteps", resizeStepsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: columnWidthStepRow

                        objectName: "rowColumnWidthStep"
                        text: qsTr("Width")
                        modified: root._isModified("columnWidthStep")
                        onReset: root._resetGlobal("columnWidthStep")

                        Component.onCompleted: scroller.registerSearchAnchor("columnWidthStep", columnWidthStepRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("columnWidthStep", columnWidthStepRow)

                        Style.Slider {
                            id: columnWidthStepSlider

                            objectName: "columnWidthStepSlider"
                            from: Number(root._consts.stepPercentMin ?? 1)
                            to: Number(root._consts.stepPercentMax ?? 50)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("%")
                            Accessible.name: qsTr("Width resize step")
                            onMoved: root._setValue("columnWidthStep", Math.round(value))

                            Binding {
                                target: columnWidthStepSlider
                                property: "value"
                                value: root._columnWidthStep
                                when: !columnWidthStepSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: windowHeightStepRow

                        objectName: "rowWindowHeightStep"
                        text: qsTr("Height")
                        modified: root._isModified("windowHeightStep")
                        onReset: root._resetGlobal("windowHeightStep")

                        Component.onCompleted: scroller.registerSearchAnchor("windowHeightStep", windowHeightStepRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("windowHeightStep", windowHeightStepRow)

                        Style.Slider {
                            id: windowHeightStepSlider

                            objectName: "windowHeightStepSlider"
                            from: Number(root._consts.stepPercentMin ?? 1)
                            to: Number(root._consts.stepPercentMax ?? 50)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("%")
                            Accessible.name: qsTr("Height resize step")
                            onMoved: root._setValue("windowHeightStep", Math.round(value))

                            Binding {
                                target: windowHeightStepSlider
                                property: "value"
                                value: root._windowHeightStep
                                when: !windowHeightStepSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
