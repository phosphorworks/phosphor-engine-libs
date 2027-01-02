// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// The body every "configure one pack" surface shows: its parameters, live
// preview, pointer notices, and preset row. Arranges parameters and preview
// side by side when wide enough and stacks them cleanly when narrow.
Item {
    id: root

    // ── Preview ──────────────────────────────────────────────────────────
    property string previewKind: ""
    property QtObject previewController: null
    property bool previewActive: false
    property string previewCurve: ""
    property int previewDuration: 0
    readonly property bool _appActive: Qt.application.state === Qt.ApplicationActive

    // ── The pack ─────────────────────────────────────────────────────────
    required property string packId
    property string packDisplayName: packId
    // What the values are for, when a page has more than one editor. A screen reader says it with each control.
    property string subject: ""
    property var parameters: []
    property var currentValues: ({})
    property alias lockedParams: paramEditor.lockedParams

    // ── Editor affordances ───────────────────────────────────────────────
    property bool enableGroups: false
    property bool enableLocking: true
    property bool enableRandomize: true
    property bool enableReset: true
    property bool enableImage: false
    // The body continues a list of rows: a line is above each part, and no space.
    property bool asRows: false

    // ── Presets ──────────────────────────────────────────────────────────
    required property QtObject presetBridge
    property bool supportsPresets: true
    property bool supportsSingleParamClear: false
    required property var ownValues
    property var inheritedValues: ({})
    property string inheritedFrom: ""
    property string presetId: ""

    property var _effectiveValues: ({})
    property var _presetValues: ({})

    function _recomputeEffective(): void {
        const overlay = root.currentValues || {};
        if (!root.presetBridge || root.presetId.length === 0 || root.packId.length === 0) {
            root._presetValues = ({});
            root._effectiveValues = overlay;
            return;
        }
        root._presetValues = root.presetBridge.presetParams(root.packId, root.presetId) || ({});
        root._effectiveValues = root.presetBridge.effectiveParams(root.packId, root.presetId, overlay);
    }

    readonly property string _deltaKeySignature: {
        if (!root.presetId || root.presetId.length === 0)
            return "";
        return Object.keys(root.ownValues || {}).sort().join(",");
    }

    readonly property string _inheritedKeySignature: {
        if (!root.presetId || root.presetId.length === 0 || root.inheritedFrom.length === 0)
            return "";
        return Object.keys(root.inheritedValues || {}).sort().join(",");
    }

    readonly property var _overriddenParams: {
        const signature = root._deltaKeySignature;
        const inheritedSignature = root._inheritedKeySignature;
        const marks = {};
        if (inheritedSignature.length > 0) {
            const hint = PlacementI18n.i18nc("@info:whatsthis %1 is the name of an animation event", "Changed on %1, on top of the selected preset.", root.inheritedFrom);
            for (const key of inheritedSignature.split(","))
                marks[key] = hint;
        }
        if (signature.length > 0) {
            for (const key of signature.split(","))
                marks[key] = true;
        }
        return marks;
    }

    onCurrentValuesChanged: root._recomputeEffective()
    onPresetIdChanged: root._recomputeEffective()
    onPackIdChanged: root._recomputeEffective()
    onPresetBridgeChanged: root._recomputeEffective()
    Component.onCompleted: root._recomputeEffective()

    Connections {
        target: root.presetBridge

        function onPresetsChanged(packId) {
            if (packId === root.packId)
                root._recomputeEffective();
        }
    }

    signal valueChanged(string effectId, string paramId, var value)
    signal paramResetRequested(string effectId, string paramId)
    signal randomizeRequested(var rolled)
    signal resetRequested(var defaults)
    signal presetSelected(string presetId)
    signal presetRevertRequested
    signal inheritedRevertRequested
    signal presetDeleted(string presetId)

    readonly property real _previewWidth: Math.max(Metrics.lineBody * 24, PreviewCanvas.size.width + Metrics.space16)
    readonly property real _gap: root.asRows ? 0 : Metrics.space8
    readonly property bool _hasParams: (root.parameters || []).length > 0
    readonly property bool _hasPreview: root.previewKind.length > 0 && root.previewController !== null && root.packId.length > 0
    readonly property bool _twoColumn: root._hasParams && root._hasPreview && root.width >= root._previewWidth * 2

    readonly property real _paramsHeight: paramEditor.visible ? paramEditor.implicitHeight : 0
    readonly property real _previewHeight: previewCol.visible ? previewCol.implicitHeight : 0
    readonly property real _presetHeight: presetRow.visible ? presetRow.implicitHeight : 0

    implicitWidth: Metrics.pageWidth
    implicitHeight: {
        if (root._twoColumn) {
            const leftH = root._paramsHeight + (root._paramsHeight > 0 && root._presetHeight > 0 ? root._gap : 0) + root._presetHeight;
            return Math.max(leftH, root._previewHeight);
        }
        let h = 0;
        if (root._paramsHeight > 0)
            h += root._paramsHeight;
        if (root._previewHeight > 0)
            h += (h > 0 ? root._gap : 0) + root._previewHeight;
        if (root._presetHeight > 0)
            h += (h > 0 ? root._gap : 0) + root._presetHeight;
        return h;
    }

    component PartLine: Rectangle {
        width: root.width
        height: Metrics.lineWidth
        color: Theme.line
    }

    PartLine {
        visible: root.asRows && paramEditor.visible
    }

    PartLine {
        y: presetRow.y
        visible: root.asRows && presetRow.visible
    }

    PlacementShaderParamsEditor {
        id: paramEditor

        x: 0
        y: 0
        width: root._twoColumn ? Math.max(0, root.width - root._previewWidth - Metrics.space16) : root.width
        visible: root._hasParams
        compact: true
        parameters: root.parameters
        currentValues: root._effectiveValues
        overriddenParams: root._overriddenParams
        resetValues: root._presetValues
        hasPreset: root.presetId.length > 0
        supportsSingleParamClear: root.supportsSingleParamClear
        effectId: root.packId
        subject: root.subject
        enableGroups: root.enableGroups
        enableLocking: root.enableLocking
        enableRandomize: root.enableRandomize
        enableReset: root.enableReset
        enableImage: root.enableImage
        onValueChanged: (effectId, paramId, value) => root.valueChanged(effectId, paramId, value)
        onParamResetRequested: (effectId, paramId) => root.paramResetRequested(effectId, paramId)
        onRandomizeRequested: rolled => root.randomizeRequested(rolled)
        onResetRequested: defaults => root.resetRequested(defaults)
    }

    Column {
        id: previewCol

        visible: root._hasPreview
        width: root._twoColumn ? root._previewWidth : Math.min(root.width, root._previewWidth)
        x: root._twoColumn ? (paramEditor.width + Metrics.space16) : Math.max(0, Math.round((root.width - width) / 2))
        y: root._twoColumn ? 0 : (root._paramsHeight > 0 ? root._paramsHeight + root._gap : 0)
        spacing: Metrics.space6

        PackPreview {
            width: parent.width
            previewKind: root.previewKind
            previewController: root.previewController
            packId: root.packId
            params: root._effectiveValues
            curve: root.previewCurve
            duration: root.previewDuration
            active: root._hasPreview && root.previewActive
            animating: root._appActive
        }

        PointerPackNotices {
            width: parent.width
            previewController: root.previewKind === "pointer" ? root.previewController : null
            packId: root.packId
        }
    }

    PresetRow {
        id: presetRow

        x: 0
        y: {
            if (root._twoColumn)
                return root._paramsHeight > 0 ? root._paramsHeight + root._gap : 0;
            let top = 0;
            if (root._paramsHeight > 0)
                top += root._paramsHeight + root._gap;
            if (root._previewHeight > 0)
                top += root._previewHeight + root._gap;
            return top;
        }
        width: root._twoColumn ? paramEditor.width : root.width
        packId: root.packId
        packDisplayName: root.packDisplayName
        subject: root.subject
        presetBridge: root.presetBridge
        supportsPresets: root.supportsPresets
        presetId: root.presetId
        currentValues: root._effectiveValues
        deltas: root.ownValues
        inheritedDeltas: root.inheritedValues
        inheritedFrom: root.inheritedFrom
        onPresetSelected: id => {
            paramEditor.clearSpinFocus();
            root.presetSelected(id);
            paramEditor.syncEditors();
        }
        onPresetDeleted: id => {
            paramEditor.clearSpinFocus();
            root.presetDeleted(id);
            paramEditor.syncEditors();
        }
        onRevertRequested: {
            paramEditor.clearSpinFocus();
            root.presetRevertRequested();
            paramEditor.syncEditors();
        }
        onInheritedRevertRequested: {
            paramEditor.clearSpinFocus();
            root.inheritedRevertRequested();
            paramEditor.syncEditors();
        }
    }
}
