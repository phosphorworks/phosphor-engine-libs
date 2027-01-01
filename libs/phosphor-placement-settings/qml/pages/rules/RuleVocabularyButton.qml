// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design

/**
 * @brief Combo-styled trigger button backed by a searchable two-column grouped
 *        RuleVocabularyPicker popup.
 *
 * Exposes `model`, `currentIndex`, `displayText`, `popup`, `contentItem`, and
 * `activated(index)` for drop-in ergonomics wherever a long categorized
 * dropdown would otherwise be hard to scan.
 */
T.AbstractButton {
    id: control

    /// Sorted list of `{ id, name, category, categoryOrder, description?, dimmed?, dimReason? }`.
    property var model: []
    /// Selected index into `model`, or -1 when placeholder / missing.
    property int currentIndex: -1
    /// Text shown inside the trigger button.
    property string displayText: ""
    /// True when showing a muted placeholder instead of a real selection.
    property bool placeholderActive: false
    /// Placeholder text for the picker's search field.
    property string searchPlaceholder: ""
    /// Empty-search message for the picker.
    property string emptyText: ""
    /// Preferred width of the grouped popup.
    property real popupWidth: 540
    /// The grouped searchable popup.
    readonly property alias popup: vocabPopup

    /// Emitted when an item is chosen from the popup (or invoked programmatically).
    signal activated(int index)

    function _indexForId(id: string): int {
        const list = control.model || [];
        for (let i = 0; i < list.length; ++i) {
            if (list[i] && String(list[i].id || "") === id)
                return i;
        }
        return -1;
    }

    implicitWidth: Math.max(120, labelText.implicitWidth + Metrics.space12 + Metrics.space32)
    implicitHeight: Metrics.controlHeight
    hoverEnabled: true
    activeFocusOnTab: true
    focusPolicy: Qt.StrongFocus
    leftPadding: Metrics.space12
    rightPadding: Metrics.space32

    Accessible.role: Accessible.ComboBox
    Accessible.name: control.displayText

    onClicked: {
        if (vocabPopup.visible)
            vocabPopup.close();
        else
            vocabPopup.openAt(control);
    }

    Keys.onPressed: event => {
        if (event.isAutoRepeat)
            return;
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Down) {
            event.accepted = true;
            if (!vocabPopup.visible)
                vocabPopup.openAt(control);
        }
    }

    background: Rectangle {
        radius: Metrics.radiusControl
        color: (control.enabled && control.hovered) || vocabPopup.visible ? Theme.track : Theme.field

        Behavior on color {
            Tint {}
        }

        FocusRing {
            target: control
            around: parent.radius
        }

        Icon {
            anchors.right: parent.right
            anchors.rightMargin: Metrics.space10
            anchors.verticalCenter: parent.verticalCenter
            name: "chevronDown"
            size: Metrics.iconSmall
            color: Theme.muted
            rotation: vocabPopup.visible ? 180 : 0

            Behavior on rotation {
                FlowSpring {}
            }
        }
    }

    contentItem: Text {
        id: labelText

        text: control.displayText
        textFormat: Text.PlainText
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightStrong
        color: control.placeholderActive ? Theme.muted : Theme.text
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }

    RuleVocabularyPicker {
        id: vocabPopup

        anchorItem: control
        items: control.model
        selectedId: (control.currentIndex >= 0 && control.model && control.currentIndex < control.model.length) ? String(control.model[control.currentIndex].id || "") : ""
        searchPlaceholder: control.searchPlaceholder
        emptyText: control.emptyText
        preferredWidth: control.popupWidth
        onPicked: itemId => {
            const idx = control._indexForId(itemId);
            if (idx >= 0)
                control.activated(idx);
        }
    }
}
