// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Tiling > Window: drag re-insert triggers, shared Window Handling section,
// and shared Focus section.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property Item _overlay: T.Overlay.overlay
    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject _triggersPart: root.controller && root.controller.parts ? root.controller.parts.triggers : null
    readonly property int _modifierFilter: Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier

    property int _rev: 0
    property bool _syncingSpinBoxes: false
    property int _capturingIndex: -1
    property int _capturedMask: 0
    property bool _capturingNew: false
    property bool _nonModifierPressed: false
    property Item _returnFocusTarget: null

    readonly property bool _alwaysReinsert: root._triggersPart ? Boolean(root._triggersPart.alwaysReinsertIntoStack) : false
    readonly property bool _triggersToggleMode: root._boolValue("triggersToggleMode")
    readonly property var _triggers: root._triggersPart ? root._triggersPart.autotileDragInsertTriggers : []
    readonly property var _defaultTriggers: root._triggersPart ? root._triggersPart.defaultAutotileDragInsertTriggers : []
    readonly property int _maxTriggers: root._alwaysReinsert ? 3 : 4
    readonly property var _triggerLabels: {
        const out = [];
        for (let i = 0; i < root._triggers.length; ++i)
            out.push(root._labelsForEntry(root._triggers[i]));
        if (root._capturingNew)
            out.push([]);
        return out;
    }

    onVisibleChanged: {
        if (!visible && root._capturingIndex >= 0)
            root._cancelCapture();
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _meta(anchor: string): var {
        return root.controller ? root.controller.meta(anchor) : ({});
    }

    function _boolValue(anchor: string): bool {
        void root._rev;
        return root._values ? Boolean(root._values[anchor]) : false;
    }

    function _intValue(anchor: string, fallback: int): int {
        void root._rev;
        if (!root._values || root._values[anchor] === undefined)
            return fallback;
        const n = Number(root._values[anchor]);
        return isFinite(n) ? Math.round(n) : fallback;
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _setValue(anchor: string, value: var): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _parseUnitSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int, unitText: string): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        const lowerUnit = unitText.toLowerCase();
        const cleaned = lowerUnit.length > 0 && trimmed.toLowerCase().endsWith(lowerUnit) ? trimmed.slice(0, trimmed.length - lowerUnit.length).trim() : trimmed;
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
            root._syncingSpinBoxes = true;
            spin.focus = false;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _clearSpinFocus(spin: var): void {
        if (!spin)
            return;
        try {
            root._syncingSpinBoxes = true;
            spin.focus = false;
        } finally {
            root._syncingSpinBoxes = false;
        }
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
        root._appendMouseButtonLabels(btn, parts);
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
        if (!root.visible)
            return;
        if (restoreTarget && restoreTarget.parent && restoreTarget.visible && restoreTarget.enabled) {
            restoreTarget.forceActiveFocus(Qt.OtherFocusReason);
            return;
        }
        if (alwaysReinsertSwitch.visible && alwaysReinsertSwitch.enabled)
            alwaysReinsertSwitch.forceActiveFocus(Qt.OtherFocusReason);
    }

    function _startCapture(index: int, isNew: bool): void {
        root._returnFocusTarget = Window.activeFocusItem ?? alwaysReinsertSwitch;
        root._capturedMask = 0;
        root._nonModifierPressed = false;
        root._capturingNew = isNew;
        root._capturingIndex = index;
        reinsertCapturePopup.open();
    }

    function _cancelCapture(): void {
        const restoreTarget = root._returnFocusTarget;
        root._returnFocusTarget = null;
        root._capturedMask = 0;
        root._nonModifierPressed = false;
        root._capturingNew = false;
        root._capturingIndex = -1;
        if (reinsertCapturePopup.opened)
            reinsertCapturePopup.close();
        root._restoreCaptureFocus(restoreTarget);
    }

    function _commitCapture(mask: int, mouseButton: int): void {
        const targetIndex = root._capturingNew ? -1 : root._capturingIndex;
        const restoreTarget = root._returnFocusTarget;
        root._returnFocusTarget = null;
        root._capturedMask = 0;
        root._nonModifierPressed = false;
        root._capturingNew = false;
        root._capturingIndex = -1;
        if (reinsertCapturePopup.opened)
            reinsertCapturePopup.close();
        if (!root._triggersPart || (mask === 0 && mouseButton === 0)) {
            root._restoreCaptureFocus(restoreTarget);
            return;
        }
        const next = [];
        for (let i = 0; i < root._triggers.length; ++i) {
            next.push({
                "modifier": Number(root._triggers[i].modifier || 0),
                "mouseButton": Number(root._triggers[i].mouseButton || 0)
            });
        }
        const entry = {
            "modifier": mask,
            "mouseButton": mouseButton
        };
        if (targetIndex >= 0 && targetIndex < next.length)
            next[targetIndex] = entry;
        else if (next.length < root._maxTriggers)
            next.push(entry);
        else {
            root._restoreCaptureFocus(restoreTarget);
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
        root._triggersPart.autotileDragInsertTriggers = deduped;
        root._restoreCaptureFocus(restoreTarget);
    }

    function _removeTrigger(index: int): void {
        root._cancelCapture();
        if (!root._triggersPart || root._triggers.length <= 1)
            return;
        const next = [];
        for (let i = 0; i < root._triggers.length; ++i) {
            if (i !== index) {
                next.push({
                    "modifier": Number(root._triggers[i].modifier || 0),
                    "mouseButton": Number(root._triggers[i].mouseButton || 0)
                });
            }
        }
        root._triggersPart.autotileDragInsertTriggers = next;
    }

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            // ── Triggers ─────────────────────────────────────────────────
            SettingSection {
                id: triggersSection

                readonly property string searchAnchor: "triggers"

                objectName: "sectionTriggers"
                text: PlacementI18n.i18n("Triggers")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, triggersSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, triggersSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: alwaysReinsertRow

                        readonly property string searchAnchor: "alwaysReinsertOnDrag"

                        objectName: "row_alwaysReinsertOnDrag"
                        text: PlacementI18n.i18n("Always re-insert on drag")
                        modified: root._alwaysReinsert
                        onReset: {
                            if (root._triggersPart)
                                root._triggersPart.alwaysReinsertIntoStack = false;
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, alwaysReinsertRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, alwaysReinsertRow)

                        Style.Switch {
                            id: alwaysReinsertSwitch

                            objectName: "alwaysReinsertOnDragSwitch"
                            Accessible.name: PlacementI18n.i18n("Always re-insert into stack on drag")
                            onToggled: {
                                if (root._triggersPart)
                                    root._triggersPart.alwaysReinsertIntoStack = checked;
                            }

                            Binding {
                                target: alwaysReinsertSwitch
                                property: "checked"
                                value: root._alwaysReinsert
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: holdToReinsertRow

                        readonly property string searchAnchor: "holdToReinsert"

                        objectName: "row_holdToReinsert"
                        text: root._alwaysReinsert ? PlacementI18n.i18n("Hold to float instead") : PlacementI18n.i18n("Hold to re-insert into stack")
                        modified: !root._triggersEqual(root._triggers, root._defaultTriggers)
                        onReset: {
                            root._cancelCapture();
                            if (!root._triggersPart)
                                return;
                            const copy = [];
                            for (let i = 0; i < root._defaultTriggers.length; ++i) {
                                copy.push({
                                    "modifier": Number(root._defaultTriggers[i].modifier || 0),
                                    "mouseButton": Number(root._defaultTriggers[i].mouseButton || 0)
                                });
                            }
                            root._triggersPart.autotileDragInsertTriggers = copy;
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, holdToReinsertRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, holdToReinsertRow)

                        TriggerList {
                            id: reinsertTriggerList

                            objectName: "reinsertTriggerList"
                            triggers: root._triggerLabels
                            maximum: root._maxTriggers
                            capturing: root._capturingIndex
                            label: holdToReinsertRow.text

                            onChangeRequested: index => {
                                if (root._capturingIndex === index)
                                    root._cancelCapture();
                                else
                                    root._startCapture(index, false);
                            }

                            onAddRequested: root._startCapture(root._triggers.length, true)

                            onRemoved: index => root._removeTrigger(index)

                            TriggerCaptureHints {
                                id: captureHints

                                capturing: root._capturingIndex >= 0
                            }
                        }
                    }

                    SettingRow {
                        id: triggersToggleModeRow

                        readonly property string searchAnchor: "triggersToggleMode"

                        objectName: "row_triggersToggleMode"
                        text: PlacementI18n.i18n("Toggle mode")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, triggersToggleModeRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, triggersToggleModeRow)

                        Style.Switch {
                            id: insertToggleSwitch

                            objectName: "triggersToggleModeSwitch"
                            Accessible.name: root._alwaysReinsert ? PlacementI18n.i18n("Toggle mode for floating instead of inserting") : PlacementI18n.i18n("Toggle mode for re-insert into stack")
                            onToggled: root._setValue("triggersToggleMode", checked)

                            Binding {
                                target: insertToggleSwitch
                                property: "checked"
                                value: root._triggersToggleMode
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: releaseGraceRow

                        readonly property string searchAnchor: "releaseGracePeriod"
                        readonly property var meta: root._meta(searchAnchor)
                        readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
                        readonly property int maxVal: Math.round(Number(meta.maximum ?? 1000))
                        readonly property string unitMs: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")

                        objectName: "row_releaseGracePeriod"
                        enabled: !root._triggersToggleMode
                        text: PlacementI18n.i18n("Release grace period")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            root._clearSpinFocus(releaseGraceSpin);
                            root._reset(searchAnchor);
                            root._syncSpinEditor(releaseGraceSpin, root._intValue(searchAnchor, releaseGraceRow.minVal));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, releaseGraceRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, releaseGraceRow)

                        Style.SpinBox {
                            id: releaseGraceSpin

                            objectName: "releaseGracePeriodSpin"
                            width: 148
                            from: releaseGraceRow.minVal
                            to: releaseGraceRow.maxVal
                            stepSize: 10
                            editable: true
                            validator: null
                            suffix: releaseGraceRow.unitMs
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, releaseGraceSpin.value, releaseGraceRow.minVal, releaseGraceRow.maxVal, releaseGraceRow.unitMs)
                            Accessible.name: root._alwaysReinsert ? PlacementI18n.i18n("Release grace period for floating instead of inserting") : PlacementI18n.i18n("Release grace period for re-insert into stack")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("releaseGracePeriod", value);
                            }

                            Binding {
                                target: releaseGraceSpin
                                property: "value"
                                value: root._intValue("releaseGracePeriod", releaseGraceRow.minVal)
                                when: !releaseGraceSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Shared Window Handling and Focus sections ────────────────
            TilingWindowHandlingCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            TilingFocusCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }
        }
    }

    T.Popup {
        id: reinsertCapturePopup

        objectName: "reinsertTriggerCapturePopup"
        parent: root._overlay ?? root
        x: 0
        y: 0
        width: parent ? parent.width : root.width
        height: parent ? parent.height : root.height
        padding: 0
        modal: true
        dim: false
        focus: true
        closePolicy: T.Popup.NoAutoClose
        background: Item {}

        onVisibleChanged: PlacementWindow.holdHistoryInput(root, reinsertCapturePopup, visible)
        onOpened: reinsertCaptureTarget.forceActiveFocus()
        onClosed: {
            if (root._capturingIndex >= 0)
                root._cancelCapture();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, reinsertCapturePopup, false)

        contentItem: FocusScope {
            id: reinsertCaptureTarget

            anchors.fill: parent
            focus: true

            Accessible.role: Accessible.Button
            Accessible.name: PlacementI18n.i18n("Press modifier keys or a mouse button for %1", holdToReinsertRow.text)
            Accessible.description: PlacementI18n.i18n("Press Escape or click to cancel")

            onActiveFocusChanged: {
                if (!activeFocus && root._capturingIndex >= 0 && reinsertCapturePopup.opened)
                    root._cancelCapture();
            }

            Keys.onPressed: event => {
                if (root._capturingIndex < 0)
                    return;
                if (event.isAutoRepeat) {
                    event.accepted = true;
                    return;
                }
                if (event.key === Qt.Key_Escape) {
                    root._cancelCapture();
                    event.accepted = true;
                    return;
                }
                const keyBit = root._modifierBitForKey(event.key);
                if (keyBit === 0) {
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
                if (event.isAutoRepeat) {
                    event.accepted = true;
                    return;
                }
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
                    const bit = Number(mouse.button);
                    if (bit < 2 || bit > 128) {
                        captureHints.refuse();
                        mouse.accepted = true;
                        return;
                    }
                    const mask = (mouse.modifiers & root._modifierFilter) | root._capturedMask;
                    root._commitCapture(mask, bit);
                    mouse.accepted = true;
                }
            }
        }
    }
}
