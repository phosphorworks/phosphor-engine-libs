// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Scrolling drag re-insert Triggers section. The trigger list and its derived
// always-re-insert switch go through controller.parts.triggers
// (ScrollingTriggers) because the AlwaysActive sentinel lives inside the
// stored list.
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "scrollingTriggers"
    readonly property QtObject _values: card.controller ? card.controller.values : null
    readonly property QtObject _triggersPart: card.controller && card.controller.parts ? card.controller.parts.triggers : null
    readonly property bool _hasStandaloneScrollingModule: Boolean(card.controller && card.controller.hasStandaloneScrollingModule)
    readonly property Item _overlay: T.Overlay.overlay
    readonly property int _modifierFilter: Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier

    property int _rev: 0
    property bool _syncingSpinBoxes: false
    property int _capturingIndex: -1
    property int _capturedMask: 0
    property bool _capturingNew: false
    property bool _nonModifierPressed: false
    property Item _returnFocusTarget: null

    readonly property bool _alwaysReinsert: card._triggersPart ? Boolean(card._triggersPart.alwaysReinsertIntoStrip) : false
    readonly property var _triggers: card._triggersPart ? card._triggersPart.scrollingDragInsertTriggers : []
    readonly property var _defaultTriggers: card._triggersPart ? card._triggersPart.defaultScrollingDragInsertTriggers : []
    readonly property int _maxTriggers: card._alwaysReinsert ? 3 : 4
    readonly property bool _toggleMode: card._boolValue("scrollingTriggersToggleMode")
    readonly property var _triggerLabels: {
        const out = [];
        for (let i = 0; i < card._triggers.length; ++i)
            out.push(card._labelsForEntry(card._triggers[i]));
        if (card._capturingNew)
            out.push([]);
        return out;
    }

    objectName: "sectionScrollingTriggers"
    text: PlacementI18n.i18n("Triggers")

    Component.onCompleted: {
        if (card.scroller)
            card.scroller.registerSearchAnchor(card.searchAnchor, card);
    }
    Component.onDestruction: {
        if (card.scroller)
            card.scroller.unregisterSearchAnchor(card.searchAnchor, card);
    }

    onEnabledChanged: {
        if (!enabled && card._capturingIndex >= 0)
            card._cancelCapture();
    }
    onVisibleChanged: {
        if (!visible && card._capturingIndex >= 0)
            card._cancelCapture();
    }

    function _meta(anchor: string): var {
        return card.controller ? card.controller.meta(anchor) : ({});
    }

    function _boolValue(anchor: string): bool {
        void card._rev;
        return card._values ? Boolean(card._values[anchor]) : false;
    }

    function _intValue(anchor: string, fallback: int): int {
        void card._rev;
        if (!card._values || card._values[anchor] === undefined)
            return fallback;
        const n = Number(card._values[anchor]);
        return isFinite(n) ? Math.round(n) : fallback;
    }

    function _isModified(anchor: string): bool {
        void card._rev;
        if (!card.controller || !card._values)
            return false;
        const meta = card.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = card._values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _setValue(anchor: string, value: var): void {
        if (card._values)
            card._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (card.controller)
            card.controller.resetAnchors([anchor]);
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

    function _appendMouseButtonLabels(buttonMask: int, parts: var): void {
        const table = [
            {
                "bit": 2,
                "label": PlacementI18n.i18n("Right")
            },
            {
                "bit": 4,
                "label": PlacementI18n.i18n("Middle")
            },
            {
                "bit": 8,
                "label": PlacementI18n.i18n("Back")
            },
            {
                "bit": 16,
                "label": PlacementI18n.i18n("Forward")
            },
            {
                "bit": 32,
                "label": PlacementI18n.i18n("Extra 3")
            },
            {
                "bit": 64,
                "label": PlacementI18n.i18n("Extra 4")
            },
            {
                "bit": 128,
                "label": PlacementI18n.i18n("Extra 5")
            }
        ];
        for (let i = 0; i < table.length; ++i) {
            if ((buttonMask & table[i].bit) !== 0)
                parts.push(table[i].label);
        }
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
        card._appendMouseButtonLabels(btn, parts);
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

    function _restoreCaptureFocus(restoreTarget: var): void {
        if (!card || !card.visible || !card.enabled)
            return;
        if (restoreTarget && restoreTarget.parent && restoreTarget.visible && restoreTarget.enabled) {
            restoreTarget.forceActiveFocus(Qt.OtherFocusReason);
            return;
        }
        if (alwaysReinsertSwitch.visible && alwaysReinsertSwitch.enabled)
            alwaysReinsertSwitch.forceActiveFocus(Qt.OtherFocusReason);
    }

    function _closeCaptureState(): var {
        const restoreTarget = card._returnFocusTarget;
        card._returnFocusTarget = null;
        card._capturedMask = 0;
        card._nonModifierPressed = false;
        card._capturingNew = false;
        card._capturingIndex = -1;
        if (capturePopup.opened)
            capturePopup.close();
        return restoreTarget;
    }

    function _startCapture(index: int, isNew: bool): void {
        card._returnFocusTarget = Window.activeFocusItem ?? alwaysReinsertSwitch;
        card._capturedMask = 0;
        card._nonModifierPressed = false;
        card._capturingNew = isNew;
        card._capturingIndex = index;
        capturePopup.open();
    }

    function _cancelCapture(): void {
        const restoreTarget = card._closeCaptureState();
        card._restoreCaptureFocus(restoreTarget);
    }

    function _commitCapture(mask: int, mouseButton: int): void {
        if (!capturePopup.opened)
            return;
        const targetIndex = card._capturingNew ? -1 : card._capturingIndex;
        const restoreTarget = card._closeCaptureState();
        if (!card._triggersPart || (mask === 0 && mouseButton === 0)) {
            card._restoreCaptureFocus(restoreTarget);
            return;
        }
        const next = [];
        for (let i = 0; i < card._triggers.length; ++i) {
            next.push({
                "modifier": Number(card._triggers[i].modifier || 0),
                "mouseButton": Number(card._triggers[i].mouseButton || 0)
            });
        }
        const entry = {
            "modifier": mask,
            "mouseButton": mouseButton
        };
        if (targetIndex >= 0 && targetIndex < next.length)
            next[targetIndex] = entry;
        else if (next.length < card._maxTriggers)
            next.push(entry);
        else {
            card._restoreCaptureFocus(restoreTarget);
            return;
        }

        const deduped = [];
        const seen = {};
        for (let j = 0; j < next.length; ++j) {
            const key = next[j].modifier + ":" + next[j].mouseButton;
            if (!seen[key]) {
                seen[key] = true;
                deduped.push(next[j]);
            }
        }
        card._triggersPart.scrollingDragInsertTriggers = deduped;
        Qt.callLater(() => {
            if (card)
                card._restoreCaptureFocus(restoreTarget);
        });
    }

    function _removeTrigger(index: int): void {
        card._cancelCapture();
        if (!card._triggersPart || card._triggers.length <= 1)
            return;
        const next = [];
        for (let i = 0; i < card._triggers.length; ++i) {
            if (i !== index) {
                next.push({
                    "modifier": Number(card._triggers[i].modifier || 0),
                    "mouseButton": Number(card._triggers[i].mouseButton || 0)
                });
            }
        }
        card._triggersPart.scrollingDragInsertTriggers = next;
    }

    function _parseUnitSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int, unitText: string): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        const unit = unitText.toLowerCase();
        const cleaned = unit !== "" && trimmed.toLowerCase().endsWith(unit) ? trimmed.slice(0, trimmed.length - unit.length).trim() : trimmed;
        try {
            const parsed = Number.fromLocaleString(locale, cleaned);
            if (isFinite(parsed))
                return Math.max(minVal, Math.min(maxVal, Math.round(parsed)));
        } catch (e) {}
        return fallback;
    }

    function _syncSpinEditor(spin: var, targetValue: int): void {
        if (!spin)
            return;
        try {
            card._syncingSpinBoxes = true;
            spin.focus = false;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
        } finally {
            card._syncingSpinBoxes = false;
        }
    }

    function _clearSpinFocus(spin: var): void {
        if (!spin)
            return;
        try {
            card._syncingSpinBoxes = true;
            spin.focus = false;
        } finally {
            card._syncingSpinBoxes = false;
        }
    }

    Connections {
        target: card.controller

        function onChanged(): void {
            card._rev = card._rev + 1;
        }
    }

    SettingGroup {
        width: parent.width

        SettingRow {
            id: alwaysReinsertRow

            readonly property string searchAnchor: "scrollingAlwaysReinsertOnDrag"

            objectName: "row_scrollingAlwaysReinsertOnDrag"
            text: PlacementI18n.i18n("Always re-insert on drag")
            modified: card._alwaysReinsert
            Accessible.description: PlacementI18n.i18n("Dragged windows re-insert into the scroll strip at the cursor position without requiring a modifier key or mouse button. The trigger below then floats the window instead.")
            onReset: {
                if (card._triggersPart)
                    card._triggersPart.alwaysReinsertIntoStrip = false;
            }

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, alwaysReinsertRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, alwaysReinsertRow);
            }

            Style.Switch {
                id: alwaysReinsertSwitch

                objectName: "scrollingAlwaysReinsertOnDragSwitch"
                Accessible.name: PlacementI18n.i18n("Always re-insert into strip on drag")
                onToggled: {
                    if (card._triggersPart)
                        card._triggersPart.alwaysReinsertIntoStrip = checked;
                }

                Binding {
                    target: alwaysReinsertSwitch
                    property: "checked"
                    value: card._alwaysReinsert
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SettingRow {
            id: holdToReinsertRow

            readonly property string searchAnchor: "scrollingHoldToReinsert"

            objectName: "row_scrollingHoldToReinsert"
            text: card._alwaysReinsert ? PlacementI18n.i18n("Hold to float instead") : PlacementI18n.i18n("Hold to re-insert into strip")
            modified: !card._triggersEqual(card._triggers, card._defaultTriggers)
            Accessible.description: card._alwaysReinsert ? PlacementI18n.i18n("Hold a modifier or mouse button while dragging a window to float it instead of re-inserting it into the strip.") : PlacementI18n.i18n("Hold a modifier or mouse button while dragging a window to insert it into the strip under the cursor. It becomes a new column, or stacks into the column it lands on.")
            onReset: {
                card._cancelCapture();
                if (!card._triggersPart)
                    return;
                const copy = [];
                for (let i = 0; i < card._defaultTriggers.length; ++i) {
                    copy.push({
                        "modifier": Number(card._defaultTriggers[i].modifier || 0),
                        "mouseButton": Number(card._defaultTriggers[i].mouseButton || 0)
                    });
                }
                card._triggersPart.scrollingDragInsertTriggers = copy;
            }

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, holdToReinsertRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, holdToReinsertRow);
            }

            TriggerList {
                id: dragTriggerList

                objectName: "scrollingDragTriggerList"
                triggers: card._triggerLabels
                maximum: card._maxTriggers
                capturing: card._capturingIndex
                label: holdToReinsertRow.text

                onChangeRequested: index => {
                    if (card._capturingIndex === index)
                        card._cancelCapture();
                    else
                        card._startCapture(index, false);
                }

                onAddRequested: card._startCapture(card._triggers.length, true)

                onRemoved: index => card._removeTrigger(index)

                TriggerCaptureHints {
                    id: captureHints

                    capturing: card._capturingIndex >= 0
                }
            }
        }

        SettingRow {
            id: toggleModeRow

            readonly property string searchAnchor: "scrollingTriggersToggleMode"

            objectName: "row_scrollingTriggersToggleMode"
            text: PlacementI18n.i18n("Toggle mode")
            modified: card._isModified(searchAnchor)
            Accessible.description: card._alwaysReinsert ? PlacementI18n.i18n("Tap the trigger once to float the dragged window instead. Tap it again to re-insert it.") : PlacementI18n.i18n("Tap the re-insert trigger once to activate the strip preview. Tap it again to deactivate.")
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, toggleModeRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, toggleModeRow);
            }

            Style.Switch {
                id: insertToggleSwitch

                objectName: "scrollingTriggersToggleModeSwitch"
                Accessible.name: card._alwaysReinsert ? PlacementI18n.i18n("Toggle mode for floating instead of re-inserting") : PlacementI18n.i18n("Toggle mode for re-insert into strip")
                onToggled: card._setValue("scrollingTriggersToggleMode", checked)

                Binding {
                    target: insertToggleSwitch
                    property: "checked"
                    value: card._toggleMode
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SettingRow {
            id: releaseGraceRow

            readonly property string searchAnchor: "scrollingReleaseGracePeriod"
            readonly property var meta: card._meta(searchAnchor)
            readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
            readonly property int maxVal: Math.round(Number(meta.maximum ?? 1000))
            readonly property string unitMs: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")

            objectName: "row_scrollingReleaseGracePeriod"
            enabled: !card._toggleMode
            text: PlacementI18n.i18n("Release grace period")
            modified: card._isModified(searchAnchor)
            onReset: {
                card._clearSpinFocus(releaseGraceSpin);
                card._reset(searchAnchor);
                card._syncSpinEditor(releaseGraceSpin, card._intValue(searchAnchor, releaseGraceRow.minVal));
            }

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, releaseGraceRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, releaseGraceRow);
            }

            Style.SpinBox {
                id: releaseGraceSpin

                objectName: "scrollingReleaseGracePeriodSpin"
                width: 148
                from: releaseGraceRow.minVal
                to: releaseGraceRow.maxVal
                stepSize: 10
                editable: true
                validator: null
                suffix: releaseGraceRow.unitMs
                valueFromText: (text, locale) => card._parseUnitSpin(text, locale, releaseGraceSpin.value, releaseGraceRow.minVal, releaseGraceRow.maxVal, releaseGraceRow.unitMs)
                Accessible.name: card._alwaysReinsert ? PlacementI18n.i18n("Release grace period for floating instead of re-inserting") : PlacementI18n.i18n("Release grace period for re-insert into strip")
                onValueModified: {
                    if (card._syncingSpinBoxes)
                        return;
                    card._setValue("scrollingReleaseGracePeriod", value);
                }

                Binding {
                    target: releaseGraceSpin
                    property: "value"
                    value: card._intValue("scrollingReleaseGracePeriod", releaseGraceRow.minVal)
                    when: !releaseGraceSpin.activeFocus
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SettingRow {
            id: dropSideLinksRow

            readonly property string searchAnchor: "scrollingDropSideLinks"

            objectName: "row_scrollingDropSideLinks"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Link columns on side drop")
            modified: card._isModified(searchAnchor)
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, dropSideLinksRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, dropSideLinksRow);
            }

            Style.Switch {
                id: dropSideLinksSwitch

                objectName: "scrollingDropSideLinksSwitch"
                Accessible.name: PlacementI18n.i18n("Link columns on side drop")
                onToggled: card._setValue("scrollingDropSideLinks", checked)

                Binding {
                    target: dropSideLinksSwitch
                    property: "checked"
                    value: card._boolValue("scrollingDropSideLinks")
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    T.Popup {
        id: capturePopup

        objectName: "scrollingDragTriggerCapturePopup"
        parent: card._overlay ?? card
        x: 0
        y: 0
        width: parent ? parent.width : card.width
        height: parent ? parent.height : card.height
        padding: 0
        modal: true
        dim: false
        focus: true
        closePolicy: T.Popup.NoAutoClose
        background: Item {}

        onVisibleChanged: PlacementWindow.holdHistoryInput(card, capturePopup, visible)
        onOpened: captureTarget.forceActiveFocus()
        onClosed: {
            if (card._capturingIndex >= 0)
                card._cancelCapture();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(card, capturePopup, false)

        contentItem: FocusScope {
            id: captureTarget

            anchors.fill: parent
            focus: true

            Accessible.role: Accessible.Button
            Accessible.name: PlacementI18n.i18n("Press modifier keys or a mouse button for %1", holdToReinsertRow.text)
            Accessible.description: PlacementI18n.i18n("Press Escape or click to cancel")

            onActiveFocusChanged: {
                if (!activeFocus && card._capturingIndex >= 0 && capturePopup.opened)
                    card._cancelCapture();
            }

            Keys.onPressed: event => {
                if (card._capturingIndex < 0)
                    return;
                if (event.isAutoRepeat) {
                    event.accepted = true;
                    return;
                }
                if (event.key === Qt.Key_Escape) {
                    card._cancelCapture();
                    event.accepted = true;
                    return;
                }
                const keyBit = card._modifierBitForKey(event.key);
                if (keyBit === 0) {
                    card._nonModifierPressed = true;
                    card._capturedMask = 0;
                    event.accepted = true;
                    return;
                }
                if (!card._nonModifierPressed) {
                    const mask = (event.modifiers & card._modifierFilter) | keyBit;
                    card._capturedMask |= mask;
                }
                event.accepted = true;
            }

            Keys.onReleased: event => {
                if (card._capturingIndex < 0)
                    return;
                if (event.isAutoRepeat) {
                    event.accepted = true;
                    return;
                }
                const releasedBit = card._modifierBitForKey(event.key);
                const remaining = (event.modifiers & card._modifierFilter) & ~releasedBit;
                if (remaining === 0) {
                    if (card._nonModifierPressed) {
                        card._nonModifierPressed = false;
                        card._capturedMask = 0;
                    } else if (card._capturedMask !== 0) {
                        card._commitCapture(card._capturedMask, 0);
                    }
                    event.accepted = true;
                }
            }

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onPressed: mouse => {
                    if (card._capturingIndex < 0)
                        return;
                    if (mouse.button === Qt.LeftButton) {
                        card._cancelCapture();
                        mouse.accepted = true;
                        return;
                    }
                    if (card._nonModifierPressed) {
                        mouse.accepted = true;
                        return;
                    }
                    const bit = Number(mouse.button);
                    if (bit < 2 || bit > 128) {
                        captureHints.refuse();
                        mouse.accepted = true;
                        return;
                    }
                    const mask = (mouse.modifiers & card._modifierFilter) | card._capturedMask;
                    card._commitCapture(mask, bit);
                    mouse.accepted = true;
                }
            }
        }
    }
}
