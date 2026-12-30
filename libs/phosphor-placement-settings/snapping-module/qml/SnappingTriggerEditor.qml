// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls as QQC2
import Phosphor.Design

// Wraps Phosphor.Design.TriggerList with inline keyboard-modifier and
// mouse-button capture wired to SnappingGeneralController.
Item {
    id: root

    required property QtObject controller
    required property string anchor
    required property string label

    property int _capturingIndex: -1
    property int _capturedMask: 0
    property bool _capturingNew: false
    property bool _nonModifierPressed: false
    property Item _returnFocusTarget: null

    onEnabledChanged: {
        if (!enabled && _capturingIndex >= 0)
            _cancelCapture();
    }
    onVisibleChanged: {
        if (!visible && _capturingIndex >= 0)
            _cancelCapture();
    }

    readonly property int _modifierFilter: Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier
    readonly property Item _overlay: QQC2.Overlay.overlay
    readonly property var _triggers: {
        void (root.controller ? root.controller.revision : 0);
        return root.controller ? root.controller.triggerLabels(root.anchor) : [];
    }
    readonly property var _displayTriggers: {
        const list = Array.from(root._triggers);
        if (root._capturingNew)
            list.push([]);
        return list;
    }

    function _modifierBitForKey(key: int): int {
        if (key === Qt.Key_Shift)
            return Qt.ShiftModifier;
        if (key === Qt.Key_Control)
            return Qt.ControlModifier;
        if (key === Qt.Key_Alt || key === Qt.Key_AltGr)
            return Qt.AltModifier;
        if (key === Qt.Key_Meta || key === Qt.Key_Super_L || key === Qt.Key_Super_R)
            return Qt.MetaModifier;
        return 0;
    }

    function _startCapture(index: int, isNew: bool): void {
        root._returnFocusTarget = Window.activeFocusItem ?? triggerList;
        root._capturedMask = 0;
        root._nonModifierPressed = false;
        root._capturingNew = isNew;
        root._capturingIndex = index;
        capturePopup.open();
    }

    function _cancelCapture(): void {
        const restoreTarget = root._returnFocusTarget;
        root._returnFocusTarget = null;
        root._capturedMask = 0;
        root._nonModifierPressed = false;
        root._capturingNew = false;
        root._capturingIndex = -1;
        if (capturePopup.opened)
            capturePopup.close();
        if (restoreTarget && root.visible && root.enabled)
            restoreTarget.forceActiveFocus();
    }

    function _commitCapture(mask: int, mouseButton: int): void {
        const targetIndex = root._capturingNew ? -1 : root._capturingIndex;
        root._cancelCapture();
        if (!root.controller)
            return;
        if (mask === 0 && mouseButton === 0)
            return;
        root.controller.setTrigger(root.anchor, targetIndex, mask, mouseButton);
    }

    implicitWidth: triggerList.implicitWidth
    implicitHeight: triggerList.implicitHeight

    TriggerList {
        id: triggerList

        triggers: root._displayTriggers
        maximum: root.controller ? root.controller.maxTriggers : 4
        capturing: root._capturingIndex
        label: root.label

        onChangeRequested: index => {
            if (root._capturingIndex === index)
                root._cancelCapture();
            else
                root._startCapture(index, false);
        }

        onAddRequested: {
            root._startCapture(root._triggers.length, true);
        }

        onRemoved: index => {
            root._cancelCapture();
            if (root.controller)
                root.controller.removeTrigger(root.anchor, index);
        }
    }

    // Transparent full-window modal overlay active only while capturing a
    // trigger; captures modifier keys, non-left mouse buttons anywhere in the
    // window, and cancels on Escape or left-click outside.
    QQC2.Popup {
        id: capturePopup

        objectName: "triggerCapturePopup"
        parent: root._overlay ?? root
        x: 0
        y: 0
        width: parent ? parent.width : root.width
        height: parent ? parent.height : root.height
        padding: 0
        modal: true
        dim: false
        focus: true
        closePolicy: QQC2.Popup.NoAutoClose
        background: Item {}

        onOpened: captureTarget.forceActiveFocus()
        onClosed: {
            if (root._capturingIndex >= 0)
                root._cancelCapture();
        }

        contentItem: FocusScope {
            id: captureTarget

            anchors.fill: parent
            focus: true

            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Press modifier keys or a mouse button for %1").arg(root.label)
            Accessible.description: qsTr("Press Escape or click to cancel")

            onActiveFocusChanged: {
                if (!activeFocus && root._capturingIndex >= 0 && capturePopup.opened)
                    root._cancelCapture();
            }

            Keys.onPressed: event => {
                if (root._capturingIndex < 0)
                    return;
                if (event.key === Qt.Key_Escape) {
                    root._cancelCapture();
                    event.accepted = true;
                    return;
                }
                const keyBit = root._modifierBitForKey(event.key);
                if (keyBit === 0) {
                    // Reject plain-key chords such as Ctrl+A so releasing Ctrl
                    // afterwards does not commit a bare modifier trigger.
                    root._nonModifierPressed = true;
                    root._capturedMask = 0;
                    event.accepted = true;
                    return;
                }
                if (!root._nonModifierPressed) {
                    const mask = (event.modifiers & root._modifierFilter) | keyBit;
                    root._capturedMask |= mask;
                }
                event.accepted = true;
            }

            Keys.onReleased: event => {
                if (root._capturingIndex < 0)
                    return;
                const releasedBit = root._modifierBitForKey(event.key);
                const remaining = (event.modifiers & root._modifierFilter) & ~releasedBit;
                if (remaining === 0) {
                    if (root._nonModifierPressed) {
                        root._nonModifierPressed = false;
                        root._capturedMask = 0;
                    } else if (root._capturedMask !== 0) {
                        root._commitCapture(root._capturedMask, 0);
                    }
                    event.accepted = true;
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onPressed: mouse => {
                    if (root._capturingIndex < 0)
                        return;
                    if (mouse.button === Qt.LeftButton) {
                        root._cancelCapture();
                        mouse.accepted = true;
                        return;
                    }
                    if (root._nonModifierPressed) {
                        mouse.accepted = true;
                        return;
                    }
                    const mask = (mouse.modifiers & root._modifierFilter) | root._capturedMask;
                    root._commitCapture(mask, mouse.button);
                    mouse.accepted = true;
                }
            }
        }
    }
}
