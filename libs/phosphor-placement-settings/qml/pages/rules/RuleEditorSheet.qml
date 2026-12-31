// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

/**
 * @brief The dialog that edits an existing rule.
 *
 * `RuleEditorBody` is the editor. `AddRuleWizard` has the same body for a new
 * rule. Cancel and Escape ask before they drop an edit.
 */
RuleDialog {
    id: sheet

    /// The RuleController, passed through to the body.
    required property var controller
    /// The page controller, passed through to the body.
    required property var appSettings
    /// Working copy of the rule being edited. Set via `openFor`. Cancel drops
    /// it, and it never reaches the controller.
    property var _workingRule: ({})
    /// The JSON of the rule at the time of `openFor`. The rule has an edit when
    /// its JSON differs from this text. Both sides come from the same
    /// JSON.stringify call, so the order of the keys is the same.
    property string _initialSnapshot: ""

    signal ruleSaved(var ruleJson)

    function openFor(ruleJson: var): void {
        // Deep clone so Cancel can't leak mutations back to the model.
        const cloned = JSON.parse(JSON.stringify(ruleJson));
        sheet._workingRule = cloned;
        sheet._initialSnapshot = JSON.stringify(cloned);
        editorBody.revalidateNow();
        sheet.open();
    }

    function _requestClose(): void {
        // A field commits its text when it loses the keyboard.
        sheet.takeKeyboard();
        if (JSON.stringify(sheet._workingRule) === sheet._initialSnapshot)
            sheet.close();
        else
            discardQuestion.open();
    }

    objectName: "ruleEditorSheet"
    title: PlacementI18n.i18nc("@title:window", "Edit Rule")
    acceptText: PlacementI18n.i18n("Save")
    acceptEnabled: editorBody.canSave
    rejectText: PlacementI18n.i18n("Cancel")
    escapeEnabled: !discardQuestion.visible
    beforeAccept: function () {
        editorBody.revalidateNow();
    }

    onAccepted: {
        if (!editorBody.revalidateNow())
            return;
        sheet.ruleSaved(sheet._workingRule);
        sheet.close();
    }
    onRejected: sheet._requestClose()

    RuleEditorBody {
        id: editorBody

        width: parent.width
        controller: sheet.controller
        appSettings: sheet.appSettings
        workingRule: sheet._workingRule
        // The body clones the rule for each edit. The comparison stops an
        // edit that changes nothing.
        onWorkingRuleEdited: next => {
            if (JSON.stringify(sheet._workingRule) !== JSON.stringify(next))
                sheet._workingRule = next;
        }
    }

    RuleEditorStatusBar {
        width: parent.width
        canSave: editorBody.canSave
        validationIssues: editorBody.validationIssues
        workingRule: editorBody.workingRule
        modeScopedHint: editorBody.modeScopedHint
    }

    QuestionDialog {
        id: discardQuestion

        objectName: "discardRuleQuestion"
        overlayParent: sheet.parent
        title: PlacementI18n.i18nc("@title:window", "Discard the changes?")
        text: PlacementI18n.i18n("This rule keeps its old values.")
        acceptText: PlacementI18n.i18n("Discard")
        onAccepted: sheet.close()
    }
}
