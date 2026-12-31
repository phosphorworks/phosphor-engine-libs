// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

/**
 * @brief The wizard for a new rule.
 *
 * Step 1 selects a starting point (`RuleStartPicker`). Step 2 is the editor of
 * the rule (`RuleEditorBody`), which `RuleEditorSheet` has too. Cancel, Escape
 * and Back ask before they drop an edit of step 2.
 */
RuleDialog {
    id: root

    /// The RuleController, passed through to the picker and the body.
    required property var controller
    /// The page controller, passed through to the body.
    required property var appSettings
    /// The rule of step 2. The page gets it only when `ruleSaved` fires.
    property var _workingRule: ({})
    /// The JSON of the rule at the start of step 2.
    property string _initialSnapshot: ""
    readonly property bool _isClean: root.currentStep === 0 || JSON.stringify(root._workingRule) === root._initialSnapshot
    property bool _discardStepsBack: false
    /// True once the user explicitly edits the Priority spinbox in step 2.
    /// Until then, priority tracks `controller.defaultPriorityForRule(...)`
    /// so the shown value matches what `addRuleFromJson` assigns.
    property bool _priorityEditedByUser: false
    readonly property bool priorityEditedByUser: root._priorityEditedByUser

    signal ruleSaved(var ruleJson)

    function _onChosen(ruleJson: var): void {
        const seeded = Object.assign({}, ruleJson);
        seeded.priority = root.controller.defaultPriorityForRule(seeded);
        root._priorityEditedByUser = false;
        root._workingRule = seeded;
        root._initialSnapshot = JSON.stringify(seeded);
        editorBody.revalidateNow();
        root.currentStep = 1;
        root.scrollToTop();
        root.takeKeyboard();
    }

    function _goBack(): void {
        root.currentStep = 0;
        root._priorityEditedByUser = false;
        root._workingRule = ({});
        root._initialSnapshot = "";
        root.scrollToTop();
        root.takeKeyboard();
    }

    /// Close, or go back to step 1. Both drop the rule of step 2.
    function _requestDiscard(stepsBack: bool): void {
        // A field commits its text when it loses the keyboard.
        root.takeKeyboard();
        root._discardStepsBack = stepsBack;
        if (root._isClean)
            root._discard();
        else
            discardQuestion.open();
    }

    function _discard(): void {
        if (root._discardStepsBack)
            root._goBack();
        else
            root.close();
    }

    objectName: "addRuleWizard"
    title: PlacementI18n.i18nc("@title:window", "New Rule")
    steps: [PlacementI18n.i18n("Starting point"), PlacementI18n.i18n("Conditions and actions")]
    acceptText: root.currentStep === 0 ? PlacementI18n.i18n("Next") : PlacementI18n.i18n("Add rule")
    acceptEnabled: root.currentStep === 0 ? picker.selectedId !== "" : editorBody.canSave
    rejectText: PlacementI18n.i18n("Cancel")
    extraText: root.currentStep === 0 ? "" : PlacementI18n.i18n("Back")
    escapeEnabled: !discardQuestion.visible
    beforeAccept: function () {
        if (root.currentStep === 1)
            editorBody.revalidateNow();
    }

    onAboutToShow: {
        root.currentStep = 0;
        root._priorityEditedByUser = false;
        root._workingRule = ({});
        root._initialSnapshot = "";
        picker.clear();
    }
    onAccepted: {
        if (root.currentStep === 0) {
            root._onChosen(picker.newRule());
            return;
        }
        if (!editorBody.revalidateNow())
            return;
        root.ruleSaved(root._workingRule);
        root.close();
    }
    onRejected: root._requestDiscard(false)
    onExtraClicked: root._requestDiscard(true)

    RuleStartPicker {
        id: picker

        width: parent.width
        visible: root.currentStep === 0
        controller: root.controller
        onActivated: root._onChosen(picker.newRule())
    }

    RuleEditorBody {
        id: editorBody

        width: parent.width
        visible: root.currentStep === 1
        controller: root.controller
        appSettings: root.appSettings
        workingRule: root._workingRule
        // The body clones the rule for each edit. The comparison stops an
        // edit that changes nothing.
        onWorkingRuleEdited: next => {
            if (next.priority !== root._workingRule.priority) {
                root._priorityEditedByUser = true;
            } else if (!root._priorityEditedByUser) {
                const expected = root.controller.defaultPriorityForRule(next);
                if (next.priority !== expected) {
                    next = Object.assign({}, next);
                    next.priority = expected;
                }
            }
            if (JSON.stringify(root._workingRule) !== JSON.stringify(next))
                root._workingRule = next;
        }
    }

    RuleEditorStatusBar {
        width: parent.width
        visible: root.currentStep === 1
        canSave: editorBody.canSave
        validationIssues: editorBody.validationIssues
        workingRule: editorBody.workingRule
        modeScopedHint: editorBody.modeScopedHint
    }

    QuestionDialog {
        id: discardQuestion

        objectName: "discardNewRuleQuestion"
        overlayParent: root.parent
        title: PlacementI18n.i18nc("@title:window", "Discard the changes?")
        text: PlacementI18n.i18n("The new rule and your edits go away.")
        acceptText: PlacementI18n.i18n("Discard")
        onAccepted: root._discard()
    }
}
