// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// One overlay shader assignment card: the global default (path "") or a
// per-layout override (path = layout UUID). Uses Phosphor.Design and
// Phosphor.Style with a reactive latch and debounced parameter writes. The
// parameter rows are PlacementShaderParamsEditor and the presets are PresetRow,
// the same as for each other pack.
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

    function _shaderOptionIndex(): int {
        for (let i = 0; i < root._shaderOptions.length; ++i) {
            if (root._shaderOptions[i].id === root._editShaderId)
                return i;
        }
        return 0;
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

    // Removes one own value, so the value of the preset applies again.
    function _clearParam(paramId: string): void {
        root._dropPendingParams();
        const next = Object.assign({}, root._ownParams || {});
        delete next[paramId];
        root._writeNode(root._editShaderId, next);
    }

    function _setPreset(presetId: string): void {
        if (!root.bridge)
            return;
        paramsEditor.clearSpinFocus();
        root._dropPendingParams();
        root.bridge.setShaderPreset(root.assignmentPath, presetId);
        root.refresh();
        paramsEditor.syncEditors();
    }

    function _replaceParams(params: var): void {
        root._dropPendingParams();
        root._writeNode(root._editShaderId, params);
    }

    on_EditParamsChanged: root._recomputeEffectiveParams()
    on_EditPresetIdChanged: root._recomputeEffectiveParams()
    on_EditShaderIdChanged: {
        paramsEditor.lockedParams = ({});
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
            if (packId === root._editShaderId)
                root._recomputeEffectiveParams();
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

            PlacementShaderParamsEditor {
                id: paramsEditor

                objectName: "shaderParamsEditor"
                // The first row of a group has no line above it. This row is not the first one of the card.
                topPadding: Metrics.lineWidth
                visible: root._editShaderId.length > 0 && !root._editShaderMissing && root._paramDefs.length > 0
                effectId: root._editShaderId
                parameters: root._paramDefs
                currentValues: root._effectiveParams
                overriddenParams: root._overriddenParams
                hasPreset: root._editPresetId.length > 0
                supportsSingleParamClear: true
                onValueChanged: (effectId, paramId, value) => root._queueParamWrite(effectId, paramId, value)
                onParamResetRequested: (effectId, paramId) => root._clearParam(paramId)
                onRandomizeRequested: rolled => root._replaceParams(rolled)
                // With a preset, the values below the own values are those of the preset and not the defaults.
                onResetRequested: defaults => root._replaceParams(root._editPresetId.length > 0 ? ({}) : defaults)
            }

            PresetRow {
                objectName: "shaderPresetRow"
                topPadding: Metrics.lineWidth
                packId: root._editShaderId
                packDisplayName: root._shaderName(root._editShaderId)
                presetBridge: root.presetBridge
                presetId: root._editPresetId
                currentValues: root._effectiveParams
                deltas: root._ownParams
                onPresetSelected: id => root._setPreset(id)
                onPresetDeleted: id => root._setPreset("")
                onRevertRequested: {
                    paramsEditor.clearSpinFocus();
                    root._replaceParams({});
                    paramsEditor.syncEditors();
                }
            }
        }
    }
}
