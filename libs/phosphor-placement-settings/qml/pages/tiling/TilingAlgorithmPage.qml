// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import "../../js/AlgorithmCapabilities.js" as AlgoCaps
import org.phosphor.placementsettings

// Tiling > Algorithm: per-monitor algorithm selector, live preview, built-in
// tuning (max windows, single window shape, master ratio, ratio step size,
// master count), and dynamic per-algorithm custom script parameters.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject scope: root.controller && root.controller.parts ? root.controller.parts.scope : null
    readonly property QtObject overrides: root.controller && root.controller.parts ? root.controller.parts.overrides : null
    readonly property QtObject tuning: root.controller && root.controller.parts ? root.controller.parts.tuning : null
    readonly property QtObject catalog: root.controller && root.controller.parts ? root.controller.parts.catalog : null
    readonly property QtObject algorithms: root.controller && root.controller.parts ? root.controller.parts.algorithms : null

    readonly property int algorithmPreviewWidth: 288
    readonly property int algorithmPreviewHeight: 160
    readonly property string _noAlgorithmToken: "none"

    property int _rev: 0
    property bool _syncingSpinBoxes: false
    property bool _committingSlot: false
    property var _perScreenOverrides: ({})
    property bool _hasAlgorithmOverrides: false

    readonly property string _scopeScreenName: root.scope ? String(root.scope.scopeScreenName || "") : ""
    readonly property bool _isPerScreen: root._scopeScreenName !== ""

    readonly property var _screenBarItems: {
        if (!root.scope || !root.scope.screens)
            return [];
        const raw = root.scope.screens;
        const seen = {};
        const out = [];
        for (let i = 0; i < raw.length; ++i) {
            const entry = raw[i];
            if (!entry)
                continue;
            const nm = String(entry.name || "");
            const phys = root.scope.physicalScreenId ? String(root.scope.physicalScreenId(nm) || nm) : nm;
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

    property var _cachedAlgos: root.tuning ? (root.tuning.algorithms || []) : []
    readonly property var _singleWindowShapeOptions: root.controller ? root.controller.options("singleWindowShape") : []
    readonly property var _maxWindowsMeta: root._meta("maxWindows")
    readonly property var _masterRatioMeta: root._meta("masterRatio")
    readonly property var _ratioStepMeta: root._meta("ratioStepSize")
    readonly property var _masterCountMeta: root._meta("masterCount")

    readonly property string effectiveAlgorithm: {
        const raw = root._scopedValue("defaultAlgorithm", "Algorithm");
        return String(raw ?? "");
    }

    property string selectedAlgorithm: root.effectiveAlgorithm

    readonly property var algoCapabilities: AlgoCaps.capabilitiesFor(root._cachedAlgos, root.selectedAlgorithm)
    readonly property bool algoSupportsSplitRatio: AlgoCaps.supportsSplitRatio(root.algoCapabilities)
    readonly property bool algoSupportsMasterCount: AlgoCaps.supportsMasterCount(root.algoCapabilities)
    readonly property bool algoSupportsCustomParams: AlgoCaps.supportsCustomParams(root.algoCapabilities)
    readonly property bool algoSupportsSingleWindow: AlgoCaps.supportsSingleWindow(root.algoCapabilities)
    readonly property bool algoCenterLayout: AlgoCaps.centerLayout(root.algoCapabilities)

    readonly property var customParamDefs: {
        if (!root.tuning || !AlgoCaps.supportsCustomParams(AlgoCaps.capabilitiesFor(root._cachedAlgos, root.selectedAlgorithm)))
            return [];
        return root.tuning.customParamsForAlgorithm(root.selectedAlgorithm) || [];
    }

    property var liveCustomParams: ({})
    property var liveAlgoSettings: ({})

    readonly property int _effectiveMaxWindows: Math.round(Number(root.tuningValue("maxWindows", "MaxWindows", "maxWindows") ?? root._maxWindowsMeta.defaultValue ?? 5))
    readonly property int _effectiveSingleWindowShape: Math.round(Number(root._scopedValue("singleWindowShape", "SingleWindowAspect") ?? 0))
    readonly property int _effectiveMasterRatioPercent: Math.round(Number(root.tuningValue("masterRatio", "SplitRatio", "splitRatio") ?? root._masterRatioMeta.defaultValue ?? 0.5) * 100)
    readonly property int _effectiveRatioStepPercent: Math.round(Number(root._scopedValue("ratioStepSize", "SplitRatioStep") ?? root._ratioStepMeta.defaultValue ?? 0.05) * 100)
    readonly property int _effectiveMasterCount: Math.round(Number(root.tuningValue("masterCount", "MasterCount", "masterCount") ?? root._masterCountMeta.defaultValue ?? 1))

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _meta(anchor: string): var {
        return root.controller ? root.controller.meta(anchor) : ({});
    }

    function _windowCountCaption(count: int): string {
        return count === 1 ? PlacementI18n.i18n("Max 1 window") : PlacementI18n.i18n("Max %1 windows", count);
    }

    function _scopedValue(anchor: string, overrideKey: string): var {
        void root._rev;
        if (root._scopeScreenName !== "" && root._perScreenOverrides && root._perScreenOverrides.hasOwnProperty(overrideKey))
            return root._perScreenOverrides[overrideKey];
        return root._values ? root._values[anchor] : undefined;
    }

    function _writeScoped(anchor: string, overrideKey: string, value: var): void {
        if (root._scopeScreenName !== "" && root.overrides)
            root.overrides.setOverride(root._scopeScreenName, overrideKey, value);
        else if (root._values)
            root._values[anchor] = value;
    }

    function tuningValue(anchor: string, overrideKey: string, tuningKey: string): var {
        void root._rev;
        if (root._scopeScreenName !== "" && root._perScreenOverrides && root._perScreenOverrides.hasOwnProperty(overrideKey))
            return root._perScreenOverrides[overrideKey];
        const live = root.liveAlgoSettings ? root.liveAlgoSettings[tuningKey] : undefined;
        if (live !== undefined)
            return live;
        return root._values ? root._values[anchor] : undefined;
    }

    function writeTuning(anchor: string, overrideKey: string, tuningKey: string, value: var, setter: var): void {
        root.setLiveAlgoSetting(tuningKey, value);
        root._commitSlot(function () {
            if (root._scopeScreenName !== "" && root.overrides)
                root.overrides.setOverride(root._scopeScreenName, overrideKey, value);
            else if (setter)
                setter(root.selectedAlgorithm, value);
            else if (root._values)
                root._values[anchor] = value;
        });
    }

    function _seedLiveCustomParams(defs: var): void {
        const m = {};
        const list = defs || [];
        for (let i = 0; i < list.length; ++i) {
            const d = list[i];
            m[d.name] = (d.value !== undefined ? d.value : d.defaultValue);
        }
        root.liveCustomParams = m;
    }

    function setLiveCustomParam(name: string, value: var): void {
        const m = Object.assign({}, root.liveCustomParams);
        m[name] = value;
        root.liveCustomParams = m;
    }

    function _customParamValue(paramName: string): var {
        const v = root.liveCustomParams[paramName];
        if (v !== undefined)
            return v;
        for (let i = 0; i < root.customParamDefs.length; ++i) {
            const d = root.customParamDefs[i];
            if (d && d.name === paramName)
                return d.value !== undefined ? d.value : d.defaultValue;
        }
        return undefined;
    }

    function _seedLiveAlgoSettings(): void {
        if (!root.tuning) {
            root.liveAlgoSettings = ({});
            return;
        }
        root.liveAlgoSettings = root.tuning.algorithmSettingsFor(root.selectedAlgorithm) || ({});
    }

    function setLiveAlgoSetting(key: string, value: var): void {
        if (root._isPerScreen)
            return;
        const m = Object.assign({}, root.liveAlgoSettings);
        m[key] = value;
        root.liveAlgoSettings = m;
    }

    function _commitSlot(write: var): void {
        root._committingSlot = true;
        try {
            write();
        } finally {
            root._committingSlot = false;
        }
    }

    function _reloadPerScreenOverrides(): void {
        if (root._scopeScreenName === "" || !root.overrides) {
            root._perScreenOverrides = ({});
            root._hasAlgorithmOverrides = false;
        } else {
            root._perScreenOverrides = root.overrides.overrides(root._scopeScreenName) || ({});
            root._hasAlgorithmOverrides = root.overrides.hasOverrides(root._scopeScreenName, "algorithm") === true;
        }
    }

    function _parsePlainIntSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        try {
            const parsed = Number.fromLocaleString(locale, trimmed);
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

    function _syncAllSpinEditors(): void {
        root._syncSpinEditor(maxWindowsSpin, root._effectiveMaxWindows);
        root._syncSpinEditor(masterCountSpin, root._effectiveMasterCount);
    }

    function _optionIndex(options: var, value: var): int {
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

    function _defaultAlgoMaxWindows(): int {
        const minVal = Math.round(Number(root._maxWindowsMeta.minimum ?? 1));
        const maxVal = Math.round(Number(root._maxWindowsMeta.maximum ?? 12));
        const capVal = root.algoCapabilities && root.algoCapabilities.defaultMaxWindows !== undefined ? Number(root.algoCapabilities.defaultMaxWindows) : undefined;
        const raw = (capVal !== undefined && isFinite(capVal)) ? Math.round(capVal) : Math.round(Number(root._maxWindowsMeta.defaultValue ?? 5));
        return Math.max(minVal, Math.min(maxVal, raw));
    }

    function _defaultAlgoSplitRatio(): real {
        const minVal = Number(root._masterRatioMeta.minimum ?? 0.1);
        const maxVal = Number(root._masterRatioMeta.maximum ?? 0.9);
        const capVal = AlgoCaps.defaultSplitRatio(root.algoCapabilities);
        const raw = (capVal !== undefined && isFinite(Number(capVal))) ? Number(capVal) : Number(root._masterRatioMeta.defaultValue ?? 0.5);
        return Math.max(minVal, Math.min(maxVal, raw));
    }

    function _defaultAlgoMasterCount(): int {
        return Math.round(Number(root._masterCountMeta.defaultValue ?? 1));
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    onEffectiveAlgorithmChanged: root.selectedAlgorithm = root.effectiveAlgorithm
    onCustomParamDefsChanged: root._seedLiveCustomParams(root.customParamDefs)
    onSelectedAlgorithmChanged: root._seedLiveAlgoSettings()
    on_CachedAlgosChanged: root._seedLiveAlgoSettings()
    on_ScopeScreenNameChanged: {
        root._reloadPerScreenOverrides();
        root._syncAllSpinEditors();
    }

    Component.onCompleted: {
        root._reloadPerScreenOverrides();
        root._seedLiveCustomParams(root.customParamDefs);
        root._seedLiveAlgoSettings();
    }

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root.overrides

        function onChanged() {
            root._reloadPerScreenOverrides();
        }
    }

    Connections {
        target: root.tuning

        function onPerAlgorithmSettingsChanged() {
            if (root._committingSlot)
                return;
            root._seedLiveAlgoSettings();
            root._seedLiveCustomParams(root.algoSupportsCustomParams && root.tuning ? root.tuning.customParamsForAlgorithm(root.selectedAlgorithm) : []);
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

            // ── Algorithm section (per-monitor) ──────────────────────────
            SettingSection {
                id: algorithmSection

                readonly property string searchAnchor: "algorithm"

                objectName: "sectionAlgorithm"
                text: PlacementI18n.i18n("Algorithm")

                trailing: ScreenBar {
                    id: algorithmScreenBar

                    objectName: "algorithmScreenBar"
                    visible: root.scope !== null
                    screens: root._screenBarItems
                    currentScreen: root._scopeScreenName
                    currentScreenModified: root._hasAlgorithmOverrides
                    label: PlacementI18n.i18n("Monitor scope")
                    onScreenPicked: screenId => {
                        if (root.scope)
                            root.scope.scopeScreenName = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        if (root.overrides) {
                            root.overrides.clearOverrides(screenId, "algorithm");
                            root._reloadPerScreenOverrides();
                            root._syncAllSpinEditors();
                        }
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, algorithmSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, algorithmSection)

                // Framed preview + picker card
                Rectangle {
                    id: previewCard

                    objectName: "algorithmPreviewCardFrame"
                    width: parent.width
                    height: previewCardBody.implicitHeight + 2 * Metrics.space16
                    radius: Metrics.radiusCard
                    color: Theme.card
                    border.width: Metrics.lineWidth
                    border.color: Theme.line

                    AlgorithmPreviewCard {
                        id: previewCardBody

                        x: Metrics.padCard
                        y: Metrics.space16
                        width: Math.max(0, parent.width - 2 * Metrics.padCard)
                        algorithms: root.algorithms
                        catalog: root.catalog
                        previewWidth: root.algorithmPreviewWidth
                        previewHeight: root.algorithmPreviewHeight
                        algorithmId: root.selectedAlgorithm
                        description: AlgoCaps.description(root.algoCapabilities)
                        currentAlgorithmId: root.effectiveAlgorithm
                        captionText: root._windowCountCaption(maxWindowsSpin.value)
                        windowCount: maxWindowsSpin.value
                        splitRatio: {
                            if (root.algoSupportsSplitRatio)
                                return masterRatioSlider.value / 100;
                            const catalogRatio = AlgoCaps.defaultSplitRatio(root.algoCapabilities);
                            return catalogRatio !== undefined ? catalogRatio : Number(root._values ? root._values.masterRatio : 0.5);
                        }
                        supportsMasterCount: root.algoSupportsMasterCount
                        masterCount: masterCountSpin.value
                        customParams: root.liveCustomParams
                        zoneNumberDisplay: AlgoCaps.zoneNumberDisplay(root.algoCapabilities)
                        onAlgorithmActivated: selectedId => {
                            const algoId = selectedId === "" ? String(root._values ? root._values.defaultAlgorithm : "") : selectedId;
                            if (algoId === root._noAlgorithmToken || algoId === "")
                                return;
                            root.selectedAlgorithm = algoId;
                            root._writeScoped("defaultAlgorithm", "Algorithm", algoId);
                        }
                    }
                }

                SettingGroup {
                    width: parent.width
                    visible: root.selectedAlgorithm !== root._noAlgorithmToken

                    SettingRow {
                        id: maxWindowsRow

                        readonly property string searchAnchor: "maxWindows"
                        readonly property int minVal: Math.round(Number(root._maxWindowsMeta.minimum ?? 1))
                        readonly property int maxVal: Math.round(Number(root._maxWindowsMeta.maximum ?? 12))

                        objectName: "row_maxWindows"
                        enabled: root.selectedAlgorithm !== root._noAlgorithmToken
                        text: PlacementI18n.i18n("Max windows")
                        modified: !root._isPerScreen && root._effectiveMaxWindows !== root._defaultAlgoMaxWindows()
                        onReset: {
                            root._clearSpinFocus(maxWindowsSpin);
                            const defVal = root._defaultAlgoMaxWindows();
                            root.writeTuning("maxWindows", "MaxWindows", "maxWindows", defVal, root.tuning ? root.tuning.setAlgorithmMaxWindows : null);
                            root._syncSpinEditor(maxWindowsSpin, root._effectiveMaxWindows);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, maxWindowsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, maxWindowsRow)

                        Style.SpinBox {
                            id: maxWindowsSpin

                            objectName: "maxWindowsSpinBox"
                            from: maxWindowsRow.minVal
                            to: maxWindowsRow.maxVal
                            editable: true
                            validator: null
                            valueFromText: (text, locale) => root._parsePlainIntSpin(text, locale, maxWindowsSpin.value, maxWindowsRow.minVal, maxWindowsRow.maxVal)
                            Accessible.name: PlacementI18n.i18n("Maximum windows")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root.writeTuning("maxWindows", "MaxWindows", "maxWindows", value, root.tuning ? root.tuning.setAlgorithmMaxWindows : null);
                            }

                            Binding {
                                target: maxWindowsSpin
                                property: "value"
                                value: root._effectiveMaxWindows
                                when: !maxWindowsSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: singleWindowShapeRow

                        readonly property string searchAnchor: "singleWindowShape"

                        objectName: "row_singleWindowShape"
                        enabled: root.selectedAlgorithm !== root._noAlgorithmToken && !root.algoSupportsSingleWindow
                        visible: enabled
                        text: PlacementI18n.i18n("Single window shape")
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, singleWindowShapeRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, singleWindowShapeRow)

                        Style.ComboBox {
                            id: singleWindowShapeCombo

                            objectName: "singleWindowShapeCombo"
                            width: 220
                            model: root._singleWindowShapeOptions.map(o => o.text)
                            Accessible.name: PlacementI18n.i18n("Single window shape")
                            onModelChanged: {
                                if (!popup.visible && count > 0)
                                    currentIndex = root._optionIndex(root._singleWindowShapeOptions, root._effectiveSingleWindowShape);
                            }
                            onActivated: idx => {
                                if (idx >= 0 && idx < root._singleWindowShapeOptions.length)
                                    root._writeScoped("singleWindowShape", "SingleWindowAspect", root._singleWindowShapeOptions[idx].value);
                            }

                            Binding {
                                target: singleWindowShapeCombo
                                property: "currentIndex"
                                value: root._optionIndex(root._singleWindowShapeOptions, root._effectiveSingleWindowShape)
                                when: !singleWindowShapeCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: singleWindowShapeCombo.popup
                                property: "width"
                                value: Math.max(singleWindowShapeCombo.width, 260)
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: singleWindowShapeCombo.popup
                                property: "x"
                                value: singleWindowShapeCombo.width - singleWindowShapeCombo.popup.width
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: singleWindowShapeCombo.popup
                                property: "leftMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }

                            Binding {
                                target: singleWindowShapeCombo.popup
                                property: "rightMargin"
                                value: Metrics.space8
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: masterRatioRow

                        readonly property string searchAnchor: "masterRatio"

                        objectName: "row_masterRatio"
                        visible: root.algoSupportsSplitRatio
                        text: root.algoCenterLayout ? PlacementI18n.i18n("Center ratio") : PlacementI18n.i18n("Master ratio")
                        modified: !root._isPerScreen && Math.abs(root._effectiveMasterRatioPercent - Math.round(root._defaultAlgoSplitRatio() * 100)) > 0
                        onReset: root.writeTuning("masterRatio", "SplitRatio", "splitRatio", root._defaultAlgoSplitRatio(), root.tuning ? root.tuning.setAlgorithmSplitRatio : null)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, masterRatioRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, masterRatioRow)

                        Style.Slider {
                            id: masterRatioSlider

                            objectName: "masterRatioSlider"
                            from: Math.round(Number(root._masterRatioMeta.minimum ?? 0.1) * 100)
                            to: Math.round(Number(root._masterRatioMeta.maximum ?? 0.9) * 100)
                            stepSize: 5
                            decimals: 0
                            suffix: PlacementI18n.i18nc("percent sign suffix", "%")
                            Accessible.name: root.algoCenterLayout ? PlacementI18n.i18n("Center ratio") : PlacementI18n.i18n("Master ratio")
                            onMoved: root.writeTuning("masterRatio", "SplitRatio", "splitRatio", Math.round(value) / 100, root.tuning ? root.tuning.setAlgorithmSplitRatio : null)

                            Binding {
                                target: masterRatioSlider
                                property: "value"
                                value: root._effectiveMasterRatioPercent
                                when: !masterRatioSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: ratioStepSizeRow

                        readonly property string searchAnchor: "ratioStepSize"

                        objectName: "row_ratioStepSize"
                        visible: root.algoSupportsSplitRatio
                        text: PlacementI18n.i18n("Ratio step size")
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, ratioStepSizeRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, ratioStepSizeRow)

                        Style.Slider {
                            id: ratioStepSizeSlider

                            objectName: "ratioStepSizeSlider"
                            from: Math.round(Number(root._ratioStepMeta.minimum ?? 0.01) * 100)
                            to: Math.round(Number(root._ratioStepMeta.maximum ?? 0.25) * 100)
                            stepSize: 1
                            decimals: 0
                            suffix: PlacementI18n.i18nc("percent sign suffix", "%")
                            Accessible.name: PlacementI18n.i18n("Ratio step size")
                            onMoved: root._writeScoped("ratioStepSize", "SplitRatioStep", Math.round(value) / 100)

                            Binding {
                                target: ratioStepSizeSlider
                                property: "value"
                                value: root._effectiveRatioStepPercent
                                when: !ratioStepSizeSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: masterCountRow

                        readonly property string searchAnchor: "masterCount"
                        readonly property int minVal: Math.round(Number(root._masterCountMeta.minimum ?? 1))
                        readonly property int maxVal: Math.round(Number(root._masterCountMeta.maximum ?? 5))

                        objectName: "row_masterCount"
                        visible: root.algoSupportsMasterCount
                        text: root.algoCenterLayout ? PlacementI18n.i18n("Center count") : PlacementI18n.i18n("Master count")
                        modified: !root._isPerScreen && root._effectiveMasterCount !== root._defaultAlgoMasterCount()
                        onReset: {
                            root._clearSpinFocus(masterCountSpin);
                            const defVal = root._defaultAlgoMasterCount();
                            root.writeTuning("masterCount", "MasterCount", "masterCount", defVal, root.tuning ? root.tuning.setAlgorithmMasterCount : null);
                            root._syncSpinEditor(masterCountSpin, root._effectiveMasterCount);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, masterCountRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, masterCountRow)

                        Style.SpinBox {
                            id: masterCountSpin

                            objectName: "masterCountSpinBox"
                            from: masterCountRow.minVal
                            to: masterCountRow.maxVal
                            editable: true
                            validator: null
                            valueFromText: (text, locale) => root._parsePlainIntSpin(text, locale, masterCountSpin.value, masterCountRow.minVal, masterCountRow.maxVal)
                            Accessible.name: root.algoCenterLayout ? PlacementI18n.i18n("Center count") : PlacementI18n.i18n("Master count")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root.writeTuning("masterCount", "MasterCount", "masterCount", value, root.tuning ? root.tuning.setAlgorithmMasterCount : null);
                            }

                            Binding {
                                target: masterCountSpin
                                property: "value"
                                value: root._effectiveMasterCount
                                when: !masterCountSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Custom algorithm parameters ──────────────────────────────
            SettingSection {
                id: customParamsSection

                objectName: "sectionCustomParams"
                visible: root.customParamDefs.length > 0
                text: PlacementI18n.i18n("Algorithm parameters")

                SettingGroup {
                    width: parent.width

                    Repeater {
                        model: root.customParamDefs

                        SettingRow {
                            id: paramRow

                            required property var modelData
                            readonly property string paramName: String(modelData.name || "")
                            readonly property string paramType: String(modelData.type || "")
                            readonly property string paramLabel: String(modelData.description || paramName)
                            readonly property var enumOptions: modelData.enumOptions || []
                            readonly property var paramValue: root._customParamValue(paramName)
                            readonly property real paramMin: modelData.minValue !== undefined ? Number(modelData.minValue) : 0
                            readonly property real paramMax: {
                                const mx = modelData.maxValue !== undefined ? Number(modelData.maxValue) : 1;
                                return mx > paramMin ? mx : paramMin + 1;
                            }
                            readonly property real paramRange: paramMax - paramMin
                            readonly property int paramScale: paramRange <= 1 ? 100 : (paramRange <= 10 ? 10 : 1)
                            readonly property bool paramModified: {
                                if (modelData.defaultValue === undefined)
                                    return false;
                                const cur = paramRow.paramValue;
                                const def = modelData.defaultValue;
                                if (typeof def === "boolean")
                                    return Boolean(cur) !== def;
                                if (typeof def === "number")
                                    return Math.abs(Number(cur) - def) > 0.0001;
                                return String(cur ?? "") !== String(def ?? "");
                            }

                            objectName: "rowCustomParam_" + paramRow.paramName
                            text: paramRow.paramLabel
                            modified: paramRow.paramModified
                            onReset: {
                                const defVal = paramRow.modelData.defaultValue;
                                if (defVal === undefined)
                                    return;
                                root.setLiveCustomParam(paramRow.paramName, defVal);
                                if (root.tuning)
                                    root._commitSlot(() => root.tuning.setCustomParam(root.selectedAlgorithm, paramRow.paramName, defVal));
                            }

                            Loader {
                                id: paramLoader

                                sourceComponent: {
                                    if (paramRow.paramType === "number")
                                        return numberParamComponent;
                                    if (paramRow.paramType === "bool")
                                        return boolParamComponent;
                                    if (paramRow.paramType === "enum")
                                        return enumParamComponent;
                                    return null;
                                }
                            }

                            Component {
                                id: numberParamComponent

                                Style.Slider {
                                    id: paramSlider

                                    objectName: "customParamSlider_" + paramRow.paramName
                                    from: paramRow.paramMin * paramRow.paramScale
                                    to: paramRow.paramMax * paramRow.paramScale
                                    stepSize: 1
                                    decimals: paramRow.paramScale === 10 ? 1 : 0
                                    suffix: paramRow.paramScale === 100 ? PlacementI18n.i18nc("percent sign suffix", "%") : ""
                                    format: paramRow.paramScale === 10 ? (v => (Math.round(v) / 10).toFixed(1)) : null
                                    Accessible.name: paramRow.paramLabel
                                    onMoved: {
                                        const v = Math.min(paramRow.paramMax, Math.max(paramRow.paramMin, Math.round(value) / paramRow.paramScale));
                                        root.setLiveCustomParam(paramRow.paramName, v);
                                        if (root.tuning)
                                            root._commitSlot(() => root.tuning.setCustomParam(root.selectedAlgorithm, paramRow.paramName, v));
                                    }

                                    Binding {
                                        target: paramSlider
                                        property: "value"
                                        value: typeof paramRow.paramValue === "number" ? paramRow.paramValue * paramRow.paramScale : paramSlider.from
                                        when: !paramSlider.pressed
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            Component {
                                id: boolParamComponent

                                Style.Switch {
                                    id: paramSwitch

                                    objectName: "customParamSwitch_" + paramRow.paramName
                                    Accessible.name: paramRow.paramLabel
                                    onToggled: {
                                        root.setLiveCustomParam(paramRow.paramName, checked);
                                        if (root.tuning)
                                            root._commitSlot(() => root.tuning.setCustomParam(root.selectedAlgorithm, paramRow.paramName, checked));
                                    }

                                    Binding {
                                        target: paramSwitch
                                        property: "checked"
                                        value: paramRow.paramValue === true
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            Component {
                                id: enumParamComponent

                                Style.ComboBox {
                                    id: paramCombo

                                    objectName: "customParamCombo_" + paramRow.paramName
                                    width: 200
                                    model: paramRow.enumOptions
                                    Accessible.name: paramRow.paramLabel
                                    displayText: currentIndex >= 0 ? currentText : String(paramRow.paramValue ?? "")
                                    onModelChanged: {
                                        if (!popup.visible && count > 0)
                                            currentIndex = paramRow.enumOptions.indexOf(paramRow.paramValue);
                                    }
                                    onActivated: idx => {
                                        if (idx >= 0 && idx < paramRow.enumOptions.length) {
                                            const chosen = String(paramRow.enumOptions[idx]);
                                            root.setLiveCustomParam(paramRow.paramName, chosen);
                                            if (root.tuning)
                                                root._commitSlot(() => root.tuning.setCustomParam(root.selectedAlgorithm, paramRow.paramName, chosen));
                                        }
                                    }

                                    Binding {
                                        target: paramCombo
                                        property: "currentIndex"
                                        value: paramRow.enumOptions.indexOf(paramRow.paramValue)
                                        when: !paramCombo.popup.visible
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: paramCombo.popup
                                        property: "width"
                                        value: Math.max(paramCombo.width, 240)
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: paramCombo.popup
                                        property: "x"
                                        value: paramCombo.width - paramCombo.popup.width
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: paramCombo.popup
                                        property: "leftMargin"
                                        value: Metrics.space8
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: paramCombo.popup
                                        property: "rightMargin"
                                        value: Metrics.space8
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
