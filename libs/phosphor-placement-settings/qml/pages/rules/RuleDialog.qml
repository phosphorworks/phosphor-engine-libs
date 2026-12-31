// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings

/**
 * @brief The frame of the rule editor and of the wizard for a new rule.
 *
 * A card in the middle of the window with a title, the steps of a wizard, a
 * body that scrolls, and the buttons. The frame never closes itself: Cancel
 * and Escape send `rejected`, so the owner can ask before it drops an edit.
 */
T.Popup {
    id: dialog

    /// The overlay of the window. A page can exist before its window.
    property Item overlayParent: null
    property string title
    property string acceptText
    property bool acceptEnabled: true
    property string rejectText
    property string extraText
    /// The names of the steps of a wizard. Empty hides the steps.
    property var steps: []
    property int currentStep: 0
    /// False while a question about this dialog is open. Escape then belongs
    /// to the question.
    property bool escapeEnabled: true
    /// Optional synchronous hook run after `takeKeyboard()` and before
    /// `acceptEnabled` is checked. Hosts use it to flush debounced validation
    /// so an accept within the debounce window never passes stale state.
    property var beforeAccept: null
    default property alias content: body.data

    /// Whether the card or an item in it has the keyboard. The card then gets
    /// the keys that the item leaves.
    readonly property bool _cardHasKeyboard: {
        for (let item = dialogCard.Window.activeFocusItem; item; item = item.parent) {
            if (item === dialogCard)
                return true;
        }
        return false;
    }

    property Item _capturedFocusReturn: null
    readonly property real _hostWidth: parent ? parent.width : 0
    readonly property real _hostHeight: parent ? parent.height : 0
    readonly property real _maxBodyHeight: {
        const stepsHeight = stepper.visible ? stepper.implicitHeight + Metrics.gapLoose : 0;
        const chromeHeight = chrome.implicitHeight + Metrics.gapLoose + stepsHeight;
        return Math.max(0, dialog._hostHeight - 2 * dialog.margins - chromeHeight);
    }

    signal accepted
    signal rejected
    signal extraClicked

    function scrollToTop(): void {
        flick.contentY = -flick.topMargin;
    }

    /// Gives the keyboard to the card. A field with the keyboard commits its text.
    function takeKeyboard(): void {
        dialogCard.forceActiveFocus();
    }

    modal: true
    dim: true
    focus: true
    padding: 0
    margins: Metrics.space24
    closePolicy: T.Popup.NoAutoClose
    anchors.centerIn: parent
    width: Math.min(720, Math.max(0, dialog._hostWidth - 2 * dialog.margins))
    height: Math.min(dialogCard.implicitHeight, Math.max(0, dialog._hostHeight - 2 * dialog.margins))

    Binding {
        target: dialog
        property: "parent"
        value: dialog.overlayParent
        when: dialog.overlayParent !== null
        restoreMode: Binding.RestoreNone
    }

    onAboutToShow: dialog._capturedFocusReturn = dialogCard.Window.activeFocusItem
    onOpened: {
        dialog.scrollToTop();
        dialog.takeKeyboard();
    }
    onClosed: {
        const target = dialog._capturedFocusReturn;
        dialog._capturedFocusReturn = null;
        if (target && target.parent && target.Window.window !== null && target.visible && target.enabled)
            target.forceActiveFocus(Qt.OtherFocusReason);
    }

    Shortcut {
        // The card answers Escape itself. An item that has the keyboard can go
        // away with its row, and the card then gets no keys. Only for that case:
        // a shortcut comes before the keys, so it would take the Escape of an
        // open dropdown or of a window above this one.
        sequences: [StandardKey.Cancel]
        enabled: dialog.opened && dialog.escapeEnabled && dialog.activeFocus && !dialog._cardHasKeyboard
        onActivated: dialog.rejected()
    }

    background: Item {
        // The card with no content. Its height is what the body leaves free.
        DialogCard {
            id: chrome

            visible: false
            width: dialog.width
            title: dialog.title
            acceptText: dialog.acceptText
            rejectText: dialog.rejectText
            extraText: dialog.extraText
        }
    }

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    contentItem: DialogCard {
        id: dialogCard

        objectName: "ruleDialogCard"
        width: dialog.width
        title: dialog.title
        acceptText: dialog.acceptText
        acceptEnabled: dialog.acceptEnabled
        rejectText: dialog.rejectText
        extraText: dialog.extraText
        onAccepted: {
            if (!dialog.opened)
                return;
            // The text of the field with the keyboard goes into the rule first,
            // and the rule can be incomplete or invalid with it.
            dialog.takeKeyboard();
            if (dialog.beforeAccept)
                dialog.beforeAccept();
            if (dialog.acceptEnabled)
                dialog.accepted();
        }
        onRejected: {
            if (dialog.opened)
                dialog.rejected();
        }
        onExtraClicked: {
            if (dialog.opened)
                dialog.extraClicked();
        }

        Stepper {
            id: stepper

            objectName: "ruleDialogStepper"
            anchors.horizontalCenter: parent.horizontalCenter
            visible: dialog.steps.length > 0
            steps: dialog.steps
            current: dialog.currentStep
        }

        // The page flickable, because it keeps the control in view that gets
        // the focus from a key. It is wider than the text of the card, so the
        // focus rings and the scroll bar have room.
        SettingsFlickable {
            id: flick

            objectName: "ruleDialogFlickable"
            x: -Metrics.space4
            width: parent.width + Metrics.space4 + Metrics.space12
            height: Math.min(naturalContentHeight + topMargin, dialog._maxBodyHeight)
            naturalContentHeight: body.implicitHeight + Metrics.space4

            Column {
                id: body

                x: Metrics.space4
                width: dialogCard.width - 2 * Metrics.space20
                spacing: Metrics.space20

                // Return commits the text of a field. It does not save the rule.
                Keys.onReturnPressed: event => event.accepted = true
                Keys.onEnterPressed: event => event.accepted = true
            }
        }
    }
}
