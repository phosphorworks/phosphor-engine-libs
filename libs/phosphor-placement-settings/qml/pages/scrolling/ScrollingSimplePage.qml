// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import "../../js/PresetList.js" as PresetList
import org.phosphor.placementsettings

// Simple-mode Scrolling page: everyday column width and tab indicator controls
// plus the shared Window Handling, Strip direction, and Focus and view cards.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject _scope: root.controller && root.controller.parts ? root.controller.parts.scope : null
    readonly property QtObject _overrides: root.controller && root.controller.parts ? root.controller.parts.overrides : null
    readonly property var _scrollConsts: root.controller && root.controller.parts ? root.controller.parts.scrollingConstants : ({})

    readonly property int _widthKindProportion: Number(root._scrollConsts.kindProportion ?? 0)
    readonly property int _widthKindFixed: Number(root._scrollConsts.kindFixed ?? 1)
    readonly property int _widthKindPreset: Number(root._scrollConsts.kindPreset ?? 3)

    readonly property var _widthKindOptions: root.controller ? root.controller.options("defaultColumnWidthKind") : []
    readonly property var _tabStyleOptions: root.controller ? root.controller.options("tabIndicatorStyle") : []
    readonly property var _tabPositionOptions: root.controller ? root.controller.options("tabIndicatorPosition") : []

    property int _rev: 0
    property int _overrideRevision: 0
    property bool _built: false
    property bool _syncingSpinBoxes: false

    readonly property int _presetCount: PresetList.count(root._stringValue("presetColumnWidths"))
    readonly property int _widthKind: root._intValue("defaultColumnWidthKind", 0)
    readonly property real _widthValue: root._realValue("defaultColumnWidthValue", 0.5)
    readonly property int _widthPresetIndex: root._intValue("defaultColumnWidthPresetIndex", 0)
    readonly property bool _tabIndicatorEnabled: root._boolValue("tabIndicatorEnabled")

    readonly property bool _anyScreenOverridden: {
        void root._overrideRevision;
        const list = root._scope && root._scope.screens ? root._scope.screens : [];
        if (!root._overrides)
            return false;
        for (let i = 0; i < list.length; ++i) {
            if (root._overrides.hasOverrides(list[i].name, "sizing"))
                return true;
        }
        return false;
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function setWidthKind(v: int): void {
        if (PlacementContext.settings)
            PlacementContext.settings.scrollingDefaultColumnWidthKind = v;
    }

    function setWidthValue(v: real): void {
        if (PlacementContext.settings)
            PlacementContext.settings.scrollingDefaultColumnWidthValue = v;
    }

    // The setter of the style is hand-written on Settings: it also moves the
    // thickness and corner radius when they still have the values of the other
    // style.
    function setTabIndicatorStyle(v: int): void {
        PlacementContext.settings.scrollingTabIndicatorStyle = v;
    }

    function presetSpinCeiling(count: int): int {
        const maxIdx = Number(root._scrollConsts.presetIndexMax ?? 15);
        return Math.max(1, Math.min(count, maxIdx + 1));
    }

    function _boolValue(anchor: string): bool {
        void root._rev;
        return root._values ? Boolean(root._values[anchor]) : false;
    }

    function _intValue(anchor: string, fallback: int): int {
        void root._rev;
        if (!root._values || root._values[anchor] === undefined)
            return fallback;
        const n = Number(root._values[anchor]);
        return isFinite(n) ? Math.round(n) : fallback;
    }

    function _realValue(anchor: string, fallback: real): real {
        void root._rev;
        if (!root._values || root._values[anchor] === undefined)
            return fallback;
        const n = Number(root._values[anchor]);
        return isFinite(n) ? n : fallback;
    }

    function _stringValue(anchor: string): string {
        void root._rev;
        return root._values ? String(root._values[anchor] ?? "") : "";
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _setValue(anchor: string, value: var): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _optionIndex(options: var, value: int): int {
        if (!options || options.length === 0)
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (Number(options[i].value) === value)
                return i;
        }
        return 0;
    }

    function _parseUnitSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int, unitText: string): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        const unit = unitText.toLowerCase();
        const cleaned = unit !== "" && trimmed.toLowerCase().endsWith(unit) ? trimmed.slice(0, trimmed.length - unit.length).trim() : trimmed;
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
            root._syncingSpinBoxes = true;
            spin.focus = false;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _clearSpinFocus(spin: var): void {
        if (!spin)
            return;
        try {
            root._syncingSpinBoxes = true;
            spin.focus = false;
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    on_PresetCountChanged: {
        if (!root._built || !root._values)
            return;
        const maxIndex = root.presetSpinCeiling(root._presetCount) - 1;
        if (Number(root._values.defaultColumnWidthPresetIndex) > maxIndex)
            root._values.defaultColumnWidthPresetIndex = maxIndex;
    }

    Component.onCompleted: root._built = true

    Connections {
        target: root.controller

        function onChanged(): void {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root._overrides

        function onChanged(): void {
            root._overrideRevision = root._overrideRevision + 1;
        }
    }

    component ChoiceRow: SettingRow {
        id: choiceRow

        required property string anchor
        property var setter: null
        required property string searchAnchor
        required property var optionsModel
        property string accessibleName: ""

        objectName: "row_" + choiceRow.searchAnchor
        modified: root._isModified(choiceRow.anchor)
        onReset: {
            if (choiceRow.setter) {
                root._clearSpinFocus(simpleFixedWidthSpin);
                const meta = root.controller ? root.controller.meta(choiceRow.anchor) : null;
                choiceRow.setter(Number(meta && meta.defaultValue !== undefined ? meta.defaultValue : 0));
                root._syncSpinEditor(simpleFixedWidthSpin, Math.round(root._widthValue));
            } else {
                root._reset(choiceRow.anchor);
            }
        }

        Component.onCompleted: scroller.registerSearchAnchor(choiceRow.searchAnchor, choiceRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(choiceRow.searchAnchor, choiceRow)

        Style.ComboBox {
            id: rowCombo

            objectName: choiceRow.searchAnchor + "Combo"
            width: 240
            model: choiceRow.optionsModel.map(o => o.text)
            Accessible.name: choiceRow.accessibleName !== "" ? choiceRow.accessibleName : choiceRow.text
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = root._optionIndex(choiceRow.optionsModel, root._intValue(choiceRow.anchor, 0));
            }
            onActivated: idx => {
                if (idx >= 0 && idx < choiceRow.optionsModel.length) {
                    const v = Number(choiceRow.optionsModel[idx].value);
                    if (choiceRow.setter)
                        choiceRow.setter(v);
                    else
                        root._setValue(choiceRow.anchor, v);
                }
            }

            Binding {
                target: rowCombo
                property: "currentIndex"
                value: root._optionIndex(choiceRow.optionsModel, root._intValue(choiceRow.anchor, 0))
                when: !rowCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "width"
                value: Math.max(rowCombo.width, 280)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "x"
                value: rowCombo.width - rowCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }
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

            InlineMessage {
                objectName: "sizingOverrideNotice"
                width: parent.width
                kind: "info"
                visible: root._anyScreenOverridden
                text: PlacementI18n.i18n("At least one monitor has its own column sizing, which wins over the values below. Switch to advanced mode to edit it on Scrolling → Columns.")
            }

            // ── Scrolling ────────────────────────────────────────────────
            SettingSection {
                id: scrollingSimpleSection

                readonly property string searchAnchor: "scrollingSimple"

                objectName: "sectionScrollingSimple"
                text: PlacementI18n.i18n("Scrolling")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, scrollingSimpleSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, scrollingSimpleSection)

                SettingGroup {
                    width: parent.width

                    ChoiceRow {
                        anchor: "defaultColumnWidthKind"
                        setter: root.setWidthKind
                        searchAnchor: "simpleDefaultColumnWidthKind"
                        text: PlacementI18n.i18n("Default width")
                        accessibleName: PlacementI18n.i18n("Default column width")
                        optionsModel: root._widthKindOptions
                    }

                    SettingRow {
                        id: simpleWidthProportionRow

                        readonly property string searchAnchor: "simpleDefaultColumnWidthProportion"

                        objectName: "row_simpleDefaultColumnWidthProportion"
                        text: PlacementI18n.i18n("Proportion of the strip")
                        enabled: root._widthKind === root._widthKindProportion
                        modified: root._widthKind === root._widthKindProportion && root._isModified("defaultColumnWidthValue")
                        onReset: root._reset("defaultColumnWidthValue")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, simpleWidthProportionRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, simpleWidthProportionRow)

                        Style.Slider {
                            id: simpleWidthProportionSlider

                            objectName: "simpleDefaultColumnWidthProportionSlider"
                            from: Math.round(Number(root._scrollConsts.proportionMin ?? 0.05) * 100)
                            to: Math.round(Number(root._scrollConsts.proportionMax ?? 1.0) * 100)
                            stepSize: Math.max(1, Math.round(Number(root._scrollConsts.proportionStep ?? 0.01) * 100))
                            decimals: 0
                            suffix: PlacementI18n.i18nc("percent unit", "%")
                            Accessible.name: PlacementI18n.i18n("Proportion of the strip")
                            onMoved: root.setWidthValue(Math.round(value) / 100)

                            Binding {
                                target: simpleWidthProportionSlider
                                property: "value"
                                value: Math.round(root._widthValue * 100)
                                when: !simpleWidthProportionSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: simpleWidthFixedRow

                        readonly property string searchAnchor: "simpleDefaultColumnWidthFixed"
                        readonly property int minVal: Math.round(Number(root._scrollConsts.fixedMin ?? 100))
                        readonly property int maxVal: Math.round(Number(root._scrollConsts.fixedMax ?? 10000))
                        readonly property int defaultVal: Math.round(Number(root._scrollConsts.fixedDefault ?? 800))
                        readonly property string unitPx: PlacementI18n.i18nc("pixel unit", "px")

                        objectName: "row_simpleDefaultColumnWidthFixed"
                        text: PlacementI18n.i18n("Fixed width")
                        enabled: root._widthKind === root._widthKindFixed
                        modified: root._widthKind === root._widthKindFixed && Math.round(root._widthValue) !== simpleWidthFixedRow.defaultVal
                        onReset: {
                            root._clearSpinFocus(simpleFixedWidthSpin);
                            root.setWidthValue(simpleWidthFixedRow.defaultVal);
                            root._syncSpinEditor(simpleFixedWidthSpin, Math.round(root._widthValue));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, simpleWidthFixedRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, simpleWidthFixedRow)

                        Style.SpinBox {
                            id: simpleFixedWidthSpin

                            objectName: "simpleDefaultColumnWidthFixedSpin"
                            width: 152
                            from: simpleWidthFixedRow.minVal
                            to: simpleWidthFixedRow.maxVal
                            stepSize: Math.round(Number(root._scrollConsts.fixedStep ?? 10))
                            editable: true
                            validator: null
                            suffix: simpleWidthFixedRow.unitPx
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, simpleFixedWidthSpin.value, simpleWidthFixedRow.minVal, simpleWidthFixedRow.maxVal, simpleWidthFixedRow.unitPx)
                            Accessible.name: PlacementI18n.i18n("Fixed column width")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root.setWidthValue(value);
                            }

                            Binding {
                                target: simpleFixedWidthSpin
                                property: "value"
                                value: Math.round(root._widthValue)
                                when: !simpleFixedWidthSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: simpleWidthPresetIndexRow

                        readonly property string searchAnchor: "simpleDefaultColumnWidthPresetIndex"
                        readonly property int maxVal: root.presetSpinCeiling(root._presetCount)

                        objectName: "row_simpleDefaultColumnWidthPresetIndex"
                        text: PlacementI18n.i18n("Preset width")
                        enabled: root._widthKind === root._widthKindPreset
                        modified: root._isModified("defaultColumnWidthPresetIndex")
                        onReset: {
                            root._clearSpinFocus(simplePresetIndexSpin);
                            root._reset("defaultColumnWidthPresetIndex");
                            root._syncSpinEditor(simplePresetIndexSpin, root._widthPresetIndex + 1);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, simpleWidthPresetIndexRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, simpleWidthPresetIndexRow)

                        Style.SpinBox {
                            id: simplePresetIndexSpin

                            objectName: "simpleDefaultColumnWidthPresetIndexSpin"
                            width: 132
                            from: 1
                            to: simpleWidthPresetIndexRow.maxVal
                            stepSize: 1
                            editable: true
                            validator: null
                            suffix: ""
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, simplePresetIndexSpin.value, 1, simpleWidthPresetIndexRow.maxVal, "")
                            Accessible.name: PlacementI18n.i18n("Column width preset number")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("defaultColumnWidthPresetIndex", value - 1);
                            }

                            Binding {
                                target: simplePresetIndexSpin
                                property: "value"
                                value: root._widthPresetIndex + 1
                                when: !simplePresetIndexSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Tabs ─────────────────────────────────────────────────────
            SettingSection {
                id: simpleTabsSection

                readonly property string searchAnchor: "simpleTabs"

                objectName: "sectionSimpleTabs"
                text: PlacementI18n.i18n("Tabs")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, simpleTabsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, simpleTabsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: simpleTabEnabledRow

                        readonly property string searchAnchor: "simpleTabIndicatorEnabled"

                        objectName: "row_simpleTabIndicatorEnabled"
                        text: PlacementI18n.i18n("Show the tab indicator")
                        modified: root._isModified("tabIndicatorEnabled")
                        onReset: root._reset("tabIndicatorEnabled")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, simpleTabEnabledRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, simpleTabEnabledRow)

                        Style.Switch {
                            id: simpleTabEnabledSwitch

                            objectName: "simpleTabIndicatorEnabledSwitch"
                            Accessible.name: PlacementI18n.i18n("Show the tab indicator")
                            onToggled: root._setValue("tabIndicatorEnabled", checked)

                            Binding {
                                target: simpleTabEnabledSwitch
                                property: "checked"
                                value: root._tabIndicatorEnabled
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    ChoiceRow {
                        anchor: "tabIndicatorStyle"
                        setter: root.setTabIndicatorStyle
                        searchAnchor: "simpleTabIndicatorStyle"
                        text: PlacementI18n.i18n("Style")
                        accessibleName: PlacementI18n.i18n("Tab indicator style")
                        enabled: root._tabIndicatorEnabled
                        optionsModel: root._tabStyleOptions
                    }

                    ChoiceRow {
                        anchor: "tabIndicatorPosition"
                        searchAnchor: "simpleTabIndicatorPosition"
                        text: PlacementI18n.i18n("Position")
                        accessibleName: PlacementI18n.i18n("Tab indicator position")
                        enabled: root._tabIndicatorEnabled
                        optionsModel: root._tabPositionOptions
                    }
                }
            }

            ScrollingWindowHandlingCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            ScrollingStripDirectionCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            ScrollingFocusCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }
        }
    }
}
