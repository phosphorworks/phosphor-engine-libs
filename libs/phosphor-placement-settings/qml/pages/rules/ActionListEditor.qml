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
 * the parent (`RuleDetailPane` or `AddRuleWizard`) owns the working rule.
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

    readonly property var _actionPickerItems: {
        const list = (editor.actionTypeOptions || []).filter(o => o && o.value);
        return list.map(o => {
            const incompatible = o.domain === "context" && !editor.matchIsContextOnly;
            return {
                "id": String(o.value),
                "name": String(o.label || o.value),
                "category": String(o.category || ""),
                "categoryOrder": (o.categoryOrder !== undefined && o.categoryOrder !== null && isFinite(Number(o.categoryOrder))) ? Number(o.categoryOrder) : Infinity,
                "description": String(o.description || ""),
                "dimmed": incompatible,
                "dimReason": incompatible ? PlacementI18n.i18n("This action runs during context resolution and cannot match window properties. Remove the window conditions from the rule's match, or pick a different action.") : ""
            };
        });
    }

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

    function _appendType(typeWire: string): void {
        const payload = editor.controller ? editor.controller.defaultPayloadFor(typeWire) : ({
                "type": typeWire
            });
        const next = editor.actions.slice();
        next.push(payload);
        editor.actionsEdited(next);
    }

    spacing: Metrics.space8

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
        id: addActionButton

        objectName: "addActionButton"
        text: PlacementI18n.i18n("Add action")
        icon.name: "plus"
        flat: true
        // No registered action types ⇒ nothing to add; disable rather than
        // appending a hardcoded fallback type.
        enabled: editor.actionTypeOptions.length > 0
        Accessible.name: PlacementI18n.i18n("Add an action to this rule")
        onClicked: {
            if (addActionPicker.visible && addActionPicker.anchorItem === addActionButton)
                addActionPicker.close();
            else
                addActionPicker.openAt(addActionButton);
        }
    }

    RuleVocabularyPicker {
        id: addActionPicker

        objectName: "addActionPicker"
        anchorItem: addActionButton
        items: editor._actionPickerItems
        searchPlaceholder: PlacementI18n.i18n("Search actions")
        emptyText: PlacementI18n.i18n("No matching actions")
        preferredWidth: 580
        onPicked: typeWire => editor._appendType(typeWire)
    }
}
