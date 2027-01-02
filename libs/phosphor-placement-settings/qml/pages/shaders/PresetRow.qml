// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Pick, save and maintain one pack's named parameter presets.
// PackEditorBody has it for decoration chains, pointer chains and animation events.
Column {
    id: root

    /// The pack whose presets these are.
    required property string packId
    /// Human name for the pack, used for accessible labels.
    property string packDisplayName: packId
    /// What the preset is for, when a page has more than one of these rows.
    property string subject: ""
    /// The family's ShaderPresetBridge.
    required property QtObject presetBridge
    /// Whether this host has a preset axis at all.
    property bool supportsPresets: true
    /// The assignment's current preset id, or empty for none.
    property string presetId: ""
    /// Live parameter values (preset + deltas).
    property var currentValues: ({})
    /// The assignment's own stored parameter map, or null when preview-only.
    required property var deltas
    /// Parameter map inherited from an ancestor, or empty.
    property var inheritedDeltas: ({})
    /// Display name of the ancestor storing inheritedDeltas.
    property string inheritedFrom: ""

    signal presetSelected(string presetId)
    signal revertRequested
    signal inheritedRevertRequested
    signal presetDeleted(string presetId)

    // The name of a control for a screen reader, with the subject when a page has more than one editor.
    function _named(text: string): string {
        return root.subject === "" ? text : PlacementI18n.i18nc("@label %1 is a setting, %2 is an animation event", "%1, %2", text, root.subject);
    }

    readonly property Item _overlay: T.Overlay.overlay

    property var _rows: []
    property var _presetParams: ({})
    property string _presetFailure: ""
    property string _presetDialogMode: "saveAs"
    property Item _presetFocusReturn: null

    readonly property var _savePayload: {
        if (root.deltas === undefined || root.deltas === null)
            return root.currentValues || ({});
        return Object.assign({}, root._presetParams || {}, root.deltas);
    }

    readonly property bool _hasPreset: root.presetId.length > 0
    readonly property bool _presetMissing: root._hasPreset && root._indexOfId(root.presetId) < 0
    readonly property bool _currentIsReadOnly: {
        const i = root._indexOfId(root.presetId);
        return i >= 0 ? (root._rows[i].readOnly === true) : false;
    }

    readonly property bool _modified: {
        if (!root._hasPreset || root._presetMissing)
            return false;
        if (root.deltas !== undefined && root.deltas !== null)
            return Object.keys(root.deltas).length > 0;
        const preset = root._presetParams || {};
        const live = root.currentValues || {};
        for (const key in preset) {
            if (live[key] === undefined)
                continue;
            if (!root._sameValue(live[key], preset[key]))
                return true;
        }
        return false;
    }

    readonly property bool _inheritedModified: root._hasPreset && !root._presetMissing && !root._modified && root.inheritedFrom.length > 0 && Object.keys(root.inheritedDeltas || {}).length > 0

    readonly property var _entries: {
        const out = [
            {
                "id": "",
                "name": PlacementI18n.i18nc("@item:inlistbox no shader preset", "None"),
                "readOnly": false
            }
        ];
        for (let i = 0; i < root._rows.length; ++i)
            out.push(root._rows[i]);
        if (root._presetMissing) {
            out.push({
                "id": root.presetId,
                "name": PlacementI18n.i18nc("@item:inlistbox preset that no longer exists", "Missing preset"),
                "readOnly": true
            });
        }
        return out;
    }

    function _indexOfId(id: string): int {
        for (let i = 0; i < root._rows.length; ++i) {
            if (root._rows[i].id === id)
                return i;
        }
        return -1;
    }

    function _entryIndex(): int {
        for (let i = 0; i < root._entries.length; ++i) {
            if (root._entries[i].id === root.presetId)
                return i;
        }
        return 0;
    }

    function _sameValue(a: var, b: var): bool {
        if (typeof a === "number" && typeof b === "number")
            return Math.abs(a - b) < 1e-9;
        return String(a) === String(b);
    }

    function refresh(): void {
        root._rows = (root.presetBridge && root.packId.length > 0) ? root.presetBridge.presetsFor(root.packId) : [];
        // Reads presetId and not _hasPreset. This runs in onPresetIdChanged, where the binding of _hasPreset can
        // still have its old value. After None, the row then had no values of the preset, and Update preset
        // removed each value that the user did not change.
        root._presetParams = (root.presetBridge && root.presetId.length > 0 && root.packId.length > 0) ? root.presetBridge.presetParams(root.packId, root.presetId) : ({});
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
            root.presetBridge.renamePreset(root.presetId, name);
        } else if (root._presetDialogMode === "duplicate") {
            const copyId = root.presetBridge.duplicatePreset(root.packId, root.presetId, name);
            if (copyId.length > 0)
                root.presetSelected(copyId);
        } else {
            const id = root.presetBridge.savePreset(root.packId, name, root._savePayload);
            if (id.length > 0) {
                root.presetSelected(id);
                root.revertRequested();
            }
        }
        presetNamePopup.close();
    }

    onPackIdChanged: {
        root._presetFailure = "";
        root.refresh();
    }
    onPresetBridgeChanged: {
        root._presetFailure = "";
        root.refresh();
    }
    onPresetIdChanged: {
        root._presetFailure = "";
        root.refresh();
    }
    on_RowsChanged: root._presetFailure = ""
    Component.onCompleted: root.refresh()

    width: parent ? parent.width : 0
    spacing: Metrics.space6
    visible: root.supportsPresets && root.presetBridge !== null && root.packId.length > 0

    Connections {
        target: root.presetBridge

        function onPresetsChanged(packId) {
            if (packId === root.packId) {
                root._presetFailure = "";
                root.refresh();
            }
        }
        function onPresetWriteFailed(reason) {
            root._presetFailure = reason;
        }
    }

    SettingRow {
        objectName: "presetRow"
        width: parent.width
        text: PlacementI18n.i18nc("@label:listbox", "Preset")
        accessibleName: root._named(text)

        Row {
            spacing: Metrics.space6

            Chip {
                objectName: "presetModifiedChip"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._modified
                text: PlacementI18n.i18nc("@info shader preset has local edits", "Modified")
            }

            Chip {
                objectName: "presetInheritedModifiedChip"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._inheritedModified
                text: PlacementI18n.i18nc("@info shader preset has edits on an ancestor event, %1 is its name", "Modified on %1", root.inheritedFrom)
            }

            Style.ComboBox {
                id: presetCombo

                objectName: "presetPickerCombo"
                anchors.verticalCenter: parent.verticalCenter
                width: 180
                model: root._entries.map(o => o.name)
                Accessible.name: root._named(root.packDisplayName.length > 0 ? PlacementI18n.i18nc("@label:listbox preset picker for one pack", "Shader preset for %1", root.packDisplayName) : PlacementI18n.i18nc("@label:listbox", "Shader preset"))
                Accessible.description: {
                    if (root._modified)
                        return PlacementI18n.i18nc("@info:whatsthis", "Named parameter preset for this shader pack. This assignment has edits on top of it.");
                    if (root._inheritedModified)
                        return PlacementI18n.i18nc("@info:whatsthis %1 is the name of an animation event", "Named parameter preset for this shader pack. %1 has edits on top of it, which apply here too.", root.inheritedFrom);
                    return PlacementI18n.i18nc("@info:whatsthis", "Named parameter preset for this shader pack.");
                }
                onModelChanged: {
                    if (!popup.visible && count > 0)
                        currentIndex = root._entryIndex();
                }
                onActivated: idx => {
                    if (idx < 0 || idx >= root._entries.length)
                        return;
                    const picked = root._entries[idx].id;
                    if (picked !== root.presetId)
                        root.presetSelected(picked);
                }

                Binding {
                    target: presetCombo
                    property: "currentIndex"
                    value: root._entryIndex()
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

            TipIconButton {
                objectName: "revertPresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._modified
                iconName: "undo"
                text: PlacementI18n.i18nc("@action:button", "Revert to preset")
                Accessible.name: root._named(text)
                onClicked: root.revertRequested()
            }

            TipIconButton {
                objectName: "revertInheritedPresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._inheritedModified
                iconName: "undo"
                text: PlacementI18n.i18nc("@action:button %1 is the name of an animation event", "Revert the edits on %1", root.inheritedFrom)
                Accessible.name: root._named(text)
                tip: PlacementI18n.i18nc("@info:tooltip %1 is the name of an animation event", "Remove the edits on %1. Then %1 and every event that inherits from it use the values of the preset.", root.inheritedFrom)
                onClicked: root.inheritedRevertRequested()
            }

            TipIconButton {
                id: duplicatePresetBtn

                objectName: "duplicatePresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._currentIsReadOnly && !root._presetMissing
                iconName: "copy"
                text: PlacementI18n.i18nc("@action:button", "Duplicate into an editable preset")
                Accessible.name: root._named(text)
                onClicked: {
                    const i = root._indexOfId(root.presetId);
                    const sourceName = i >= 0 ? root._rows[i].name : "";
                    const defaultName = sourceName.length > 0 ? PlacementI18n.i18nc("@info default name for a duplicated preset, %1 is the original", "%1 copy", sourceName) : "";
                    root._openPresetDialog(defaultName, "duplicate", duplicatePresetBtn);
                }
            }

            TipIconButton {
                objectName: "updatePresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._modified && !root._currentIsReadOnly && !root._presetMissing
                iconName: "save"
                text: PlacementI18n.i18nc("@action:button", "Update preset")
                Accessible.name: root._named(text)
                tip: PlacementI18n.i18nc("@info:tooltip", "Save these values into the preset, for everything using it")
                onClicked: {
                    if (root.presetBridge && root.presetBridge.updatePreset(root.presetId, root._savePayload))
                        root.revertRequested();
                }
            }

            TipIconButton {
                id: savePresetBtn

                objectName: "savePresetButton"
                anchors.verticalCenter: parent.verticalCenter
                iconName: "plus"
                text: PlacementI18n.i18nc("@action:button", "Save as new preset")
                Accessible.name: root._named(text)
                onClicked: root._openPresetDialog("", "saveAs", savePresetBtn)
            }

            TipIconButton {
                id: renamePresetBtn

                objectName: "renamePresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._hasPreset && !root._currentIsReadOnly && !root._presetMissing
                iconName: "edit"
                text: PlacementI18n.i18nc("@action:button", "Rename preset")
                Accessible.name: root._named(text)
                onClicked: {
                    const i = root._indexOfId(root.presetId);
                    root._openPresetDialog(i >= 0 ? root._rows[i].name : "", "rename", renamePresetBtn);
                }
            }

            TipIconButton {
                objectName: "deletePresetButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root._hasPreset && !root._currentIsReadOnly && !root._presetMissing
                iconName: "trash"
                text: PlacementI18n.i18nc("@action:button", "Delete preset")
                Accessible.name: root._named(text)
                onClicked: {
                    const deletedId = root.presetId;
                    if (root.presetBridge && root.presetBridge.deletePreset(deletedId))
                        root.presetDeleted(deletedId);
                }
            }
        }
    }

    InlineMessage {
        objectName: "presetFailureMessage"
        width: parent.width
        visible: root._presetFailure !== ""
        kind: "error"
        text: root._presetFailure
        dismissable: true
        onDismissed: root._presetFailure = ""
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
