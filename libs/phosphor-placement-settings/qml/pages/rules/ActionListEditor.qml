// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief The "THEN" block: the editable action list of a rule.
 *
 * Holds a JS array of action JSON objects. Edits emit `actionsEdited(array)`;
 * the parent (RuleEditorSheet) owns the working rule.
 */
ColumnLayout {
    id: editor

    /// JS array of action objects (`[{ type, ...params }, ...]`).
    required property var actions
    /// The RuleController. It drives `defaultPayloadFor` so a freshly
    /// appended action and a type-switched action share the same seeding
    /// path. Forwarded to every ActionRow.
    required property var controller
    /// Registered action types from `RuleController.actionTypes()`.
    required property var actionTypeOptions
    /// The editor bag of the Rules page. ActionRow reads it, so that the
    /// picker-kind params (snappingLayout / tilingAlgorithm) fill their
    /// dropdowns from the `catalog` part of the Rules page.
    required property var appSettings
    /// True when the current match expression references only context fields.
    /// When false, every context-domain action (SetEngineMode, layout/tiling,
    /// DisableEngine) silently never fires. So the type-picker dims those
    /// entries with a warning tooltip. Threaded through to every ActionRow.
    required property bool matchIsContextOnly

    signal actionsEdited(var updatedActions)

    function _replaceAt(index: int, updated: var): void {
        const next = editor.actions.slice();
        next[index] = updated;
        editor.actionsEdited(next);
    }

    function _removeAt(index: int): void {
        const next = editor.actions.slice();
        next.splice(index, 1);
        editor.actionsEdited(next);
    }

    function _append(): void {
        // Append a type-less placeholder so the user must explicitly choose
        // the action from the picker.
        const next = editor.actions.slice();
        next.push({
            "type": ""
        });
        editor.actionsEdited(next);
    }

    spacing: Metrics.space8

    Text {
        text: PlacementI18n.i18n("THEN")
        textFormat: Text.PlainText
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textCaption
        font.weight: Metrics.weightStrong
        font.capitalization: Font.AllUppercase
        color: Theme.muted
    }

    // Drive the row list off the action COUNT (an int), not the `actions`
    // array itself, so a value edit re-binds each row's `action` in place
    // without recreating focused editors.
    Repeater {
        model: editor.actions.length

        ActionRow {
            required property int index

            Layout.fillWidth: true
            action: editor.actions[index]
            controller: editor.controller
            actionTypeOptions: editor.actionTypeOptions
            appSettings: editor.appSettings
            matchIsContextOnly: editor.matchIsContextOnly
            onActionEdited: updated => {
                editor._replaceAt(index, updated);
            }
            onRemoveRequested: editor._removeAt(index)
        }
    }

    Text {
        visible: editor.actions.length === 0
        text: PlacementI18n.i18n("No actions yet. Add at least one.")
        textFormat: Text.PlainText
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightBody
        font.italic: true
        color: Theme.muted
    }

    PushButton {
        objectName: "addActionButton"
        text: PlacementI18n.i18n("Add action")
        icon.name: "plus"
        flat: true
        // No registered action types ⇒ nothing to add; disable rather than
        // appending a hardcoded fallback type.
        enabled: editor.actionTypeOptions.length > 0
        Accessible.name: PlacementI18n.i18n("Add an action to this rule")
        onClicked: editor._append()
    }
}
