// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings
import "../../js/FocusReason.js" as FocusReason

// A dialog of the Library page that asks one thing: a yes or no, or a name.
//
//   LibraryQuestion {
//       id: deleteQuestion
//       host: root
//       title: PlacementI18n.i18n("Delete set?")
//       onConfirmed: root.bridge.removeSet(...)
//   }
//   deleteQuestion.ask(button)
T.Popup {
    id: question

    /// The item whose window shows the dialog.
    required property Item host
    property alias title: card.title
    property alias text: card.text
    property alias acceptText: card.acceptText
    property alias defaultAnswer: card.defaultAnswer
    /// Shows a field for a name.
    property bool asksName: false
    property string nameLabel
    /// Tells whether the dialog can accept a name.
    property var nameUsable: name => name.trim().length > 0

    // From the host: the overlay of the popup itself changes with its parent.
    readonly property Item _overlay: question.host.T.Overlay.overlay
    property Item _opener: null
    // A user of the keyboard continues to see the place of the focus.
    property int _focusReason: Qt.OtherFocusReason

    signal confirmed(string name)

    /// Open the dialog. @p opener gets the focus again after it closes. A menu hides the
    /// focus of its button, so a caller with a menu gives the @p reason that it read before.
    function ask(opener: Item, name: var, reason: var): void {
        question._opener = opener;
        question._focusReason = reason ?? FocusReason.handOn(opener);
        nameField.text = name ?? "";
        question.open();
    }

    // The popup takes the focus away before it tells that it hides, so the reason comes first.
    function _leave(): void {
        question._focusReason = FocusReason.handOn(card.Window.activeFocusItem);
        question.close();
    }

    function _confirm(): void {
        if (!question.opened || !card.acceptEnabled)
            return;
        const name = nameField.text.trim();
        question._leave();
        question.confirmed(name);
    }

    modal: true
    dim: true
    focus: true
    padding: 0
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
    parent: _overlay ?? host
    anchors.centerIn: parent
    width: Math.min(440, parent && parent.width > 0 ? Math.max(280, parent.width - 2 * Metrics.pageMargin) : 440)
    height: Math.min(card.implicitHeight, parent && parent.height > 0 ? Math.max(180, parent.height - 2 * Metrics.pageMargin) : card.implicitHeight)

    onOpened: {
        if (question.asksName) {
            FocusReason.give(nameField, question._focusReason);
            nameField.selectAll();
        } else {
            FocusReason.give(card, question._focusReason);
        }
        // A press outside closes the dialog with the pointer.
        question._focusReason = Qt.OtherFocusReason;
    }
    onClosed: {
        const target = question._opener;
        question._opener = null;
        if (target && target.visible && target.enabled)
            FocusReason.give(target, question._focusReason);
    }
    onVisibleChanged: PlacementWindow.holdHistoryInput(question.host, question, visible)
    Component.onDestruction: PlacementWindow.holdHistoryInput(question.host, question, false)

    background: Item {}

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    contentItem: DialogCard {
        id: card

        width: question.width
        rejectText: PlacementI18n.i18n("Cancel")
        acceptEnabled: !question.asksName || question.nameUsable(nameField.text)
        onAccepted: question._confirm()
        onRejected: question._leave()

        Style.TextField {
            id: nameField

            objectName: "libraryQuestionName"
            width: parent.width
            visible: question.asksName
            placeholderText: question.nameLabel
            Accessible.name: question.nameLabel
            Keys.onReturnPressed: event => {
                event.accepted = true;
                if (!event.isAutoRepeat)
                    question._confirm();
            }
            Keys.onEnterPressed: event => {
                event.accepted = true;
                if (!event.isAutoRepeat)
                    question._confirm();
            }
        }
    }
}
