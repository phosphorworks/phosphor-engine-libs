// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Ordered editor for a chain of shader packs, shared by decoration surface
// cards, pointer chains, and rule actions. Pure props-and-signals: owns no
// persistence and keeps row delegates alive across parameter writes via an
// in-place synced ListModel.
Column {
    id: root

    required property var availableShaders
    required property var chain
    property var packParameters: ({})
    property var disabledPacks: []
    property bool showLayerToggles: true
    property bool showAddRow: true
    property string previewKind: ""
    property QtObject previewController: null

    property string emptyChainText: PlacementI18n.i18n("No decoration packs.")
    property string emptyChainAddHintText: PlacementI18n.i18n("No decoration packs. Add one below.")
    property string emptyChainNoAddRowText: PlacementI18n.i18n("No decoration packs. Matched windows render undecorated.")
    property string addRowTitle: PlacementI18n.i18n("Add decoration pack")
    property string addRowDescription: PlacementI18n.i18n("Stack another pack onto this surface's chain")
    property string noPacksInstalledText: PlacementI18n.i18n("No decoration packs are installed")
    property string addComboAccessibleDescription: PlacementI18n.i18n("Add a decoration pack to this surface's chain")

    required property QtObject presetBridge
    property bool supportsPresets: true
    property bool supportsSingleParamClear: false
    property var packPresetIds: ({})
    required property var packOwnParameters

    readonly property bool _previewEnabled: previewKind.length > 0 && previewController !== null
    readonly property var _emptyParams: ({})
    readonly property bool _anyPackAvailable: Boolean(availableShaders && availableShaders.length > 0)

    signal chainChangeRequested(var newChain)
    signal paramChangeRequested(string packId, string paramId, var value)
    signal paramResetRequested(string packId, string paramId)
    signal presetChangeRequested(string packId, string presetId)
    signal presetRevertRequested(string packId)
    signal paramsRandomizeRequested(string packId, var rolled)
    signal paramsResetRequested(string packId, var defaults)
    signal layerEnabledChangeRequested(string packId, bool enabled)

    function _isLayerEnabled(packId: string): bool {
        const d = root.disabledPacks || [];
        return d.indexOf(packId) === -1;
    }

    function _effectFor(packId: string): var {
        if (!root.availableShaders)
            return null;
        for (let i = 0; i < root.availableShaders.length; ++i) {
            if (root.availableShaders[i] && root.availableShaders[i].id === packId)
                return root.availableShaders[i];
        }
        return null;
    }

    function _displayName(packId: string): string {
        const e = root._effectFor(packId);
        if (e && e.name)
            return e.name;
        return PlacementI18n.i18nc("@info item missing", "(missing: %1)", packId);
    }

    function _addableEffects(): var {
        const out = [];
        if (!root.availableShaders)
            return out;
        const inChain = {};
        const c = root.chain || [];
        for (let i = 0; i < c.length; ++i)
            inChain[c[i]] = true;
        for (let j = 0; j < root.availableShaders.length; ++j) {
            const e = root.availableShaders[j];
            if (e && e.id && !inChain[e.id])
                out.push(e);
        }
        out.sort((a, b) => {
            const catA = String(a && a.category ? a.category : "");
            const catB = String(b && b.category ? b.category : "");
            if (catA !== catB)
                return catA.localeCompare(catB);
            const nameA = String(a && a.name ? a.name : "");
            const nameB = String(b && b.name ? b.name : "");
            return nameA.localeCompare(nameB);
        });
        return out;
    }

    function _withAppended(packId: string): var {
        const next = (root.chain || []).slice();
        next.push(packId);
        return next;
    }

    function _withRemoved(index: int): var {
        const next = (root.chain || []).slice();
        if (index >= 0 && index < next.length)
            next.splice(index, 1);
        return next;
    }

    function _syncChainModel(): void {
        const next = root.chain || [];
        if (chainModel.count === next.length) {
            let same = true;
            for (let i = 0; i < next.length; ++i) {
                if (chainModel.get(i).packId !== String(next[i])) {
                    same = false;
                    break;
                }
            }
            if (same)
                return;
        }

        const wanted = {};
        for (let i = 0; i < next.length; ++i)
            wanted[String(next[i])] = true;

        for (let i = chainModel.count - 1; i >= 0; --i) {
            if (!wanted[chainModel.get(i).packId])
                chainModel.remove(i, 1);
        }

        for (let i = 0; i < next.length; ++i) {
            const id = String(next[i]);
            let found = -1;
            for (let j = i; j < chainModel.count; ++j) {
                if (chainModel.get(j).packId === id) {
                    found = j;
                    break;
                }
            }
            if (found === i)
                continue;
            if (found > i)
                chainModel.move(found, i, 1);
            else
                chainModel.insert(i, {
                    "packId": id
                });
        }

        while (chainModel.count > next.length)
            chainModel.remove(chainModel.count - 1, 1);
    }

    onChainChanged: root._syncChainModel()
    Component.onCompleted: root._syncChainModel()

    width: parent ? parent.width : 0
    spacing: 0

    ListModel {
        id: chainModel
    }

    // ── Pack rows ────────────────────────────────────────────────────────
    Repeater {
        id: packRepeater

        model: chainModel

        ExpandRow {
            id: packDelegate

            required property string packId
            required property int index

            readonly property var _effect: root._effectFor(packDelegate.packId)
            readonly property var _schema: (packDelegate._effect && packDelegate._effect.parameters) ? packDelegate._effect.parameters : []
            readonly property var _values: (root.packParameters && root.packParameters[packDelegate.packId]) ? root.packParameters[packDelegate.packId] : root._emptyParams
            readonly property var _ownValues: (root.packOwnParameters && root.packOwnParameters[packDelegate.packId]) ? root.packOwnParameters[packDelegate.packId] : root._emptyParams
            readonly property string _description: (packDelegate._effect && packDelegate._effect.description) ? packDelegate._effect.description : ""
            readonly property bool _layerEnabled: root._isLayerEnabled(packDelegate.packId)

            objectName: "chainPackRow_" + packDelegate.packId
            width: root.width
            text: root._displayName(packDelegate.packId)
            movable: chainModel.count > 1
            onMoved: delta => {
                const list = (root.chain || []).slice();
                const fromIdx = list.indexOf(packDelegate.packId);
                if (fromIdx < 0 || list.length <= 1)
                    return;
                const toIdx = Math.max(0, Math.min(list.length - 1, fromIdx + delta));
                if (toIdx === fromIdx)
                    return;
                const moved = list.splice(fromIdx, 1)[0];
                list.splice(toIdx, 0, moved);
                root.chainChangeRequested(list);
            }

            trailing: Row {
                spacing: Metrics.space6

                Chip {
                    objectName: "layerDisabledChip_" + packDelegate.packId
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.showLayerToggles && !packDelegate._layerEnabled
                    text: PlacementI18n.i18nc("@info disabled chain layer", "Off")
                }

                Style.Switch {
                    id: layerSwitch

                    objectName: "layerToggle_" + packDelegate.packId
                    anchors.verticalCenter: parent.verticalCenter
                    visible: root.showLayerToggles
                    width: visible ? implicitWidth : 0
                    Accessible.name: packDelegate._layerEnabled ? PlacementI18n.i18n("Disable %1", root._displayName(packDelegate.packId)) : PlacementI18n.i18n("Enable %1", root._displayName(packDelegate.packId))
                    onToggled: root.layerEnabledChangeRequested(packDelegate.packId, checked)

                    Binding {
                        target: layerSwitch
                        property: "checked"
                        value: packDelegate._layerEnabled
                        restoreMode: Binding.RestoreNone
                    }
                }

                TipIconButton {
                    objectName: "removePackButton_" + packDelegate.packId
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "trash"
                    text: PlacementI18n.i18n("Remove %1", root._displayName(packDelegate.packId))
                    onClicked: {
                        const idx = (root.chain || []).indexOf(packDelegate.packId);
                        if (idx >= 0)
                            root.chainChangeRequested(root._withRemoved(idx));
                    }
                }
            }

            Loader {
                id: expansionLoader

                objectName: "chainPackExpansionLoader"
                width: parent ? parent.width : root.width
                height: item ? item.implicitHeight : 0
                active: packDelegate.expanded
                visible: active

                sourceComponent: Column {
                    width: expansionLoader.width
                    spacing: Metrics.space8
                    bottomPadding: Metrics.space8

                    Text {
                        width: parent.width
                        visible: packDelegate._description.length > 0
                        text: packDelegate._description
                        textFormat: Text.PlainText
                        wrapMode: Text.WordWrap
                        color: Theme.muted
                        opacity: packDelegate._layerEnabled ? 1 : Theme.disabled
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightBody
                    }

                    PackEditorBody {
                        width: parent.width
                        packId: packDelegate.packId
                        packDisplayName: root._displayName(packDelegate.packId)
                        parameters: packDelegate._schema
                        currentValues: packDelegate._values
                        ownValues: packDelegate._ownValues
                        enableGroups: true
                        enableImage: false
                        previewKind: root.previewKind
                        previewController: root.previewController
                        previewActive: packDelegate.expanded
                        presetBridge: root.presetBridge
                        supportsPresets: root.supportsPresets
                        supportsSingleParamClear: root.supportsSingleParamClear
                        presetId: (root.packPresetIds && root.packPresetIds[packDelegate.packId]) ? root.packPresetIds[packDelegate.packId] : ""
                        onPresetSelected: id => root.presetChangeRequested(packDelegate.packId, id)
                        onPresetDeleted: id => root.presetChangeRequested(packDelegate.packId, "")
                        onPresetRevertRequested: root.presetRevertRequested(packDelegate.packId)
                        onValueChanged: (effectId, paramId, value) => root.paramChangeRequested(effectId, paramId, value)
                        onParamResetRequested: (effectId, paramId) => root.paramResetRequested(effectId, paramId)
                        onRandomizeRequested: rolled => root.paramsRandomizeRequested(packDelegate.packId, rolled)
                        onResetRequested: defaults => root.paramsResetRequested(packDelegate.packId, defaults)
                    }
                }
            }
        }
    }

    // ── Empty state ──────────────────────────────────────────────────────
    Item {
        width: parent.width
        visible: chainModel.count === 0
        height: visible ? emptyLabel.implicitHeight + Metrics.space16 : 0

        Text {
            id: emptyLabel

            objectName: "emptyChainLabel"
            y: Metrics.space8
            width: parent.width
            text: {
                if (!root.showAddRow)
                    return root.emptyChainNoAddRowText;
                if (!root._anyPackAvailable)
                    return root.emptyChainText;
                return root.emptyChainAddHintText;
            }
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textBody
            font.weight: Metrics.weightBody
        }
    }

    // ── Add row ──────────────────────────────────────────────────────────
    SettingRow {
        id: addPackRow

        readonly property var _addable: root._addableEffects()
        readonly property var _addOptions: {
            const placeholder = addPackRow._addable.length > 0 ? PlacementI18n.i18nc("@action:button", "Add a pack…") : (!root._anyPackAvailable ? root.noPacksInstalledText : PlacementI18n.i18n("All installed packs are already in the chain"));
            const out = [
                {
                    "id": "",
                    "label": placeholder
                }
            ];
            for (let i = 0; i < addPackRow._addable.length; ++i) {
                const eff = addPackRow._addable[i];
                const cat = String(eff.category || "");
                const name = String(eff.name || eff.id);
                out.push({
                    "id": String(eff.id),
                    "label": cat.length > 0 ? (cat + " / " + name) : name
                });
            }
            return out;
        }

        objectName: "addPackRow"
        width: parent.width
        visible: root.showAddRow
        text: root.addRowTitle

        Style.ComboBox {
            id: addPackCombo

            objectName: "addPackCombo"
            width: 220
            enabled: addPackRow._addable.length > 0
            model: addPackRow._addOptions.map(o => o.label)
            Accessible.name: root.addRowTitle
            Accessible.description: root.addComboAccessibleDescription
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = 0;
            }
            onActivated: idx => {
                if (idx >= 1 && idx < addPackRow._addOptions.length) {
                    const picked = addPackRow._addOptions[idx].id;
                    if (picked.length > 0)
                        root.chainChangeRequested(root._withAppended(picked));
                }
                currentIndex = 0;
            }

            Binding {
                target: addPackCombo
                property: "currentIndex"
                value: 0
                when: !addPackCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: addPackCombo.popup
                property: "width"
                value: Math.max(addPackCombo.width, 320)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: addPackCombo.popup
                property: "x"
                value: addPackCombo.width - addPackCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: addPackCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: addPackCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }
        }
    }
}
