// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief A question before a step that the user cannot undo.
 *
 * Return and Escape take the safe answer, which is Cancel. Set `overlayParent`
 * to the overlay of the window, because a page can exist before its window.
 */
T.Popup {
    id: question

    property Item overlayParent: null
    property alias title: card.title
    property alias text: card.text
    property alias acceptText: card.acceptText

    signal accepted

    modal: true
    dim: true
    focus: true
    padding: 0
    margins: Metrics.space8
    closePolicy: T.Popup.CloseOnEscape
    anchors.centerIn: parent
    width: Math.min(card.implicitWidth, parent ? Math.max(0, parent.width - 2 * margins) : card.implicitWidth)
    height: card.implicitHeight

    Binding {
        target: question
        property: "parent"
        value: question.overlayParent
        when: question.overlayParent !== null
        restoreMode: Binding.RestoreNone
    }

    onOpened: card.forceActiveFocus()

    background: Item {}

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    contentItem: DialogCard {
        id: card

        width: question.width
        rejectText: PlacementI18n.i18n("Cancel")
        defaultAnswer: "reject"
        onAccepted: {
            if (!question.opened)
                return;
            question.close();
            question.accepted();
        }
        onRejected: question.close()
    }
}
