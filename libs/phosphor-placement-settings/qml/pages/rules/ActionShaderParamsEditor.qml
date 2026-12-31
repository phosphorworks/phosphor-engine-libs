// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

/**
 * @brief The shader-uniform editor shared by both shader-override rule actions.
 *
 * Bound to `row._activeShaderParamSchema`, which selects the matching registry's
 * schema per action type (OverrideAnimationShader or OverrideOverlayShader). The
 * action stores a nested `params` object and changing any value rewrites the whole
 * object. Merges the selected preset beneath the rule's own deltas via
 * `row._shaderPresetBridge.effectiveParams(...)`.
 */
PlacementShaderParamsEditor {
    id: paramEditor

    /// The ActionRow this editor belongs to.
    required property ActionRow row

    /// What the pack actually renders with: the named preset's values with
    /// this rule's own edits laid over the top.
    property var _effectiveValues: ({})

    function _recomputeEffective(): void {
        const deltas = row.action.params || row._emptyShaderParams;
        const packId = row.action.effectId || "";
        if (!row._shaderPresetBridge || row._shaderPresetId.length === 0 || packId.length === 0) {
            paramEditor._effectiveValues = deltas;
            return;
        }
        paramEditor._effectiveValues = row._shaderPresetBridge.effectiveParams(packId, row._shaderPresetId, deltas);
    }

    readonly property string _deltaKeySignature: {
        if (row._shaderPresetId.length === 0)
            return "";
        return Object.keys(row.action.params || row._emptyShaderParams).sort().join(",");
    }

    readonly property var _overriddenParams: {
        const signature = paramEditor._deltaKeySignature;
        if (signature.length === 0)
            return ({});
        const marks = {};
        for (const key of signature.split(","))
            marks[key] = true;
        return marks;
    }

    objectName: "actionShaderParamsEditor"
    parameters: row._activeShaderParamSchema
    currentValues: paramEditor._effectiveValues
    overriddenParams: paramEditor._overriddenParams
    effectId: row.action.effectId || ""
    hasPreset: row._shaderPresetId.length > 0
    supportsSingleParamClear: true
    enableLocking: true
    enableRandomize: true
    enableReset: true
    enableImage: false
    compact: true

    Component.onCompleted: paramEditor._recomputeEffective()
    onParametersChanged: paramEditor._recomputeEffective()

    Connections {
        target: row
        function onActionChanged() {
            paramEditor._recomputeEffective();
        }
    }

    Connections {
        target: row._shaderPresetBridge
        function onPresetsChanged(packId) {
            if (packId === (row.action.effectId || ""))
                paramEditor._recomputeEffective();
        }
    }

    onValueChanged: (effectId, paramId, value) => {
        const next = ({});
        const existing = row.action.params || ({});
        for (const k in existing)
            next[k] = existing[k];
        next[paramId] = value;
        row.actionEdited(row._withParam("params", next));
    }

    onParamResetRequested: (effectId, paramId) => {
        const next = ({});
        const existing = row.action.params || ({});
        for (const k in existing) {
            if (k !== paramId)
                next[k] = existing[k];
        }
        row.actionEdited(row._withParam("params", next));
    }

    onRandomizeRequested: rolled => {
        row.actionEdited(row._withParam("params", rolled));
    }

    onResetRequested: defaults => {
        if (row._shaderPresetId.length > 0) {
            row.actionEdited(row._withParam("params", ({})));
            return;
        }
        row.actionEdited(row._withParam("params", defaults));
    }
}
