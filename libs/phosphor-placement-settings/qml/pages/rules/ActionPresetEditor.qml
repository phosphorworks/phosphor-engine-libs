// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief The named preset a shader-override rule's `params` are deltas against.
 *
 * Offered for whichever pack the row's OTHER param names, because a preset only
 * means anything against its own pack: the animation action names an animation
 * pack, the overlay action an overlay one.
 */
Style.ComboBox {
    id: presetCombo

    /// The ActionRow this editor belongs to.
    required property ActionRow row
    /// The param descriptor this editor renders.
    required property var modelData

    readonly property var _param: modelData
    readonly property string _packId: row.action[row._shaderPresetPackKey] || ""
    readonly property QtObject _bridge: {
        if (!row.appSettings)
            return null;
        return row._shaderActionType === "overrideOverlayShader" ? row.appSettings.overlayPresets : row.appSettings.animationPresets;
    }

    /// The bridge's rows for this pack, held IMPERATIVELY so preset save,
    /// rename, delete, or rescan refreshes the combo.
    property var _rows: []

    function _refreshRows(): void {
        _rows = (_bridge && _packId.length > 0) ? (_bridge.presetsFor(_packId) || []) : [];
    }

    function _entriesHas(list: var, id: string): bool {
        for (let i = 0; i < list.length; ++i) {
            if (list[i].id === id)
                return true;
        }
        return false;
    }

    function _currentEntryIndex(): int {
        const want = row.action[_param.key] || "";
        for (let i = 0; i < _entries.length; ++i) {
            if (_entries[i].id === want)
                return i;
        }
        return 0;
    }

    on_BridgeChanged: _refreshRows()
    on_PackIdChanged: _refreshRows()
    Component.onCompleted: _refreshRows()

    Connections {
        target: presetCombo._bridge
        function onPresetsChanged(packId) {
            if (packId === presetCombo._packId)
                presetCombo._refreshRows();
        }
    }

    readonly property var _entries: {
        const out = [
            {
                "id": "",
                "name": PlacementI18n.i18nc("@item:inlistbox no shader preset", "None")
            }
        ];
        for (let i = 0; i < _rows.length; ++i)
            out.push(_rows[i]);
        const want = row.action[_param.key] || "";
        if (want.length > 0 && !_entriesHas(out, want)) {
            out.push({
                "id": want,
                "name": PlacementI18n.i18nc("@item:inlistbox preset that no longer exists", "Missing preset")
            });
        }
        return out;
    }

    objectName: "actionPresetCombo"
    enabled: _packId.length > 0
    model: _entries
    displayText: {
        const idx = presetCombo._currentEntryIndex();
        return (idx >= 0 && idx < _entries.length) ? String(_entries[idx].name || "") : "";
    }
    Accessible.name: PlacementI18n.i18nc("@label:listbox", "Shader preset")
    Accessible.description: _param.label
    onModelChanged: {
        if (!popup.visible)
            currentIndex = presetCombo._currentEntryIndex();
    }
    onActivated: index => {
        if (index < 0 || index >= _entries.length)
            return;
        row.actionEdited(row._withParam(_param.key, _entries[index].id));
    }

    Binding {
        target: presetCombo
        property: "currentIndex"
        value: presetCombo._currentEntryIndex()
        when: !presetCombo.popup.visible
        restoreMode: Binding.RestoreNone
    }

    Binding {
        target: presetCombo.popup
        property: "width"
        value: {
            const winW = presetCombo.Window.window ? presetCombo.Window.window.width : 0;
            const preferred = Math.max(presetCombo.width, 240);
            return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
        }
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

    delegate: Style.ItemDelegate {
        required property var modelData
        required property int index

        width: ListView.view ? ListView.view.width : presetCombo.popup.width
        text: String(modelData.name || "")
        font.pixelSize: presetCombo.font.pixelSize
        highlighted: presetCombo.highlightedIndex === index
    }
}
