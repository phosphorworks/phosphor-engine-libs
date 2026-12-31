// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief One editable action row inside ActionListEditor.
 *
 * An action is a `{ type, ...params }` JSON object. The row exposes a type
 * picker and one editor per parameter, both driven entirely by the
 * `actionTypeOptions` metadata from `RuleController.actionTypes()`.
 * Two-way: edits emit `actionEdited(updatedAction)`; the parent owns the list.
 *
 * For `overrideAnimationShader` and `overrideOverlayShader`, an
 * `ActionShaderParamsEditor` surfaces below the row when an effect is selected
 * so shader uniforms can be edited in place.
 */
ColumnLayout {
    id: root

    /// The action JSON object being edited, as `{ type, ...params }`.
    required property var action
    /// The RuleController. Exposes `defaultPayloadFor(typeWire)`.
    required property var controller
    /// Registered action types from `RuleController.actionTypes()`.
    required property var actionTypeOptions
    /// The page controller / editor settings surface.
    required property var appSettings
    /// True when the current match references only context fields.
    required property bool matchIsContextOnly

    readonly property bool _currentTypeIncompatible: {
        if (root._typeEntry === undefined)
            return false;

        return root._typeEntry.domain === "context" && !root.matchIsContextOnly;
    }
    readonly property var _typeEntry: root._entryForType(root.action.type)
    readonly property var _params: root._typeEntry !== undefined ? root._typeEntry.params : []
    readonly property string _paramHint: {
        const parts = [];
        for (let i = 0; i < root._params.length; ++i) {
            const h = root._params[i].hint;
            if (h !== undefined && h.length > 0)
                parts.push(h);
        }
        return parts.join("\n");
    }

    readonly property string _animationShaderEffectId: (root.action.type === "overrideAnimationShader" && root.action.effectId) ? root.action.effectId : ""
    readonly property string _overlayShaderEffectId: (root.action.type === "overrideOverlayShader" && root.action.effectId) ? root.action.effectId : ""
    readonly property var _shaderParamSchema: {
        const effectId = root._animationShaderEffectId;
        if (effectId.length === 0)
            return [];

        const animationsController = root.appSettings ? root.appSettings.animationsController : null;
        return animationsController ? animationsController.shaderParameters(effectId) : [];
    }
    readonly property var _overlayShaderParamSchema: {
        const effectId = root._overlayShaderEffectId;
        if (effectId.length === 0)
            return [];

        const overlayShadersController = root.appSettings ? root.appSettings.overlaysPage : null;
        if (!overlayShadersController)
            return [];

        return overlayShadersController.shaderParameters(effectId);
    }
    readonly property string _shaderActionType: (root.action.type === "overrideAnimationShader" || root.action.type === "overrideOverlayShader") ? root.action.type : ""
    readonly property string _shaderPresetPackKey: "effectId"
    readonly property QtObject _shaderPresetBridge: {
        if (!root.appSettings || root._shaderActionType.length === 0)
            return null;
        return root._shaderActionType === "overrideOverlayShader" ? root.appSettings.overlayPresets : root.appSettings.animationPresets;
    }
    readonly property string _shaderPresetId: root.action.presetId || ""

    readonly property var _sortedTypeItems: {
        const list = (root.actionTypeOptions || []).filter(o => o && o.value);
        const out = list.map(o => {
            const incompatible = o.domain === "context" && !root.matchIsContextOnly;
            return {
                "id": String(o.value),
                "name": String(o.label || o.value),
                "category": String(o.category || ""),
                "categoryOrder": (o.categoryOrder !== undefined && o.categoryOrder !== null && isFinite(Number(o.categoryOrder))) ? Number(o.categoryOrder) : Infinity,
                "dimmed": incompatible,
                "dimReason": incompatible ? PlacementI18n.i18n("This action runs during context resolution and cannot match window properties. Remove the window conditions from the rule's match, or pick a different action.") : ""
            };
        });
        out.sort((a, b) => {
            if (a.categoryOrder !== b.categoryOrder)
                return a.categoryOrder - b.categoryOrder;
            if (a.category !== b.category)
                return a.category.localeCompare(b.category);
            return a.name.localeCompare(b.name);
        });
        return out;
    }

    Component {
        id: shaderPresetEditorComponent

        ActionPresetEditor {
            row: root
            modelData: parent.modelData
        }
    }

    readonly property var _activeShaderParamSchema: {
        if (root._shaderActionType === "overrideAnimationShader")
            return root._shaderParamSchema;
        if (root._shaderActionType === "overrideOverlayShader")
            return root._overlayShaderParamSchema;
        return [];
    }
    readonly property string _algorithmParamAlgoId: (root.action.type === "setAlgorithmParam" && root.action.algorithm) ? root.action.algorithm : ""
    readonly property var _activeAlgorithmParamSchema: {
        if (root._algorithmParamAlgoId.length > 0 && root.appSettings && root.appSettings.algorithmTuning)
            return root.appSettings.algorithmTuning.customParamsForAlgorithm(root._algorithmParamAlgoId);
        return [];
    }
    readonly property var _adaptedAlgorithmParamSchema: {
        const schema = root._activeAlgorithmParamSchema || [];
        const out = [];
        for (let i = 0; i < schema.length; ++i) {
            const p = schema[i];
            if (!p || p.name === undefined)
                continue;

            out.push({
                "id": p.name,
                "name": (p.description && p.description.length > 0) ? p.description : p.name,
                "type": p.type,
                "default": p.defaultValue,
                "min": p.minValue,
                "max": p.maxValue,
                "enumOptions": p.enumOptions
            });
        }
        return out;
    }
    readonly property var _algorithmParamValues: {
        const vals = {};
        const schema = root._activeAlgorithmParamSchema || [];
        const overrides = (root.action && root.action.params) ? root.action.params : {};
        for (let i = 0; i < schema.length; ++i) {
            const p = schema[i];
            if (!p || p.name === undefined)
                continue;

            vals[p.name] = overrides[p.name] !== undefined ? overrides[p.name] : (p.value !== undefined ? p.value : p.defaultValue);
        }
        return vals;
    }

    function _writeAlgorithmParam(name: string, value: var): void {
        const next = {};
        if (root.action.params)
            for (const k in root.action.params)
                next[k] = root.action.params[k];
        next[name] = value;
        root.actionEdited(root._withParam("params", next));
    }

    readonly property var _emptyShaderParams: ({})
    readonly property string _decorationChainKey: "chain"
    readonly property string _decorationParamsKey: "params"
    readonly property string _decorationPresetsKey: "presetIds"
    readonly property string _zoneOrdinalsKey: "zones"
    readonly property string _zoneNamesKey: "zoneNames"

    property ActionParamEditors paramEditors: ActionParamEditors {
        row: root
    }

    signal actionEdited(var updatedAction)
    signal removeRequested

    function _withParam(key: string, value: var): var {
        const next = {};
        for (const k in root.action)
            next[k] = root.action[k];
        next[key] = value;
        return next;
    }

    function _payloadForType(newType: string): var {
        const payload = root.controller ? root.controller.defaultPayloadFor(newType) : ({
                "type": newType
            });
        const newEntry = root._entryForType(newType);
        const newParams = newEntry ? (newEntry.params || []) : [];
        const oldParams = root._params || [];
        const oldKindByKey = ({});
        for (let i = 0; i < oldParams.length; ++i)
            oldKindByKey[oldParams[i].key] = oldParams[i].kind;
        for (let j = 0; j < newParams.length; ++j) {
            const newParam = newParams[j];
            if (oldKindByKey[newParam.key] !== newParam.kind || root.action[newParam.key] === undefined)
                continue;
            if (newParam.kind === "color" && newParam.acceptsAccent !== true && root.action[newParam.key] === "accent")
                continue;
            payload[newParam.key] = root.action[newParam.key];
        }
        return payload;
    }

    function _entryForType(type: var): var {
        if (!root.actionTypeOptions)
            return undefined;
        for (let i = 0; i < root.actionTypeOptions.length; ++i) {
            if (root.actionTypeOptions[i].value === type)
                return root.actionTypeOptions[i];
        }
        return undefined;
    }

    function _typeItemIndex(type: var): int {
        const target = String(type ?? "");
        if (target.length === 0)
            return -1;
        const items = root._sortedTypeItems;
        for (let i = 0; i < items.length; ++i) {
            if (items[i].id === target)
                return i;
        }
        return -1;
    }

    function clearEditorFocus(): void {
        for (let i = 0; i < paramRepeater.count; ++i) {
            const loader = paramRepeater.itemAt(i);
            if (loader && loader.item && typeof loader.item.clearSpinFocus === "function")
                loader.item.clearSpinFocus();
        }
        if (shaderParamsLoader.item && typeof shaderParamsLoader.item.clearSpinFocus === "function")
            shaderParamsLoader.item.clearSpinFocus();
        if (algorithmParamsLoader.item && typeof algorithmParamsLoader.item.clearSpinFocus === "function")
            algorithmParamsLoader.item.clearSpinFocus();
    }

    spacing: Metrics.space8

    Connections {
        function onActionEdited(updated) {
            if ((root.action.type === "overrideAnimationShader" || root.action.type === "overrideOverlayShader") && updated && updated.effectId !== root.action.effectId && shaderParamsLoader.item)
                shaderParamsLoader.item.lockedParams = ({});
        }

        target: root
    }

    // ── Top: action-type picker + per-param editors + delete ─────────────
    RowLayout {
        Layout.fillWidth: true
        spacing: Metrics.space8

        Icon {
            name: "arrowRight"
            size: Metrics.iconSmall
            color: Theme.muted
            Layout.alignment: Qt.AlignVCenter
        }

        Style.ComboBox {
            id: typeCombo

            readonly property int _selectedIdx: root._typeItemIndex(root.action.type)

            objectName: "actionTypeCombo"
            // Shorter in a narrow window, so that the row stays in the card.
            Layout.fillWidth: true
            Layout.minimumWidth: 96
            Layout.preferredWidth: 224
            Layout.maximumWidth: 224
            model: root._sortedTypeItems
            displayText: {
                if (_selectedIdx >= 0 && _selectedIdx < root._sortedTypeItems.length)
                    return root._sortedTypeItems[_selectedIdx].name;
                const raw = String(root.action.type ?? "");
                if (raw.length > 0)
                    return PlacementI18n.i18nc("@info item missing", "(missing: %1)", raw);
                return PlacementI18n.i18n("Choose…");
            }
            Accessible.name: displayText
            Accessible.description: PlacementI18n.i18n("Action type")
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = root._typeItemIndex(root.action.type);
            }
            onActivated: index => {
                if (index < 0 || index >= root._sortedTypeItems.length)
                    return;
                const value = root._sortedTypeItems[index].id;
                if (value === root.action.type)
                    return;
                root.clearEditorFocus();
                root.actionEdited(root._payloadForType(value));
            }

            Binding {
                target: typeCombo
                property: "currentIndex"
                value: root._typeItemIndex(root.action.type)
                when: !typeCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: typeCombo.popup
                property: "width"
                value: {
                    const winW = typeCombo.Window.window ? typeCombo.Window.window.width : 0;
                    const preferred = Math.max(typeCombo.width, 360);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: typeCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: typeCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            contentItem: Text {
                text: typeCombo.displayText
                textFormat: Text.PlainText
                font: typeCombo.font
                color: (typeCombo._selectedIdx < 0 && !root.action.type) ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                id: typeDel

                required property var modelData
                required property int index

                readonly property bool _dimmed: modelData.dimmed === true
                readonly property string _reason: String(modelData.dimReason || "")

                width: ListView.view ? ListView.view.width : typeCombo.popup.width
                text: modelData.category ? (modelData.category + " / " + modelData.name) : modelData.name
                opacity: _dimmed ? Theme.disabled : 1
                highlighted: typeCombo.highlightedIndex === index
                Accessible.description: _reason

                Style.ToolTip {
                    visible: typeCombo.popup.visible && typeDel.visible && typeDel._dimmed && typeDel.hovered && typeDel._reason !== ""
                    text: typeDel._reason
                    delay: 500
                }

                contentItem: RowLayout {
                    spacing: Metrics.space6

                    Icon {
                        visible: typeDel._dimmed
                        name: "warning"
                        size: Metrics.iconSmall
                        color: Theme.warning
                        Layout.alignment: Qt.AlignVCenter
                    }

                    Text {
                        Layout.fillWidth: true
                        text: typeDel.text
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        font: typeCombo.font
                        color: Theme.text
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }

        // Info icon: per-action hover help.
        Item {
            id: actionInfoIcon

            readonly property string _actionDesc: root._typeEntry !== undefined ? (root._typeEntry.description || "") : ""

            visible: _actionDesc !== ""
            implicitWidth: Metrics.iconSmall
            implicitHeight: Metrics.iconSmall
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredWidth: Metrics.iconSmall
            Layout.preferredHeight: Metrics.iconSmall
            Accessible.role: Accessible.StaticText
            Accessible.name: _actionDesc

            Icon {
                anchors.centerIn: parent
                name: "info"
                size: Metrics.iconSmall
                color: Theme.accent
            }

            HoverHandler {
                id: actionInfoHover
            }

            Style.ToolTip {
                text: actionInfoIcon._actionDesc
                visible: actionInfoIcon.visible && actionInfoHover.hovered && actionInfoIcon._actionDesc !== ""
                delay: 500
            }
        }

        // Per-row incompatibility warning chip.
        Item {
            id: incompatibleChip

            objectName: "actionIncompatibleChip"
            visible: root._currentTypeIncompatible
            implicitWidth: Metrics.iconSmall
            implicitHeight: Metrics.iconSmall
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredWidth: Metrics.iconSmall
            Layout.preferredHeight: Metrics.iconSmall
            activeFocusOnTab: true
            Accessible.role: Accessible.AlertMessage
            Accessible.name: PlacementI18n.i18n("Action incompatible with the rule's match")
            Accessible.description: incompatibleTip.text

            FocusRing {
                target: incompatibleChip
                around: Metrics.radiusInner
                visible: incompatibleChip.activeFocus
            }

            Icon {
                anchors.centerIn: parent
                name: "warning"
                size: Metrics.iconSmall
                color: Theme.warning
            }

            HoverHandler {
                id: incompatibleHover
            }

            Style.ToolTip {
                id: incompatibleTip

                objectName: "actionIncompatibleTip"
                visible: incompatibleChip.visible && (incompatibleHover.hovered || incompatibleChip.activeFocus)
                delay: 500
                text: PlacementI18n.i18n("This action runs during context resolution, but the rule's match references window properties, so the action would never fire as written.")
            }
        }

        StockAnimationConflictChip {
            action: root.action
            animationsController: root.appSettings ? root.appSettings.animationsController : null
        }

        InertAnimationEventChip {
            action: root.action
            animationsController: root.appSettings ? root.appSettings.animationsController : null
        }

        Repeater {
            id: paramRepeater

            model: root._params

            delegate: Loader {
                required property var modelData

                Layout.fillWidth: sourceComponent !== null
                Layout.preferredWidth: sourceComponent !== null ? -1 : 0
                Layout.alignment: Qt.AlignVCenter
                sourceComponent: {
                    if (modelData.kind === "enum")
                        return paramEditors._enumParamEditor;

                    if (modelData.kind === "number" || modelData.kind === "percent")
                        return paramEditors._numberParamEditor;

                    if (modelData.kind === "snappingLayout")
                        return paramEditors._snappingLayoutEditor;

                    if (modelData.kind === "scrollingTemplate")
                        return paramEditors._scrollingTemplateEditor;

                    if (modelData.kind === "tilingAlgorithm")
                        return paramEditors._tilingAlgorithmEditor;

                    if (modelData.kind === "animationEvent")
                        return paramEditors._animationEventEditor;

                    if (modelData.kind === "shaderEffect")
                        return paramEditors._shaderEffectEditor;

                    if (modelData.kind === "decorationChain")
                        return paramEditors._decorationChainEditor;

                    if (modelData.kind === "overlayLayout")
                        return paramEditors._overlayLayoutEditor;

                    if (modelData.kind === "overlayShader")
                        return paramEditors._overlayShaderEditor;

                    if (modelData.kind === "shaderPreset")
                        return root._shaderActionType.length > 0 ? shaderPresetEditorComponent : null;

                    if (modelData.kind === "curveEditor")
                        return paramEditors._curveEditorEditor;

                    if (modelData.kind === "bool")
                        return paramEditors._boolParamEditor;

                    if (modelData.kind === "color")
                        return paramEditors._colorParamEditor;

                    if (modelData.kind === "zoneOrdinals")
                        return paramEditors._zoneOrdinalsEditor;

                    // On a line of its own below the row.
                    if (modelData.kind === "zoneNames")
                        return null;

                    if (modelData.kind === "screenId")
                        return paramEditors.pickers._screenIdEditor;

                    if (modelData.kind === "virtualDesktop")
                        return paramEditors.pickers._virtualDesktopEditor;

                    if (modelData.kind === "workspaceName")
                        return paramEditors.pickers._workspaceNameEditor;

                    return paramEditors._stringParamEditor;
                }
            }
        }

        IconButton {
            id: removeActionButton

            objectName: "removeActionButton"
            iconName: "trash"
            text: PlacementI18n.i18n("Remove this action")
            Layout.alignment: Qt.AlignVCenter
            onClicked: {
                root.clearEditorFocus();
                root.removeRequested();
            }

            Style.ToolTip {
                text: PlacementI18n.i18n("Remove action")
                visible: removeActionButton.visible && (removeActionButton.hovered || removeActionButton.activeFocus)
                delay: 500
            }
        }
    }

    // ── Zone names. A name is long, and the row has the zone numbers too ─────
    Loader {
        readonly property var modelData: root._params.find(param => param.kind === "zoneNames") ?? null

        Layout.fillWidth: true
        Layout.leftMargin: Metrics.iconSmall + Metrics.space8
        active: modelData !== null
        visible: active
        sourceComponent: paramEditors._zoneNamesEditor
    }

    // ── Input-format hint for the current params ─────────────────────────────
    Text {
        Layout.fillWidth: true
        Layout.leftMargin: Metrics.iconSmall + Metrics.space8
        visible: root._paramHint.length > 0
        text: root._paramHint
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textCaption
        font.weight: Metrics.weightBody
        color: Theme.muted
        wrapMode: Text.WordWrap
        textFormat: Text.PlainText
        Accessible.ignored: true
    }

    // ── Bottom: shader-parameter editor for the shader-override actions ──────
    Loader {
        id: shaderParamsLoader

        Layout.fillWidth: true
        Layout.leftMargin: Metrics.iconSmall + Metrics.space8
        active: root._activeShaderParamSchema.length > 0
        visible: active
        sourceComponent: paramEditors._shaderParamsEditor
    }

    // ── Bottom: decoration-chain rows for OverrideDecorationChain ────────────
    Loader {
        id: decorationChainLoader

        Layout.fillWidth: true
        Layout.leftMargin: Metrics.iconSmall + Metrics.space8
        active: root.action.type === "overrideDecorationChain"
        visible: active
        sourceComponent: paramEditors._decorationChainListEditor
    }

    // ── Bottom: custom-parameter editor for SetAlgorithmParam ────────────────
    Loader {
        id: algorithmParamsLoader

        Layout.fillWidth: true
        Layout.leftMargin: Metrics.iconSmall + Metrics.space8
        active: root._activeAlgorithmParamSchema.length > 0
        visible: active
        sourceComponent: paramEditors._algorithmParamsEditor
    }
}
