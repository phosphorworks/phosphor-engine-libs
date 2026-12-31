// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// One overlay shader assignment card: the global default (path "") or a
// per-layout override (path = layout UUID). Uses Phosphor.Design and
// Phosphor.Style directly with reactive latch, debounced parameter writes,
// and inline preset management.
Item {
    id: root

    /// "" for the global default, a layout UUID (with braces) otherwise.
    required property string assignmentPath
    required property string cardLabel
    property bool isBaseline: false
    /// The ConfigPage of Overlays > Layouts, with parts `overlays` and `presets`.
    required property QtObject controller

    readonly property var bridge: root.controller ? root.controller.parts.overlays : null
    readonly property QtObject presetBridge: root.controller && root.controller.parts ? root.controller.parts.presets : null
    readonly property Item _overlay: T.Overlay.overlay

    // Session-local "user opened the editor" latch; writes nothing until first edit.
    property bool _editorLatch: false
    readonly property bool _editing: root.isBaseline || root._hasOverride || root._editorLatch

    // Reactive model state
    property var _effects: []
    property bool _hasOverride: false
    property var _raw: ({})
    property var _resolved: ({})
    property var _paramDefs: []
    property string _paramDefsShaderId: ""
    property var _effectiveParams: ({})
    property var _lockedParams: ({})
    property bool _syncingSpinBoxes: false

    // Preset row state
    property var _presetRows: []
    property var _presetParams: ({})
    property string _presetFailure: ""
    property string _presetDialogMode: "saveAs"
    property Item _presetFocusReturn: null

    // Pending debounced parameter write state
    property var _pendingParams: null
    property string _pendingShaderId: ""

    readonly property string _editShaderId: (root._hasOverride || root.isBaseline) ? (root._raw.shaderId || "") : (root._resolved.shaderId || "")
    readonly property var _editParams: (root._hasOverride || root.isBaseline) ? (root._raw.parameters || ({})) : (root._resolved.parameters || ({}))
    readonly property string _editPresetId: (root._hasOverride || root.isBaseline) ? (root._raw.presetId || "") : (root._resolved.presetId || "")
    readonly property var _ownParams: root._raw.parameters || ({})

    readonly property string _deltaKeySignature: {
        if (root._editPresetId.length === 0)
            return "";
        return Object.keys(root._ownParams || {}).sort().join(",");
    }

    readonly property var _overriddenParams: {
        const signature = root._deltaKeySignature;
        if (signature.length === 0)
            return ({});
        const marks = {};
        for (const key of signature.split(","))
            marks[key] = true;
        return marks;
    }

    readonly property bool _editShaderMissing: {
        if (root._editShaderId.length === 0)
            return false;
        for (let i = 0; i < root._effects.length; ++i) {
            if (root._effects[i] && root._effects[i].id === root._editShaderId)
                return false;
        }
        return true;
    }

    readonly property var _shaderOptions: {
        const out = [
            {
                "id": "",
                "label": PlacementI18n.i18nc("@item no overlay shader assigned", "None")
            }
        ];
        const sorted = (root._effects || []).slice().sort((a, b) => {
            const catA = String(a && a.category ? a.category : "");
            const catB = String(b && b.category ? b.category : "");
            if (catA !== catB)
                return catA.localeCompare(catB);
            const nameA = String(a && a.name ? a.name : "");
            const nameB = String(b && b.name ? b.name : "");
            return nameA.localeCompare(nameB);
        });
        for (let i = 0; i < sorted.length; ++i) {
            const eff = sorted[i];
            if (!eff || !eff.id)
                continue;
            const cat = String(eff.category || "");
            const name = String(eff.name || eff.id);
            out.push({
                "id": String(eff.id),
                "label": cat.length > 0 ? (cat + " / " + name) : name
            });
        }
        if (root._editShaderMissing) {
            out.push({
                "id": root._editShaderId,
                "label": root._shaderName(root._editShaderId)
            });
        }
        return out;
    }

    readonly property bool _hasAnyLocked: {
        if (!root._lockedParams)
            return false;
        const keys = Object.keys(root._lockedParams);
        for (let i = 0; i < keys.length; ++i) {
            if (root._lockedParams[keys[i]] === true)
                return true;
        }
        return false;
    }

    // Preset row derived state
    readonly property bool _hasPreset: root._editPresetId.length > 0
    readonly property bool _presetMissing: root._hasPreset && root._presetIndexOfId(root._editPresetId) < 0
    readonly property bool _presetReadOnly: {
        const i = root._presetIndexOfId(root._editPresetId);
        return i >= 0 ? (root._presetRows[i].readOnly === true) : false;
    }
    readonly property bool _presetModified: {
        if (!root._hasPreset || root._presetMissing)
            return false;
        return Object.keys(root._ownParams || {}).length > 0;
    }
    readonly property var _presetSavePayload: Object.assign({}, root._presetParams || {}, root._ownParams || {})
    readonly property var _presetOptions: {
        const out = [
            {
                "id": "",
                "name": PlacementI18n.i18nc("@item:inlistbox no shader preset", "None"),
                "readOnly": false
            }
        ];
        for (let i = 0; i < root._presetRows.length; ++i)
            out.push(root._presetRows[i]);
        if (root._presetMissing) {
            out.push({
                "id": root._editPresetId,
                "name": PlacementI18n.i18nc("@item:inlistbox preset that no longer exists", "Missing preset"),
                "readOnly": true
            });
        }
        return out;
    }

    function _numberOr(value: var, fallback: real): real {
        if (value === undefined || value === null)
            return fallback;
        const n = Number(value);
        return isFinite(n) ? n : fallback;
    }

    function _paramValue(param: var): var {
        if (!param)
            return undefined;
        if (root._effectiveParams && root._effectiveParams[param.id] !== undefined)
            return root._effectiveParams[param.id];
        return param.default;
    }

    function _toHexArgb(c: color): string {
        function pad(v: real): string {
            return Math.max(0, Math.min(255, Math.round(v * 255))).toString(16).padStart(2, "0");
        }
        return ("#" + pad(c.a) + pad(c.r) + pad(c.g) + pad(c.b)).toUpperCase();
    }

    function _parseIntSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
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
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
            spin.focus = false;
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _clearParamSpinFocus(onlyParamId: string): void {
        try {
            root._syncingSpinBoxes = true;
            for (let i = 0; i < paramsRepeater.count; ++i) {
                const row = paramsRepeater.itemAt(i);
                if (!row || row._pType !== "int")
                    continue;
                if (onlyParamId.length > 0 && row._pId !== onlyParamId)
                    continue;
                if (row.controlItem)
                    row.controlItem.focus = false;
            }
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _syncParamSpinEditors(onlyParamId: string): void {
        for (let i = 0; i < paramsRepeater.count; ++i) {
            const row = paramsRepeater.itemAt(i);
            if (!row || row._pType !== "int" || !row.controlItem)
                continue;
            if (onlyParamId.length > 0 && row._pId !== onlyParamId)
                continue;
            const fb = Math.round(root._numberOr(row.modelData ? row.modelData.default : 0, 0));
            const targetVal = Math.round(root._numberOr(root._paramValue(row.modelData), fb));
            root._syncSpinEditor(row.controlItem, targetVal);
        }
    }

    function _shaderOptionIndex(): int {
        for (let i = 0; i < root._shaderOptions.length; ++i) {
            if (root._shaderOptions[i].id === root._editShaderId)
                return i;
        }
        return 0;
    }

    function _presetIndexOfId(id: string): int {
        for (let i = 0; i < root._presetRows.length; ++i) {
            if (root._presetRows[i].id === id)
                return i;
        }
        return -1;
    }

    function _presetOptionIndex(): int {
        for (let i = 0; i < root._presetOptions.length; ++i) {
            if (root._presetOptions[i].id === root._editPresetId)
                return i;
        }
        return 0;
    }

    function _refreshPresets(): void {
        const presetBridge = root.controller ? root.controller.parts.presets : null;
        root._presetRows = (presetBridge && root._editShaderId.length > 0) ? presetBridge.presetsFor(root._editShaderId) : [];
        root._presetParams = (presetBridge && root._hasPreset && root._editShaderId.length > 0) ? presetBridge.presetParams(root._editShaderId, root._editPresetId) : ({});
    }

    function _recomputeEffectiveParams(): void {
        const deltas = root._editParams || {};
        const presetBridge = root.controller ? root.controller.parts.presets : null;
        if (!presetBridge || root._editPresetId.length === 0 || root._editShaderId.length === 0) {
            root._effectiveParams = deltas;
            return;
        }
        root._effectiveParams = presetBridge.effectiveParams(root._editShaderId, root._editPresetId, deltas);
    }

    function _refreshEffects(): void {
        if (!root.bridge)
            return;
        root._effects = root.bridge.availableShaderEffects();
    }

    function _refreshParamDefs(): void {
        root._paramDefsShaderId = root._editShaderId;
        root._paramDefs = (root.bridge && root._editShaderId.length > 0) ? root.bridge.shaderParameters(root._editShaderId) : [];
    }

    function _paramsEqual(a: var, b: var): bool {
        if (a === b)
            return true;
        if (!a || !b)
            return false;
        for (const k in a) {
            if (a[k] !== b[k])
                return false;
        }
        for (const k2 in b) {
            if (!(k2 in a))
                return false;
        }
        return true;
    }

    function refresh(): void {
        if (!root.bridge)
            return;
        var wasOverride = root._hasOverride;
        var prevEditShaderId = root._editShaderId;
        var prevEditParams = root._editParams;

        var state = root.bridge.nodeState(root.assignmentPath);
        root._hasOverride = state.hasOverride;
        if (wasOverride && !root._hasOverride)
            root._editorLatch = false;
        root._raw = state.raw;
        root._resolved = state.resolved;

        if (root._pendingParams !== null && (wasOverride !== root._hasOverride || prevEditShaderId !== root._editShaderId || !root._paramsEqual(prevEditParams, root._editParams)))
            root._dropPendingParams();

        if (prevEditShaderId !== root._editShaderId || root._paramDefsShaderId !== root._editShaderId)
            root._refreshParamDefs();
        root._refreshPresets();
    }

    function _shaderName(id: string): string {
        if (!id || id.length === 0)
            return PlacementI18n.i18nc("@item no overlay shader assigned", "None");
        for (let i = 0; i < root._effects.length; ++i) {
            if (root._effects[i] && root._effects[i].id === id)
                return root._effects[i].name;
        }
        return PlacementI18n.i18nc("@item the assigned overlay shader pack is not installed", "Missing shader %1", id);
    }

    function _writeNode(shaderId: string, params: var): void {
        if (!root.bridge)
            return;
        root.bridge.setShaderOverride(root.assignmentPath, shaderId, params);
    }

    function _queueParamWrite(shaderId: string, paramId: string, value: var): void {
        const base = (root._pendingParams !== null && root._pendingShaderId === shaderId) ? root._pendingParams : root._editParams;
        const next = ({});
        for (const k in base)
            next[k] = base[k];
        next[paramId] = value;
        root._pendingParams = next;
        root._pendingShaderId = shaderId;
        paramWriteDebounce.restart();
    }

    function _dropPendingParams(): void {
        paramWriteDebounce.stop();
        root._pendingParams = null;
        root._pendingShaderId = "";
    }

    function _toggleLock(paramId: string): void {
        const next = Object.assign({}, root._lockedParams || {});
        if (next[paramId] === true)
            delete next[paramId];
        else
            next[paramId] = true;
        root._lockedParams = next;
    }

    function _toggleAllLocks(): void {
        if (root._hasAnyLocked) {
            root._lockedParams = ({});
            return;
        }
        const next = {};
        for (let i = 0; i < root._paramDefs.length; ++i) {
            const p = root._paramDefs[i];
            if (p && p.id !== undefined)
                next[p.id] = true;
        }
        root._lockedParams = next;
    }

    function _rollParam(param: var): var {
        switch (param.type) {
        case "number":
        case "float":
            {
                const minF = root._numberOr(param.min, 0);
                const maxF = root._numberOr(param.max, 1);
                const stepF = root._numberOr(param.step, 0);
                let f = minF + Math.random() * (maxF - minF);
                if (stepF > 0) {
                    f = Math.round(f / stepF) * stepF;
                    f = Math.min(maxF, Math.max(minF, f));
                }
                return f;
            }
        case "int":
            {
                const minI = Math.round(root._numberOr(param.min, 0));
                const maxI = Math.round(root._numberOr(param.max, 100));
                return Math.min(maxI, Math.max(minI, Math.floor(minI + Math.random() * (maxI - minI + 1))));
            }
        case "bool":
            return Math.random() < 0.5;
        case "enum":
            {
                const opts = param.enumOptions || [];
                return opts.length > 0 ? opts[Math.floor(Math.random() * opts.length)] : param.default;
            }
        case "color":
            {
                const r = Math.floor(Math.random() * 256).toString(16).padStart(2, "0");
                const g = Math.floor(Math.random() * 256).toString(16).padStart(2, "0");
                const b = Math.floor(Math.random() * 256).toString(16).padStart(2, "0");
                return ("#FF" + r + g + b).toUpperCase();
            }
        default:
            return param.default;
        }
    }

    function _computeRandomized(): var {
        const next = {};
        for (let i = 0; i < root._paramDefs.length; ++i) {
            const p = root._paramDefs[i];
            if (!p || p.id === undefined)
                continue;
            if ((root._lockedParams && root._lockedParams[p.id] === true) || p.type === "image") {
                const preserved = root._paramValue(p);
                if (preserved !== undefined)
                    next[p.id] = preserved;
                continue;
            }
            const rolled = root._rollParam(p);
            if (rolled !== undefined)
                next[p.id] = rolled;
        }
        return next;
    }

    function _computeDefaults(): var {
        const next = {};
        for (let i = 0; i < root._paramDefs.length; ++i) {
            const p = root._paramDefs[i];
            if (!p || p.id === undefined)
                continue;
            if (p.default !== undefined)
                next[p.id] = p.default;
        }
        return next;
    }

    function _resetSingleParam(param: var): void {
        if (!param || !param.id)
            return;
        root._clearParamSpinFocus(String(param.id));
        root._dropPendingParams();
        const next = Object.assign({}, root._editParams || {});
        if (root._editPresetId.length > 0)
            delete next[param.id];
        else if (param.default !== undefined)
            next[param.id] = param.default;
        else
            delete next[param.id];
        root._writeNode(root._editShaderId, next);
        root._syncParamSpinEditors(String(param.id));
    }

    function _openPresetDialog(existingName: string, mode: string, returnFocus: Item): void {
        root._presetDialogMode = mode;
        root._presetFocusReturn = returnFocus;
        presetNameField.text = existingName;
        presetNamePopup.open();
    }

    function _commitPresetDialog(): void {
        if (!presetNamePopup.opened || !root.presetBridge)
            return;
        if (!root.presetBridge.canUsePresetName(presetNameField.text))
            return;
        const name = presetNameField.text;
        if (root._presetDialogMode === "rename") {
            root.presetBridge.renamePreset(root._editPresetId, name);
        } else if (root._presetDialogMode === "duplicate") {
            const copyId = root.presetBridge.duplicatePreset(root._editShaderId, root._editPresetId, name);
            if (copyId.length > 0 && root.bridge) {
                root.bridge.setShaderPreset(root.assignmentPath, copyId);
                root.refresh();
            }
        } else {
            const id = root.presetBridge.savePreset(root._editShaderId, name, root._presetSavePayload);
            if (id.length > 0 && root.bridge) {
                root.bridge.setShaderPreset(root.assignmentPath, id);
                root._dropPendingParams();
                root._writeNode(root._editShaderId, ({}));
                root.refresh();
            }
        }
        presetNamePopup.close();
    }

    on_EditParamsChanged: root._recomputeEffectiveParams()
    on_EditPresetIdChanged: {
        root._presetFailure = "";
        root._refreshPresets();
        root._recomputeEffectiveParams();
    }
    on_EditShaderIdChanged: {
        root._lockedParams = ({});
        root._presetFailure = "";
        root._refreshPresets();
        root._recomputeEffectiveParams();
    }

    implicitHeight: section.implicitHeight

    Component.onCompleted: {
        root._refreshEffects();
        root.refresh();
        root._recomputeEffectiveParams();
    }
    Component.onDestruction: {
        if (root._pendingParams !== null && root.bridge)
            root._writeNode(root._pendingShaderId, root._pendingParams);
    }

    Timer {
        id: paramWriteDebounce

        interval: 200
        onTriggered: {
            if (root._pendingParams === null)
                return;
            const params = root._pendingParams;
            const shaderId = root._pendingShaderId;
            root._pendingParams = null;
            root._pendingShaderId = "";
            root._writeNode(shaderId, params);
        }
    }

    Connections {
        target: root.bridge

        function onShaderProfileChanged(path, wholeTree) {
            if (wholeTree || path === root.assignmentPath || (path.length === 0 && !root._hasOverride))
                root.refresh();
        }
        function onShaderEffectsChanged() {
            root._refreshEffects();
            root._refreshParamDefs();
            root.refresh();
        }
    }

    Connections {
        target: root.presetBridge

        function onPresetsChanged(packId) {
            if (packId === root._editShaderId) {
                root._presetFailure = "";
                root._refreshPresets();
                root._recomputeEffectiveParams();
            }
        }
        function onPresetWriteFailed(reason) {
            root._presetFailure = reason;
        }
    }

    SettingSection {
        id: section

        width: parent.width
        text: root.cardLabel

        trailing: Style.Switch {
            id: overrideSwitch

            objectName: "overrideSwitch"
            visible: !root.isBaseline
            width: visible ? implicitWidth : 0
            Accessible.name: PlacementI18n.i18n("Override global default for %1", root.cardLabel)
            onToggled: {
                if (checked) {
                    root._editorLatch = true;
                } else {
                    root._editorLatch = false;
                    root._dropPendingParams();
                    if (root.bridge)
                        root.bridge.clearOverride(root.assignmentPath);
                }
            }

            Binding {
                target: overrideSwitch
                property: "checked"
                value: root._editing
                restoreMode: Binding.RestoreNone
            }
        }

        // Read-only summary when inheriting the global default.
        SettingGroup {
            width: parent.width
            visible: !root._editing

            SettingRow {
                objectName: "inheritingSummaryRow"
                text: PlacementI18n.i18n("Using global defaults")

                Text {
                    objectName: "inheritingCurrentShaderLabel"
                    text: PlacementI18n.i18n("Current: %1", root._shaderName(root._resolved.shaderId || ""))
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }
            }
        }

        // Active editor when baseline or per-layout override is engaged.
        SettingGroup {
            width: parent.width
            visible: root._editing

            SettingRow {
                objectName: "shaderPickerRow"
                text: PlacementI18n.i18nc("@label", "Shader")

                Style.ComboBox {
                    id: shaderCombo

                    objectName: "shaderPickerCombo"
                    width: 220
                    model: root._shaderOptions.map(o => o.label)
                    Accessible.name: root.isBaseline ? PlacementI18n.i18nc("@label:listbox", "Global default overlay shader") : PlacementI18n.i18nc("@label:listbox overlay shader for a named layout", "Overlay shader for %1", root.cardLabel)
                    onModelChanged: {
                        if (!popup.visible && count > 0)
                            currentIndex = root._shaderOptionIndex();
                    }
                    onActivated: idx => {
                        if (idx >= 0 && idx < root._shaderOptions.length) {
                            root._dropPendingParams();
                            root._writeNode(root._shaderOptions[idx].id, ({}));
                        }
                    }

                    Binding {
                        target: shaderCombo
                        property: "currentIndex"
                        value: root._shaderOptionIndex()
                        when: !shaderCombo.popup.visible
                        restoreMode: Binding.RestoreNone
                    }

                    Binding {
                        target: shaderCombo.popup
                        property: "width"
                        value: Math.max(shaderCombo.width, 280)
                        restoreMode: Binding.RestoreNone
                    }

                    Binding {
                        target: shaderCombo.popup
                        property: "x"
                        value: shaderCombo.width - shaderCombo.popup.width
                        restoreMode: Binding.RestoreNone
                    }

                    Binding {
                        target: shaderCombo.popup
                        property: "leftMargin"
                        value: Metrics.space8
                        restoreMode: Binding.RestoreNone
                    }

                    Binding {
                        target: shaderCombo.popup
                        property: "rightMargin"
                        value: Metrics.space8
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            // Missing shader warning row
            Item {
                width: parent.width
                visible: root._editShaderId.length > 0 && root._editShaderMissing
                height: visible ? missingShaderMsg.implicitHeight + Metrics.space16 : 0

                InlineMessage {
                    id: missingShaderMsg

                    objectName: "missingShaderMessage"
                    y: Metrics.space8
                    width: parent.width
                    kind: "warning"
                    text: PlacementI18n.i18nc("@item the assigned overlay shader pack is not installed", "Missing shader %1", root._editShaderId)
                }
            }

            // Parameters toolbar row (when shader has parameters)
            SettingRow {
                objectName: "shaderParamsToolbarRow"
                visible: root._editShaderId.length > 0 && !root._editShaderMissing && root._paramDefs.length > 0
                text: PlacementI18n.i18n("Parameters")

                Row {
                    spacing: Metrics.space6

                    IconButton {
                        objectName: "resetParamsButton"
                        iconName: "restart"
                        text: PlacementI18n.i18n("Reset parameters")
                        onClicked: {
                            root._clearParamSpinFocus("");
                            root._dropPendingParams();
                            if (root._editPresetId.length > 0)
                                root._writeNode(root._editShaderId, ({}));
                            else
                                root._writeNode(root._editShaderId, root._computeDefaults());
                            root._syncParamSpinEditors("");
                        }
                    }

                    IconButton {
                        objectName: "lockAllParamsButton"
                        iconName: root._hasAnyLocked ? "lock" : "unlock"
                        color: root._hasAnyLocked ? Theme.accent : Theme.muted
                        text: root._hasAnyLocked ? PlacementI18n.i18n("Unlock all parameters") : PlacementI18n.i18n("Lock all parameters")
                        onClicked: root._toggleAllLocks()
                    }

                    IconButton {
                        objectName: "randomizeParamsButton"
                        iconName: "sync"
                        text: PlacementI18n.i18n("Randomize parameters")
                        onClicked: {
                            root._clearParamSpinFocus("");
                            root._dropPendingParams();
                            root._writeNode(root._editShaderId, root._computeRandomized());
                            root._syncParamSpinEditors("");
                        }
                    }
                }
            }

            // Schema-driven parameter rows
            Repeater {
                id: paramsRepeater

                model: root._editShaderId.length > 0 && !root._editShaderMissing ? root._paramDefs : []

                ParamRow {
                    id: pRow

                    required property var modelData
                    required property int index

                    readonly property string _pType: pRow.modelData ? String(pRow.modelData.type || "") : ""
                    readonly property string _pId: pRow.modelData ? String(pRow.modelData.id || "") : ""
                    readonly property string _pName: pRow.modelData ? String(pRow.modelData.name || pRow.modelData.id || "") : ""
                    readonly property bool _isNumber: _pType === "float" || _pType === "number"
                    readonly property Item controlItem: paramControlLoader.item

                    objectName: "paramRow_" + pRow._pId
                    text: pRow._pName
                    lockable: pRow._pType !== "image"
                    modified: root._overriddenParams && root._overriddenParams[pRow._pId] === true
                    onLockToggled: root._toggleLock(pRow._pId)
                    onReset: root._resetSingleParam(pRow.modelData)

                    Binding {
                        target: pRow
                        property: "locked"
                        value: Boolean(root._lockedParams && root._lockedParams[pRow._pId] === true)
                        restoreMode: Binding.RestoreNone
                    }

                    Loader {
                        id: paramControlLoader

                        readonly property var paramData: pRow.modelData
                        readonly property string paramId: pRow._pId
                        readonly property string paramName: pRow._pName

                        sourceComponent: {
                            if (pRow._isNumber)
                                return floatParamComp;
                            if (pRow._pType === "int")
                                return intParamComp;
                            if (pRow._pType === "bool")
                                return boolParamComp;
                            if (pRow._pType === "enum")
                                return enumParamComp;
                            if (pRow._pType === "color")
                                return colorParamComp;
                            return null;
                        }
                    }
                }
            }

            // Preset row
            SettingRow {
                objectName: "presetRow"
                visible: root.presetBridge !== null && root._editShaderId.length > 0
                text: PlacementI18n.i18nc("@label:listbox", "Preset")

                Row {
                    spacing: Metrics.space6

                    Chip {
                        objectName: "presetModifiedChip"
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root._presetModified
                        text: PlacementI18n.i18nc("@info shader preset has local edits", "Modified")
                    }

                    Style.ComboBox {
                        id: presetCombo

                        objectName: "presetPickerCombo"
                        anchors.verticalCenter: parent.verticalCenter
                        width: 180
                        model: root._presetOptions.map(o => o.name)
                        Accessible.name: PlacementI18n.i18nc("@label:listbox preset picker for one pack", "Shader preset for %1", root._shaderName(root._editShaderId))
                        onModelChanged: {
                            if (!popup.visible && count > 0)
                                currentIndex = root._presetOptionIndex();
                        }
                        onActivated: idx => {
                            if (idx < 0 || idx >= root._presetOptions.length)
                                return;
                            const picked = root._presetOptions[idx].id;
                            if (picked !== root._editPresetId && root.bridge) {
                                root._clearParamSpinFocus("");
                                root._dropPendingParams();
                                root.bridge.setShaderPreset(root.assignmentPath, picked);
                                root.refresh();
                                root._syncParamSpinEditors("");
                            }
                        }

                        Binding {
                            target: presetCombo
                            property: "currentIndex"
                            value: root._presetOptionIndex()
                            when: !presetCombo.popup.visible
                            restoreMode: Binding.RestoreNone
                        }

                        Binding {
                            target: presetCombo.popup
                            property: "width"
                            value: Math.max(presetCombo.width, 240)
                            restoreMode: Binding.RestoreNone
                        }

                        Binding {
                            target: presetCombo.popup
                            property: "x"
                            value: presetCombo.width - presetCombo.popup.width
                            restoreMode: Binding.RestoreNone
                        }

                        Binding {
                            target: presetCombo.popup
                            property: "leftMargin"
                            value: Metrics.space8
                            restoreMode: Binding.RestoreNone
                        }

                        Binding {
                            target: presetCombo.popup
                            property: "rightMargin"
                            value: Metrics.space8
                            restoreMode: Binding.RestoreNone
                        }
                    }

                    IconButton {
                        objectName: "revertPresetButton"
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root._presetModified
                        iconName: "undo"
                        text: PlacementI18n.i18nc("@action:button", "Revert to preset")
                        onClicked: {
                            root._clearParamSpinFocus("");
                            root._dropPendingParams();
                            root._writeNode(root._editShaderId, ({}));
                            root._syncParamSpinEditors("");
                        }
                    }

                    IconButton {
                        id: duplicatePresetBtn

                        objectName: "duplicatePresetButton"
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root._presetReadOnly && !root._presetMissing
                        iconName: "copy"
                        text: PlacementI18n.i18nc("@action:button", "Duplicate into an editable preset")
                        onClicked: {
                            const i = root._presetIndexOfId(root._editPresetId);
                            const sourceName = i >= 0 ? root._presetRows[i].name : "";
                            const defaultName = sourceName.length > 0 ? PlacementI18n.i18nc("@info default name for a duplicated preset, %1 is the original", "%1 copy", sourceName) : "";
                            root._openPresetDialog(defaultName, "duplicate", duplicatePresetBtn);
                        }
                    }

                    IconButton {
                        objectName: "updatePresetButton"
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root._presetModified && !root._presetReadOnly && !root._presetMissing
                        iconName: "save"
                        text: PlacementI18n.i18nc("@action:button", "Update preset")
                        onClicked: {
                            if (root.presetBridge && root.presetBridge.updatePreset(root._editPresetId, root._presetSavePayload)) {
                                root._dropPendingParams();
                                root._writeNode(root._editShaderId, ({}));
                            }
                        }
                    }

                    IconButton {
                        id: savePresetBtn

                        objectName: "savePresetButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "plus"
                        text: PlacementI18n.i18nc("@action:button", "Save as new preset")
                        onClicked: root._openPresetDialog("", "saveAs", savePresetBtn)
                    }

                    IconButton {
                        id: renamePresetBtn

                        objectName: "renamePresetButton"
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root._hasPreset && !root._presetReadOnly && !root._presetMissing
                        iconName: "edit"
                        text: PlacementI18n.i18nc("@action:button", "Rename preset")
                        onClicked: {
                            const i = root._presetIndexOfId(root._editPresetId);
                            root._openPresetDialog(i >= 0 ? root._presetRows[i].name : "", "rename", renamePresetBtn);
                        }
                    }

                    IconButton {
                        objectName: "deletePresetButton"
                        anchors.verticalCenter: parent.verticalCenter
                        visible: root._hasPreset && !root._presetReadOnly && !root._presetMissing
                        iconName: "trash"
                        text: PlacementI18n.i18nc("@action:button", "Delete preset")
                        onClicked: {
                            if (root.presetBridge && root.presetBridge.deletePreset(root._editPresetId) && root.bridge) {
                                root._clearParamSpinFocus("");
                                root._dropPendingParams();
                                root.bridge.setShaderPreset(root.assignmentPath, "");
                                root.refresh();
                                root._syncParamSpinEditors("");
                            }
                        }
                    }
                }
            }

            // Preset write failure inline banner
            Item {
                width: parent.width
                visible: root._presetFailure !== ""
                height: visible ? presetFailureMsg.implicitHeight + Metrics.space16 : 0

                InlineMessage {
                    id: presetFailureMsg

                    objectName: "presetFailureMessage"
                    y: Metrics.space8
                    width: parent.width
                    kind: "error"
                    text: root._presetFailure
                    dismissable: true
                    onDismissed: root._presetFailure = ""
                }
            }
        }
    }

    // ── Parameter editor control delegates ───────────────────────────────
    Component {
        id: floatParamComp

        Style.Slider {
            id: paramFloatSlider

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""

            objectName: "paramSlider_" + paramId
            from: root._numberOr(paramData ? paramData.min : 0, 0)
            to: root._numberOr(paramData ? paramData.max : 1, 1)
            stepSize: root._numberOr(paramData ? paramData.step : 0.01, 0.01)
            decimals: 2
            Accessible.name: paramName
            onMoved: root._queueParamWrite(root._editShaderId, paramId, value)

            Binding {
                target: paramFloatSlider
                property: "value"
                value: {
                    const fb = root._numberOr(paramFloatSlider.paramData ? paramFloatSlider.paramData.default : 0.5, 0.5);
                    return root._numberOr(root._paramValue(paramFloatSlider.paramData), fb);
                }
                when: !paramFloatSlider.pressed
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: intParamComp

        Style.SpinBox {
            id: paramIntSpin

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""
            readonly property int minVal: Math.round(root._numberOr(paramData ? paramData.min : 0, 0))
            readonly property int maxVal: Math.round(root._numberOr(paramData ? paramData.max : 100, 100))

            objectName: "paramSpin_" + paramId
            width: 132
            from: minVal
            to: maxVal
            stepSize: Math.max(1, Math.round(root._numberOr(paramData ? paramData.step : 1, 1)))
            editable: true
            validator: null
            valueFromText: (text, locale) => root._parseIntSpin(text, locale, paramIntSpin.value, paramIntSpin.minVal, paramIntSpin.maxVal)
            Accessible.name: paramName
            onValueModified: {
                if (root._syncingSpinBoxes)
                    return;
                root._queueParamWrite(root._editShaderId, paramId, value);
            }

            Binding {
                target: paramIntSpin
                property: "value"
                value: {
                    const fb = Math.round(root._numberOr(paramIntSpin.paramData ? paramIntSpin.paramData.default : 0, 0));
                    return Math.round(root._numberOr(root._paramValue(paramIntSpin.paramData), fb));
                }
                when: !paramIntSpin.activeFocus
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: boolParamComp

        Style.Switch {
            id: paramBoolSwitch

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""

            objectName: "paramSwitch_" + paramId
            Accessible.name: paramName
            onToggled: root._queueParamWrite(root._editShaderId, paramId, checked)

            Binding {
                target: paramBoolSwitch
                property: "checked"
                value: Boolean(root._paramValue(paramBoolSwitch.paramData) ?? false)
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: enumParamComp

        Style.ComboBox {
            id: paramEnumCombo

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""
            readonly property var enumOpts: paramData && paramData.enumOptions ? paramData.enumOptions : []

            function _enumIndex(): int {
                const val = root._paramValue(paramEnumCombo.paramData);
                return enumOpts.indexOf(val);
            }

            objectName: "paramCombo_" + paramId
            width: 180
            model: enumOpts
            Accessible.name: paramName
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = _enumIndex();
            }
            onActivated: idx => {
                if (idx >= 0 && idx < enumOpts.length)
                    root._queueParamWrite(root._editShaderId, paramId, enumOpts[idx]);
            }

            Binding {
                target: paramEnumCombo
                property: "currentIndex"
                value: paramEnumCombo._enumIndex()
                when: !paramEnumCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "width"
                value: Math.max(paramEnumCombo.width, 220)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "x"
                value: paramEnumCombo.width - paramEnumCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: colorParamComp

        ColorButton {
            id: paramColorBtn

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""

            objectName: "paramColor_" + paramId
            text: paramName
            alpha: true
            onEdited: root._queueParamWrite(root._editShaderId, paramId, root._toHexArgb(color))

            Binding {
                target: paramColorBtn
                property: "color"
                value: String(root._paramValue(paramColorBtn.paramData) || Theme.accent)
                when: !paramColorBtn.open
                restoreMode: Binding.RestoreNone
            }
        }
    }

    // ── Preset name modal dialog ─────────────────────────────────────────
    T.Popup {
        id: presetNamePopup

        objectName: "presetNamePopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(400, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : 400);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(presetNameCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : presetNameCard.implicitHeight);
        }

        onOpened: {
            presetNameField.forceActiveFocus();
            presetNameField.selectAll();
        }
        onClosed: {
            const target = root._presetFocusReturn;
            if (target && target.visible && target.enabled)
                target.forceActiveFocus(Qt.OtherFocusReason);
        }
        onVisibleChanged: PlacementWindow.holdHistoryInput(root, presetNamePopup, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, presetNamePopup, false)

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: presetNameCard

            objectName: "presetNameCard"
            width: presetNamePopup.width
            title: {
                if (root._presetDialogMode === "rename")
                    return PlacementI18n.i18nc("@title:window", "Rename Preset");
                if (root._presetDialogMode === "duplicate")
                    return PlacementI18n.i18nc("@title:window", "Duplicate Preset");
                return PlacementI18n.i18nc("@title:window", "Save Preset");
            }
            text: PlacementI18n.i18nc("@info:placeholder", "Preset name")
            acceptText: PlacementI18n.i18nc("@action:button", "Save")
            rejectText: PlacementI18n.i18nc("@action:button", "Cancel")
            acceptEnabled: root.presetBridge !== null && root.presetBridge.canUsePresetName(presetNameField.text)
            onAccepted: root._commitPresetDialog()
            onRejected: presetNamePopup.close()

            Style.TextField {
                id: presetNameField

                objectName: "presetNameField"
                width: parent.width
                placeholderText: PlacementI18n.i18nc("@info:placeholder", "Preset name")
                Accessible.name: PlacementI18n.i18nc("@info:placeholder", "Preset name")
                Keys.onReturnPressed: event => {
                    if (event.isAutoRepeat) {
                        event.accepted = true;
                        return;
                    }
                    event.accepted = true;
                    root._commitPresetDialog();
                }
                Keys.onEnterPressed: event => {
                    if (event.isAutoRepeat) {
                        event.accepted = true;
                        return;
                    }
                    event.accepted = true;
                    root._commitPresetDialog();
                }
            }
        }
    }
}
