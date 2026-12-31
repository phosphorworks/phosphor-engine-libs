// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import "../../js/PresetList.js" as PresetList
import org.phosphor.placementsettings

// Scrolling > Columns: default column width/display, default window height
// (per-monitor overridable via the sizing section), and global width/height
// preset lists.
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
    readonly property int _heightKindFixed: Number(root._scrollConsts.heightKindFixed ?? 1)
    readonly property int _heightKindPreset: Number(root._scrollConsts.heightKindPreset ?? 2)

    readonly property var _widthKindOptions: root.controller ? root.controller.options("defaultColumnWidthKind") : []
    readonly property var _columnDisplayOptions: root.controller ? root.controller.options("defaultColumnDisplay") : []
    readonly property var _heightKindOptions: root.controller ? root.controller.options("defaultWindowHeightKind") : []

    property int _rev: 0
    property bool _built: false
    property bool _syncingSpinBoxes: false
    property var _perScreenOverrides: ({})
    property bool _hasSizingOverrides: false

    readonly property string _scopeScreenName: root._scope ? String(root._scope.scopeScreenName || "") : ""
    readonly property bool _isPerScreen: root._scopeScreenName !== ""

    readonly property var _screenBarItems: {
        if (!root._scope || !root._scope.screens)
            return [];
        const raw = root._scope.screens;
        const seen = {};
        const out = [];
        for (let i = 0; i < raw.length; ++i) {
            const entry = raw[i];
            if (!entry)
                continue;
            const nm = String(entry.name || "");
            const phys = root._scope.physicalScreenId ? String(root._scope.physicalScreenId(nm) || nm) : nm;
            if (phys === "" || seen[phys])
                continue;
            seen[phys] = true;
            const label = String(entry.connectorName || phys || nm);
            out.push({
                "id": phys,
                "label": label
            });
        }
        return out;
    }

    readonly property string _presetColumnWidths: root._stringValue("presetColumnWidths")
    readonly property string _presetWindowHeights: root._stringValue("presetWindowHeights")
    readonly property int _widthPresetCount: PresetList.count(root._presetColumnWidths)
    readonly property int _heightPresetCount: PresetList.count(root._presetWindowHeights)

    readonly property int _effectiveWidthKind: root._scopedIntValue("defaultColumnWidthKind", "DefaultColumnWidthKind", 0)
    readonly property real _effectiveWidthValue: root._scopedRealValue("defaultColumnWidthValue", "DefaultColumnWidthValue", 0.5)
    readonly property int _effectiveWidthPresetIndex: root._scopedIntValue("defaultColumnWidthPresetIndex", "DefaultColumnWidthPresetIndex", 0)
    readonly property int _effectiveColumnDisplay: root._scopedIntValue("defaultColumnDisplay", "DefaultColumnDisplay", 0)
    readonly property int _effectiveHeightKind: root._scopedIntValue("defaultWindowHeightKind", "DefaultWindowHeightKind", 0)
    readonly property real _effectiveHeightValue: root._scopedRealValue("defaultWindowHeightValue", "DefaultWindowHeightValue", 600)
    readonly property int _effectiveHeightPresetIndex: root._scopedIntValue("defaultWindowHeightPresetIndex", "DefaultWindowHeightPresetIndex", 0)

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    // The global setters of the column width kind and value are hand-written
    // on Settings: a kind change seeds a value that fits the new kind, and
    // the value is clamped to the range of the kind.
    function setWidthKind(v: int): void {
        if (PlacementContext.settings)
            PlacementContext.settings.scrollingDefaultColumnWidthKind = v;
    }

    function setWidthValue(v: real): void {
        if (PlacementContext.settings)
            PlacementContext.settings.scrollingDefaultColumnWidthValue = v;
    }

    function presetSpinCeiling(count: int): int {
        const maxIdx = Number(root._scrollConsts.presetIndexMax ?? 15);
        return Math.max(1, Math.min(count, maxIdx + 1));
    }

    function clampPresetIndex(count: int, anchor: string): void {
        if (!root._built || !root._values)
            return;
        const maxIndex = root.presetSpinCeiling(count) - 1;
        if (Number(root._values[anchor]) > maxIndex)
            root._values[anchor] = maxIndex;
    }

    function _stringValue(anchor: string): string {
        void root._rev;
        return root._values ? String(root._values[anchor] ?? "") : "";
    }

    function _scopedValue(anchor: string, overrideKey: string): var {
        void root._rev;
        if (root._scopeScreenName !== "" && root._perScreenOverrides && root._perScreenOverrides.hasOwnProperty(overrideKey))
            return root._perScreenOverrides[overrideKey];
        return root._values ? root._values[anchor] : undefined;
    }

    function _scopedIntValue(anchor: string, overrideKey: string, fallback: int): int {
        const raw = root._scopedValue(anchor, overrideKey);
        if (raw === undefined || raw === null)
            return fallback;
        const n = Number(raw);
        return isFinite(n) ? Math.round(n) : fallback;
    }

    function _scopedRealValue(anchor: string, overrideKey: string, fallback: real): real {
        const raw = root._scopedValue(anchor, overrideKey);
        if (raw === undefined || raw === null)
            return fallback;
        const n = Number(raw);
        return isFinite(n) ? n : fallback;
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

    function _writeScoped(anchor: string, overrideKey: string, value: var, globalSetter: var): void {
        if (root._scopeScreenName !== "" && root._overrides) {
            root._overrides.setOverride(root._scopeScreenName, overrideKey, value);
        } else if (globalSetter) {
            globalSetter(value);
        } else if (root._values) {
            root._values[anchor] = value;
        }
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

    function _clearSizingSpinFocus(): void {
        root._clearSpinFocus(fixedWidthSpin);
        root._clearSpinFocus(widthPresetIndexSpin);
        root._clearSpinFocus(fixedHeightSpin);
        root._clearSpinFocus(heightPresetIndexSpin);
    }

    function _syncSizingSpinEditors(): void {
        root._syncSpinEditor(fixedWidthSpin, Math.round(root._effectiveWidthValue));
        root._syncSpinEditor(widthPresetIndexSpin, root._effectiveWidthPresetIndex + 1);
        root._syncSpinEditor(fixedHeightSpin, Math.round(root._effectiveHeightValue));
        root._syncSpinEditor(heightPresetIndexSpin, root._effectiveHeightPresetIndex + 1);
    }

    function _reloadPerScreenOverrides(): void {
        if (root._scopeScreenName === "" || !root._overrides) {
            root._perScreenOverrides = ({});
            root._hasSizingOverrides = false;
        } else {
            root._perScreenOverrides = root._overrides.overrides(root._scopeScreenName);
            root._hasSizingOverrides = root._overrides.hasOverrides(root._scopeScreenName, "sizing") === true;
        }
    }

    on_WidthPresetCountChanged: root.clampPresetIndex(root._widthPresetCount, "defaultColumnWidthPresetIndex")
    on_HeightPresetCountChanged: root.clampPresetIndex(root._heightPresetCount, "defaultWindowHeightPresetIndex")
    on_ScopeScreenNameChanged: {
        root._clearSizingSpinFocus();
        root._reloadPerScreenOverrides();
        root._syncSizingSpinEditors();
    }
    Component.onCompleted: {
        root._reloadPerScreenOverrides();
        root._built = true;
    }

    Connections {
        target: root.controller

        function onChanged(): void {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root._overrides

        function onChanged(): void {
            root._reloadPerScreenOverrides();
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

            // ── New columns ──────────────────────────────────────────────
            SettingSection {
                id: newColumnsSection

                readonly property string searchAnchor: "newColumns"

                objectName: "sectionNewColumns"
                text: PlacementI18n.i18n("New columns")

                trailing: ScreenBar {
                    id: columnsScreenBar

                    objectName: "columnsScreenBar"
                    visible: root._scope !== null
                    screens: root._screenBarItems
                    currentScreen: root._scopeScreenName
                    currentScreenModified: root._hasSizingOverrides
                    label: PlacementI18n.i18n("Monitor scope")
                    onScreenPicked: screenId => {
                        if (root._scope)
                            root._scope.scopeScreenName = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        if (root._overrides) {
                            root._clearSizingSpinFocus();
                            root._overrides.clearOverrides(screenId, "sizing");
                            root._syncSizingSpinEditors();
                        }
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, newColumnsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, newColumnsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: widthKindRow

                        readonly property string searchAnchor: "defaultColumnWidthKind"

                        objectName: "row_defaultColumnWidthKind"
                        text: PlacementI18n.i18n("Default width")
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        Accessible.description: PlacementI18n.i18n("How wide a column is when it first opens. A screen with a layout template of its own takes the width from that template instead, including the width set for this monitor.")
                        onReset: {
                            root._clearSizingSpinFocus();
                            const meta = root.controller ? root.controller.meta(searchAnchor) : null;
                            root.setWidthKind(Number(meta && meta.defaultValue !== undefined ? meta.defaultValue : 0));
                            root._syncSizingSpinEditors();
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, widthKindRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, widthKindRow)

                        Style.ComboBox {
                            id: widthKindCombo

                            objectName: "defaultColumnWidthKindCombo"
                            width: 240
                            model: root._widthKindOptions.map(o => o.text)
                            Accessible.name: PlacementI18n.i18n("Default column width")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = root._optionIndex(root._widthKindOptions, root._effectiveWidthKind);
                            }
                            onActivated: idx => {
                                if (idx >= 0 && idx < root._widthKindOptions.length)
                                    root._writeScoped("defaultColumnWidthKind", "DefaultColumnWidthKind", Number(root._widthKindOptions[idx].value), root.setWidthKind);
                            }

                            Binding {
                                target: widthKindCombo
                                property: "currentIndex"
                                value: root._optionIndex(root._widthKindOptions, root._effectiveWidthKind)
                                when: !widthKindCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: widthKindCombo.popup
                                property: "width"
                                value: Math.max(widthKindCombo.width, 280)
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: widthKindCombo.popup
                                property: "x"
                                value: widthKindCombo.width - widthKindCombo.popup.width
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: widthKindCombo.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: widthKindCombo.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: widthProportionRow

                        readonly property string searchAnchor: "defaultColumnWidthProportion"

                        objectName: "row_defaultColumnWidthProportion"
                        text: PlacementI18n.i18n("Proportion of the strip")
                        enabled: root._effectiveWidthKind === root._widthKindProportion
                        modified: !root._isPerScreen && root._effectiveWidthKind === root._widthKindProportion && root._isModified("defaultColumnWidthValue")
                        onReset: root._reset("defaultColumnWidthValue")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, widthProportionRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, widthProportionRow)

                        Style.Slider {
                            id: widthProportionSlider

                            objectName: "defaultColumnWidthProportionSlider"
                            from: Math.round(Number(root._scrollConsts.proportionMin ?? 0.05) * 100)
                            to: Math.round(Number(root._scrollConsts.proportionMax ?? 1.0) * 100)
                            stepSize: Math.max(1, Math.round(Number(root._scrollConsts.proportionStep ?? 0.01) * 100))
                            decimals: 0
                            suffix: PlacementI18n.i18nc("percent unit", "%")
                            Accessible.name: PlacementI18n.i18n("Proportion of the strip")
                            onMoved: root._writeScoped("defaultColumnWidthValue", "DefaultColumnWidthValue", Math.round(value) / 100, root.setWidthValue)

                            Binding {
                                target: widthProportionSlider
                                property: "value"
                                value: Math.round(root._effectiveWidthValue * 100)
                                when: !widthProportionSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: widthFixedRow

                        readonly property string searchAnchor: "defaultColumnWidthFixed"
                        readonly property int minVal: Math.round(Number(root._scrollConsts.fixedMin ?? 100))
                        readonly property int maxVal: Math.round(Number(root._scrollConsts.fixedMax ?? 10000))
                        readonly property int defaultVal: Math.round(Number(root._scrollConsts.fixedDefault ?? 800))
                        readonly property string unitPx: PlacementI18n.i18nc("pixel unit", "px")

                        objectName: "row_defaultColumnWidthFixed"
                        text: PlacementI18n.i18n("Fixed width")
                        enabled: root._effectiveWidthKind === root._widthKindFixed
                        modified: !root._isPerScreen && root._effectiveWidthKind === root._widthKindFixed && Math.round(root._effectiveWidthValue) !== widthFixedRow.defaultVal
                        onReset: {
                            root._clearSpinFocus(fixedWidthSpin);
                            root.setWidthValue(widthFixedRow.defaultVal);
                            root._syncSpinEditor(fixedWidthSpin, Math.round(root._effectiveWidthValue));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, widthFixedRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, widthFixedRow)

                        Style.SpinBox {
                            id: fixedWidthSpin

                            objectName: "defaultColumnWidthFixedSpin"
                            width: 152
                            from: widthFixedRow.minVal
                            to: widthFixedRow.maxVal
                            stepSize: Math.round(Number(root._scrollConsts.fixedStep ?? 10))
                            editable: true
                            validator: null
                            suffix: widthFixedRow.unitPx
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, fixedWidthSpin.value, widthFixedRow.minVal, widthFixedRow.maxVal, widthFixedRow.unitPx)
                            Accessible.name: PlacementI18n.i18n("Fixed column width")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._writeScoped("defaultColumnWidthValue", "DefaultColumnWidthValue", value, root.setWidthValue);
                            }

                            Binding {
                                target: fixedWidthSpin
                                property: "value"
                                value: Math.round(root._effectiveWidthValue)
                                when: !fixedWidthSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: widthPresetIndexRow

                        readonly property string searchAnchor: "defaultColumnWidthPresetIndex"
                        readonly property int maxVal: root.presetSpinCeiling(root._widthPresetCount)

                        objectName: "row_defaultColumnWidthPresetIndex"
                        text: PlacementI18n.i18n("Preset width")
                        enabled: root._effectiveWidthKind === root._widthKindPreset
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: {
                            root._clearSpinFocus(widthPresetIndexSpin);
                            root._reset(searchAnchor);
                            root._syncSpinEditor(widthPresetIndexSpin, root._effectiveWidthPresetIndex + 1);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, widthPresetIndexRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, widthPresetIndexRow)

                        Style.SpinBox {
                            id: widthPresetIndexSpin

                            objectName: "defaultColumnWidthPresetIndexSpin"
                            width: 132
                            from: 1
                            to: widthPresetIndexRow.maxVal
                            stepSize: 1
                            editable: true
                            validator: null
                            suffix: ""
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, widthPresetIndexSpin.value, 1, widthPresetIndexRow.maxVal, "")
                            Accessible.name: PlacementI18n.i18n("Column width preset number")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._writeScoped("defaultColumnWidthPresetIndex", "DefaultColumnWidthPresetIndex", value - 1, null);
                            }

                            Binding {
                                target: widthPresetIndexSpin
                                property: "value"
                                value: root._effectiveWidthPresetIndex + 1
                                when: !widthPresetIndexSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: columnDisplayRow

                        readonly property string searchAnchor: "defaultColumnDisplay"

                        objectName: "row_defaultColumnDisplay"
                        text: PlacementI18n.i18n("Open new columns as")
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, columnDisplayRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, columnDisplayRow)

                        Style.ComboBox {
                            id: columnDisplayCombo

                            objectName: "defaultColumnDisplayCombo"
                            width: 240
                            model: root._columnDisplayOptions.map(o => o.text)
                            Accessible.name: PlacementI18n.i18n("Open new columns as")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = root._optionIndex(root._columnDisplayOptions, root._effectiveColumnDisplay);
                            }
                            onActivated: idx => {
                                if (idx >= 0 && idx < root._columnDisplayOptions.length)
                                    root._writeScoped("defaultColumnDisplay", "DefaultColumnDisplay", Number(root._columnDisplayOptions[idx].value), null);
                            }

                            Binding {
                                target: columnDisplayCombo
                                property: "currentIndex"
                                value: root._optionIndex(root._columnDisplayOptions, root._effectiveColumnDisplay)
                                when: !columnDisplayCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: columnDisplayCombo.popup
                                property: "width"
                                value: Math.max(columnDisplayCombo.width, 280)
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: columnDisplayCombo.popup
                                property: "x"
                                value: columnDisplayCombo.width - columnDisplayCombo.popup.width
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: columnDisplayCombo.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: columnDisplayCombo.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: heightKindRow

                        readonly property string searchAnchor: "defaultWindowHeightKind"

                        objectName: "row_defaultWindowHeightKind"
                        text: PlacementI18n.i18n("Default height")
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, heightKindRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, heightKindRow)

                        Style.ComboBox {
                            id: heightKindCombo

                            objectName: "defaultWindowHeightKindCombo"
                            width: 240
                            model: root._heightKindOptions.map(o => o.text)
                            Accessible.name: PlacementI18n.i18n("Default window height")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = root._optionIndex(root._heightKindOptions, root._effectiveHeightKind);
                            }
                            onActivated: idx => {
                                if (idx >= 0 && idx < root._heightKindOptions.length)
                                    root._writeScoped("defaultWindowHeightKind", "DefaultWindowHeightKind", Number(root._heightKindOptions[idx].value), null);
                            }

                            Binding {
                                target: heightKindCombo
                                property: "currentIndex"
                                value: root._optionIndex(root._heightKindOptions, root._effectiveHeightKind)
                                when: !heightKindCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: heightKindCombo.popup
                                property: "width"
                                value: Math.max(heightKindCombo.width, 280)
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: heightKindCombo.popup
                                property: "x"
                                value: heightKindCombo.width - heightKindCombo.popup.width
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: heightKindCombo.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: heightKindCombo.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: heightFixedRow

                        readonly property string searchAnchor: "defaultWindowHeightFixed"
                        readonly property int minVal: Math.round(Number(root._scrollConsts.heightFixedMin ?? 100))
                        readonly property int maxVal: Math.round(Number(root._scrollConsts.heightFixedMax ?? 10000))
                        readonly property string unitPx: PlacementI18n.i18nc("pixel unit", "px")

                        objectName: "row_defaultWindowHeightFixed"
                        text: PlacementI18n.i18n("Fixed height")
                        enabled: root._effectiveHeightKind === root._heightKindFixed
                        modified: !root._isPerScreen && root._effectiveHeightKind === root._heightKindFixed && root._isModified("defaultWindowHeightValue")
                        onReset: {
                            root._clearSpinFocus(fixedHeightSpin);
                            root._reset("defaultWindowHeightValue");
                            root._syncSpinEditor(fixedHeightSpin, Math.round(root._effectiveHeightValue));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, heightFixedRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, heightFixedRow)

                        Style.SpinBox {
                            id: fixedHeightSpin

                            objectName: "defaultWindowHeightFixedSpin"
                            width: 152
                            from: heightFixedRow.minVal
                            to: heightFixedRow.maxVal
                            stepSize: Math.round(Number(root._scrollConsts.heightFixedStep ?? 10))
                            editable: true
                            validator: null
                            suffix: heightFixedRow.unitPx
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, fixedHeightSpin.value, heightFixedRow.minVal, heightFixedRow.maxVal, heightFixedRow.unitPx)
                            Accessible.name: PlacementI18n.i18n("Fixed window height")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._writeScoped("defaultWindowHeightValue", "DefaultWindowHeightValue", value, null);
                            }

                            Binding {
                                target: fixedHeightSpin
                                property: "value"
                                value: Math.round(root._effectiveHeightValue)
                                when: !fixedHeightSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: heightPresetIndexRow

                        readonly property string searchAnchor: "defaultWindowHeightPresetIndex"
                        readonly property int maxVal: root.presetSpinCeiling(root._heightPresetCount)

                        objectName: "row_defaultWindowHeightPresetIndex"
                        text: PlacementI18n.i18n("Preset height")
                        enabled: root._effectiveHeightKind === root._heightKindPreset
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: {
                            root._clearSpinFocus(heightPresetIndexSpin);
                            root._reset(searchAnchor);
                            root._syncSpinEditor(heightPresetIndexSpin, root._effectiveHeightPresetIndex + 1);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, heightPresetIndexRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, heightPresetIndexRow)

                        Style.SpinBox {
                            id: heightPresetIndexSpin

                            objectName: "defaultWindowHeightPresetIndexSpin"
                            width: 132
                            from: 1
                            to: heightPresetIndexRow.maxVal
                            stepSize: 1
                            editable: true
                            validator: null
                            suffix: ""
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, heightPresetIndexSpin.value, 1, heightPresetIndexRow.maxVal, "")
                            Accessible.name: PlacementI18n.i18n("Window height preset number")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._writeScoped("defaultWindowHeightPresetIndex", "DefaultWindowHeightPresetIndex", value - 1, null);
                            }

                            Binding {
                                target: heightPresetIndexSpin
                                property: "value"
                                value: root._effectiveHeightPresetIndex + 1
                                when: !heightPresetIndexSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Width and height presets ─────────────────────────────────
            SettingSection {
                id: presetsSection

                readonly property string searchAnchor: "scrollingPresets"

                objectName: "sectionScrollingPresets"
                text: PlacementI18n.i18n("Width and height presets")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, presetsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, presetsSection)

                Text {
                    width: parent.width
                    text: PlacementI18n.i18n("These are the steps the cycling shortcuts walk on a screen with no layout template. A screen using a template walks that template's own lists instead, and each list is replaced whole, so a template that carries widths but no heights leaves the heights here in play.")
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: presetColumnWidthsRow

                        readonly property string searchAnchor: "presetColumnWidths"

                        objectName: "row_presetColumnWidths"
                        text: PlacementI18n.i18n("Column widths")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, presetColumnWidthsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, presetColumnWidthsRow)
                    }

                    Item {
                        width: parent.width
                        implicitHeight: widthPresetsEditor.implicitHeight + Metrics.space12

                        PresetListEditor {
                            id: widthPresetsEditor

                            objectName: "presetColumnWidthsEditor"
                            width: parent.width
                            presets: root._presetColumnWidths
                            maxEntries: Number(root._scrollConsts.presetIndexMax ?? 15) + 1
                            cardName: PlacementI18n.i18nc("accessible name for one preset card, %1 is a percentage", "%1% column width preset")
                            removeName: PlacementI18n.i18nc("accessible name for a preset card's remove button, %1 is a percentage", "Remove the %1% column width preset")
                            addValueName: PlacementI18n.i18nc("accessible name for the add-preset percentage field", "New column width preset percentage")
                            addName: PlacementI18n.i18nc("accessible name for the add-preset button", "Add a column width preset")
                            commit: function (joined) {
                                if (root._values)
                                    root._values.presetColumnWidths = joined;
                            }
                        }
                    }

                    SettingRow {
                        id: presetWindowHeightsRow

                        readonly property string searchAnchor: "presetWindowHeights"

                        objectName: "row_presetWindowHeights"
                        text: PlacementI18n.i18n("Window heights")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, presetWindowHeightsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, presetWindowHeightsRow)
                    }

                    Item {
                        width: parent.width
                        implicitHeight: heightPresetsEditor.implicitHeight + Metrics.space12

                        PresetListEditor {
                            id: heightPresetsEditor

                            objectName: "presetWindowHeightsEditor"
                            width: parent.width
                            presets: root._presetWindowHeights
                            maxEntries: Number(root._scrollConsts.presetIndexMax ?? 15) + 1
                            cardName: PlacementI18n.i18nc("accessible name for one preset card, %1 is a percentage", "%1% window height preset")
                            removeName: PlacementI18n.i18nc("accessible name for a preset card's remove button, %1 is a percentage", "Remove the %1% window height preset")
                            addValueName: PlacementI18n.i18nc("accessible name for the add-preset percentage field", "New window height preset percentage")
                            addName: PlacementI18n.i18nc("accessible name for the add-preset button", "Add a window height preset")
                            vertical: true
                            commit: function (joined) {
                                if (root._values)
                                    root._values.presetWindowHeights = joined;
                            }
                        }
                    }
                }
            }
        }
    }
}
