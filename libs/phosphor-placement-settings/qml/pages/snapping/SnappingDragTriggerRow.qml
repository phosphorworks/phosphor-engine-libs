// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import org.phosphor.placementsettings

// Drag-activation trigger row shared by Snapping > Overlay > Behavior and
// Snapping > General (SimpleOnly). When "Activate on every drag" is enabled,
// the triggers invert to hide the overlay and one slot is reserved for the
// AlwaysActive sentinel.
SettingRow {
    id: triggerRow

    required property QtObject controller
    required property bool alwaysActive
    property Item scroller: null
    property string searchAnchor: ""
    property string activeTitle: PlacementI18n.i18n("Hold to deactivate")
    property string inactiveTitle: PlacementI18n.i18n("Hold to activate")
    property string activeDescription: PlacementI18n.i18n("Hold a modifier or mouse button while dragging to hide the zone overlay. Esc still cancels the drag entirely.")
    property string inactiveDescription: PlacementI18n.i18n("Hold a modifier or mouse button to show zones while dragging")

    property int _capturingIndex: -1
    property int _capturedMask: 0
    property bool _capturingNew: false
    property bool _nonModifierPressed: false
    property Item _returnFocusTarget: null

    readonly property int _modifierFilter: Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier
    readonly property Item _overlay: T.Overlay.overlay
    readonly property QtObject _triggersPart: triggerRow.controller && triggerRow.controller.parts ? triggerRow.controller.parts.triggers : null
    readonly property var _triggers: triggerRow._triggersPart ? triggerRow._triggersPart.dragActivationTriggers : []
    readonly property var _defaultTriggers: triggerRow._triggersPart ? triggerRow._triggersPart.defaultDragActivationTriggers : []
    readonly property int _maxTriggers: triggerRow.alwaysActive ? 3 : 4
    readonly property var _triggerLabels: {
        const out = [];
        for (let i = 0; i < triggerRow._triggers.length; ++i)
            out.push(triggerRow._labelsForEntry(triggerRow._triggers[i]));
        if (triggerRow._capturingNew)
            out.push([]);
        return out;
    }

    objectName: triggerRow.searchAnchor !== "" ? "row_" + triggerRow.searchAnchor : "row_dragTriggers"
    text: triggerRow.alwaysActive ? triggerRow.activeTitle : triggerRow.inactiveTitle
    modified: !triggerRow._triggersEqual(triggerRow._triggers, triggerRow._defaultTriggers)
    Accessible.description: triggerRow.alwaysActive ? triggerRow.activeDescription : triggerRow.inactiveDescription

    Component.onCompleted: {
        if (triggerRow.scroller && triggerRow.searchAnchor !== "")
            triggerRow.scroller.registerSearchAnchor(triggerRow.searchAnchor, triggerRow);
    }
    Component.onDestruction: {
        if (triggerRow.scroller && triggerRow.searchAnchor !== "")
            triggerRow.scroller.unregisterSearchAnchor(triggerRow.searchAnchor, triggerRow);
    }

    onEnabledChanged: {
        if (!enabled && triggerRow._capturingIndex >= 0)
            triggerRow._cancelCapture();
    }
    onVisibleChanged: {
        if (!visible && triggerRow._capturingIndex >= 0)
            triggerRow._cancelCapture();
    }
    onReset: {
        triggerRow._cancelCapture();
        if (!triggerRow._triggersPart)
            return;
        const copy = [];
        for (let i = 0; i < triggerRow._defaultTriggers.length; ++i) {
            copy.push({
                "modifier": Number(triggerRow._defaultTriggers[i].modifier || 0),
                "mouseButton": Number(triggerRow._defaultTriggers[i].mouseButton || 0)
            });
        }
        triggerRow._triggersPart.dragActivationTriggers = copy;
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

    function _mouseButtonLabel(buttonBit: int): string {
        if (buttonBit === 2)
            return PlacementI18n.i18n("Right");
        if (buttonBit === 4)
            return PlacementI18n.i18n("Middle");
        if (buttonBit === 8)
            return PlacementI18n.i18n("Back");
        if (buttonBit === 16)
            return PlacementI18n.i18n("Forward");
        if (buttonBit === 32)
            return PlacementI18n.i18n("Extra 3");
        if (buttonBit === 64)
            return PlacementI18n.i18n("Extra 4");
        if (buttonBit === 128)
            return PlacementI18n.i18n("Extra 5");
        return "";
    }

    function _labelsForEntry(entry: var): var {
        const mod = Number(entry && entry.modifier ? entry.modifier : 0);
        const btn = Number(entry && entry.mouseButton ? entry.mouseButton : 0);
        const parts = [];
        if ((mod & Qt.MetaModifier) !== 0)
            parts.push(PlacementI18n.i18n("Meta"));
        if ((mod & Qt.ControlModifier) !== 0)
            parts.push(PlacementI18n.i18n("Ctrl"));
        if ((mod & Qt.AltModifier) !== 0)
            parts.push(PlacementI18n.i18n("Alt"));
        if ((mod & Qt.ShiftModifier) !== 0)
            parts.push(PlacementI18n.i18n("Shift"));
        const btnLabel = triggerRow._mouseButtonLabel(btn);
        if (btnLabel !== "")
            parts.push(btnLabel);
        if (parts.length === 0)
            parts.push(PlacementI18n.i18n("None"));
        return parts;
    }

    function _triggersEqual(a: var, b: var): bool {
        if (!a || !b || a.length !== b.length)
            return false;
        for (let i = 0; i < a.length; ++i) {
            if (Number(a[i].modifier || 0) !== Number(b[i].modifier || 0) || Number(a[i].mouseButton || 0) !== Number(b[i].mouseButton || 0))
                return false;
        }
        return true;
    }

    function _startCapture(index: int, isNew: bool): void {
        triggerRow._returnFocusTarget = Window.activeFocusItem ?? dragTriggerList;
        triggerRow._capturedMask = 0;
        triggerRow._nonModifierPressed = false;
        triggerRow._capturingNew = isNew;
        triggerRow._capturingIndex = index;
        capturePopup.open();
    }

    function _cancelCapture(): void {
        const restoreTarget = triggerRow._returnFocusTarget;
        triggerRow._returnFocusTarget = null;
        triggerRow._capturedMask = 0;
        triggerRow._nonModifierPressed = false;
        triggerRow._capturingNew = false;
        triggerRow._capturingIndex = -1;
        if (capturePopup.opened)
            capturePopup.close();
        if (restoreTarget && triggerRow.visible && triggerRow.enabled)
            restoreTarget.forceActiveFocus();
    }

    function _commitCapture(mask: int, mouseButton: int): void {
        const targetIndex = triggerRow._capturingNew ? -1 : triggerRow._capturingIndex;
        triggerRow._cancelCapture();
        if (!triggerRow._triggersPart || (mask === 0 && mouseButton === 0))
            return;
        const next = [];
        for (let i = 0; i < triggerRow._triggers.length; ++i) {
            next.push({
                "modifier": Number(triggerRow._triggers[i].modifier || 0),
                "mouseButton": Number(triggerRow._triggers[i].mouseButton || 0)
            });
        }
        const entry = {
            "modifier": mask,
            "mouseButton": mouseButton
        };
        if (targetIndex >= 0 && targetIndex < next.length)
            next[targetIndex] = entry;
        else if (next.length < triggerRow._maxTriggers)
            next.push(entry);
        else
            return;

        const deduped = [];
        const seen = {};
        for (let j = 0; j < next.length; ++j) {
            const key = next[j].modifier + ":" + next[j].mouseButton;
            if (!seen[key]) {
                seen[key] = true;
                deduped.push(next[j]);
            }
        }
        triggerRow._triggersPart.dragActivationTriggers = deduped;
    }

    function _removeTrigger(index: int): void {
        triggerRow._cancelCapture();
        if (!triggerRow._triggersPart || triggerRow._triggers.length <= 1)
            return;
        const next = [];
        for (let i = 0; i < triggerRow._triggers.length; ++i) {
            if (i !== index) {
                next.push({
                    "modifier": Number(triggerRow._triggers[i].modifier || 0),
                    "mouseButton": Number(triggerRow._triggers[i].mouseButton || 0)
                });
            }
        }
        triggerRow._triggersPart.dragActivationTriggers = next;
    }

    TriggerList {
        id: dragTriggerList

        objectName: "dragTriggerList"
        triggers: triggerRow._triggerLabels
        maximum: triggerRow._maxTriggers
        capturing: triggerRow._capturingIndex
        label: triggerRow.text

        onChangeRequested: index => {
            if (triggerRow._capturingIndex === index)
                triggerRow._cancelCapture();
            else
                triggerRow._startCapture(index, false);
        }

        onAddRequested: triggerRow._startCapture(triggerRow._triggers.length, true)

        onRemoved: index => triggerRow._removeTrigger(index)

        TriggerCaptureHints {
            id: captureHints

            capturing: triggerRow._capturingIndex >= 0
        }
    }

    T.Popup {
        id: capturePopup

        objectName: "dragTriggerCapturePopup"
        parent: triggerRow._overlay ?? triggerRow
        x: 0
        y: 0
        width: parent ? parent.width : triggerRow.width
        height: parent ? parent.height : triggerRow.height
        padding: 0
        modal: true
        dim: false
        focus: true
        closePolicy: T.Popup.NoAutoClose
        background: Item {}

        onVisibleChanged: PlacementWindow.holdHistoryInput(triggerRow, capturePopup, visible)
        onOpened: captureTarget.forceActiveFocus()
        onClosed: {
            if (triggerRow._capturingIndex >= 0)
                triggerRow._cancelCapture();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(triggerRow, capturePopup, false)

        contentItem: FocusScope {
            id: captureTarget

            anchors.fill: parent
            focus: true

            Accessible.role: Accessible.Button
            Accessible.name: PlacementI18n.i18n("Press modifier keys or a mouse button for %1", triggerRow.text)
            Accessible.description: PlacementI18n.i18n("Press Escape or click to cancel")

            onActiveFocusChanged: {
                if (!activeFocus && triggerRow._capturingIndex >= 0 && capturePopup.opened)
                    triggerRow._cancelCapture();
            }

            Keys.onPressed: event => {
                if (triggerRow._capturingIndex < 0)
                    return;
                if (event.key === Qt.Key_Escape) {
                    triggerRow._cancelCapture();
                    event.accepted = true;
                    return;
                }
                const keyBit = triggerRow._modifierBitForKey(event.key);
                if (keyBit === 0) {
                    triggerRow._nonModifierPressed = true;
                    triggerRow._capturedMask = 0;
                    event.accepted = true;
                    return;
                }
                if (!triggerRow._nonModifierPressed) {
                    const mask = (event.modifiers & triggerRow._modifierFilter) | keyBit;
                    triggerRow._capturedMask |= mask;
                }
                event.accepted = true;
            }

            Keys.onReleased: event => {
                if (triggerRow._capturingIndex < 0)
                    return;
                const releasedBit = triggerRow._modifierBitForKey(event.key);
                const remaining = (event.modifiers & triggerRow._modifierFilter) & ~releasedBit;
                if (remaining === 0) {
                    if (triggerRow._nonModifierPressed) {
                        triggerRow._nonModifierPressed = false;
                        triggerRow._capturedMask = 0;
                    } else if (triggerRow._capturedMask !== 0) {
                        triggerRow._commitCapture(triggerRow._capturedMask, 0);
                    }
                    event.accepted = true;
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onPressed: mouse => {
                    if (triggerRow._capturingIndex < 0)
                        return;
                    if (mouse.button === Qt.LeftButton) {
                        triggerRow._cancelCapture();
                        mouse.accepted = true;
                        return;
                    }
                    if (triggerRow._nonModifierPressed) {
                        mouse.accepted = true;
                        return;
                    }
                    const bit = Number(mouse.button);
                    if (bit < 2 || bit > 128) {
                        captureHints.refuse();
                        mouse.accepted = true;
                        return;
                    }
                    const mask = (mouse.modifiers & triggerRow._modifierFilter) | triggerRow._capturedMask;
                    triggerRow._commitCapture(mask, bit);
                    mouse.accepted = true;
                }
            }
        }
    }
}
