// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import "../../js/FocusReason.js" as FocusReason
import org.phosphor.placementsettings

/**
 * @brief The two-step wizard for creating a new rule.
 *
 * Step 1 selects a starting point (`RuleStartPicker`: quick-start templates,
 * start with a condition, or blank custom rule). Step 2 is the full inline
 * editor (`RuleEditorBody` + `RuleEditorStatusBar`). Cancel, Escape, and Back
 * ask before dropping edits made in step 2.
 */
T.Popup {
    id: root

    /// The overlay of the window. A page can exist before its window.
    property Item overlayParent: null
    /// The RuleController, passed through to the picker and the body.
    required property var controller
    /// The page controller, passed through to the body.
    required property var appSettings
    /// Current wizard step (0 = starting point, 1 = conditions and actions).
    property int currentStep: 0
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
    readonly property bool acceptEnabled: root.currentStep === 0 ? picker.selectedId !== "" : editorBody.canSave
    readonly property var _steps: [PlacementI18n.i18n("Starting point"), PlacementI18n.i18n("Conditions and actions")]

    property Item _capturedFocusReturn: null
    readonly property real _hostWidth: parent ? parent.width : 0
    readonly property real _hostHeight: parent ? parent.height : 0
    readonly property real _maxBodyHeight: {
        const stepsHeight = stepper.visible ? stepper.implicitHeight + Metrics.gapLoose : 0;
        const chromeHeight = chrome.implicitHeight + Metrics.gapLoose + stepsHeight;
        return Math.max(0, root._hostHeight - 2 * root.margins - chromeHeight);
    }
    readonly property bool _cardHasKeyboard: {
        for (let item = dialogCard.Window.activeFocusItem; item; item = item.parent) {
            if (item === dialogCard)
                return true;
        }
        return false;
    }

    signal ruleSaved(var ruleJson)

    function scrollToTop(): void {
        flick.contentY = -flick.topMargin;
    }

    /// The card takes the focus from a control in it, and shows the ring when that control showed the focus.
    function takeKeyboard(): void {
        dialogCard.forceActiveFocus(FocusReason.handOn(dialogCard.Window.activeFocusItem));
    }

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

    function _handleAccept(): void {
        if (!root.opened)
            return;
        root.takeKeyboard();
        if (root.currentStep === 0) {
            if (picker.selectedId !== "")
                root._onChosen(picker.newRule());
            return;
        }
        if (!editorBody.revalidateNow())
            return;
        root.ruleSaved(root._workingRule);
        root.close();
    }

    objectName: "addRuleWizard"
    modal: true
    dim: true
    focus: true
    padding: 0
    margins: Metrics.space24
    closePolicy: T.Popup.NoAutoClose
    anchors.centerIn: parent
    width: Math.min(720, Math.max(0, root._hostWidth - 2 * root.margins))
    height: Math.min(dialogCard.implicitHeight, Math.max(0, root._hostHeight - 2 * root.margins))

    Binding {
        target: root
        property: "parent"
        value: root.overlayParent
        when: root.overlayParent !== null
        restoreMode: Binding.RestoreNone
    }

    onAboutToShow: {
        root._capturedFocusReturn = dialogCard.Window.activeFocusItem;
        root.currentStep = 0;
        root._priorityEditedByUser = false;
        root._workingRule = ({});
        root._initialSnapshot = "";
        picker.clear();
    }

    onOpened: {
        root.scrollToTop();
        dialogCard.forceActiveFocus();
    }

    onClosed: {
        const target = root._capturedFocusReturn;
        root._capturedFocusReturn = null;
        if (target && target.parent && target.Window.window !== null && target.visible && target.enabled)
            target.forceActiveFocus(Qt.OtherFocusReason);
    }

    Shortcut {
        sequences: [StandardKey.Cancel]
        enabled: root.opened && !discardQuestion.visible && root.activeFocus && !root._cardHasKeyboard
        onActivated: root._requestDiscard(false)
    }

    background: Item {
        DialogCard {
            id: chrome

            visible: false
            width: root.width
            title: PlacementI18n.i18nc("@title:window", "New Rule")
            acceptText: root.currentStep === 0 ? PlacementI18n.i18n("Next") : PlacementI18n.i18n("Add rule")
            rejectText: PlacementI18n.i18n("Cancel")
            extraText: root.currentStep === 0 ? "" : PlacementI18n.i18n("Back")
        }
    }

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    contentItem: DialogCard {
        id: dialogCard

        objectName: "ruleDialogCard"
        width: root.width
        title: PlacementI18n.i18nc("@title:window", "New Rule")
        acceptText: root.currentStep === 0 ? PlacementI18n.i18n("Next") : PlacementI18n.i18n("Add rule")
        acceptEnabled: root.acceptEnabled
        rejectText: PlacementI18n.i18n("Cancel")
        extraText: root.currentStep === 0 ? "" : PlacementI18n.i18n("Back")
        onAccepted: root._handleAccept()
        onRejected: {
            if (root.opened)
                root._requestDiscard(false);
        }
        onExtraClicked: {
            if (root.opened)
                root._requestDiscard(true);
        }

        Stepper {
            id: stepper

            objectName: "ruleDialogStepper"
            anchors.horizontalCenter: parent.horizontalCenter
            steps: root._steps
            current: root.currentStep
        }

        SettingsFlickable {
            id: flick

            objectName: "ruleDialogFlickable"
            x: -Metrics.space4
            width: parent.width + Metrics.space4 + Metrics.space12
            height: Math.min(naturalContentHeight + topMargin, root._maxBodyHeight)
            naturalContentHeight: body.implicitHeight + Metrics.space4

            Column {
                id: body

                x: Metrics.space4
                width: dialogCard.width - 2 * Metrics.space20
                spacing: Metrics.space20

                Keys.onReturnPressed: event => event.accepted = true
                Keys.onEnterPressed: event => event.accepted = true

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
            }
        }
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
