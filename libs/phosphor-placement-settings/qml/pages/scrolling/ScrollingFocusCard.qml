// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Scrolling Focus and view section shared by Scrolling > Window and the simple
// Scrolling page.
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "scrollingFocus"
    readonly property QtObject _values: card.controller ? card.controller.values : null
    readonly property QtObject _triggersPart: card.controller && card.controller.parts ? card.controller.parts.triggers : null
    readonly property bool _hasStandaloneScrollingModule: Boolean(card.controller && card.controller.hasStandaloneScrollingModule)
    readonly property Item _overlay: T.Overlay.overlay
    readonly property var _centerColumnOptions: card.controller ? card.controller.options("centerFocusedColumn") : []
    readonly property int _modifierFilter: Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier

    property int _rev: 0

    readonly property bool _focusFollowsMouse: card._boolValue("scrollingFocusFollowsMouse")
    readonly property bool _wheelEnabled: card._boolValue("wheelFocusEnabled")
    readonly property bool _wheelTriggersCollide: card._triggersPart ? Boolean(card._triggersPart.wheelTriggersCollide) : false

    objectName: "sectionScrollingFocus"
    text: card._hasStandaloneScrollingModule ? PlacementI18n.i18n("Focus") : PlacementI18n.i18n("Focus and view")

    Component.onCompleted: {
        if (card.scroller)
            card.scroller.registerSearchAnchor(card.searchAnchor, card);
    }
    Component.onDestruction: {
        if (card.scroller)
            card.scroller.unregisterSearchAnchor(card.searchAnchor, card);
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

    function _optionIndex(options: var, value: var): int {
        if (!options || options.length === 0)
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === value)
                return i;
        }
        return 0;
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

    Connections {
        target: card.controller

        function onChanged(): void {
            card._rev = card._rev + 1;
        }
    }

    component SwitchRow: SettingRow {
        id: switchRow

        required property string anchor
        property string accessibleName: ""

        readonly property string searchAnchor: switchRow.anchor

        objectName: "row_" + switchRow.anchor
        modified: card._isModified(switchRow.anchor)
        onReset: card._reset(switchRow.anchor)

        Component.onCompleted: {
            if (card.scroller)
                card.scroller.registerSearchAnchor(switchRow.searchAnchor, switchRow);
        }
        Component.onDestruction: {
            if (card.scroller)
                card.scroller.unregisterSearchAnchor(switchRow.searchAnchor, switchRow);
        }

        Style.Switch {
            id: rowSwitch

            objectName: switchRow.anchor + "Switch"
            Accessible.name: switchRow.accessibleName !== "" ? switchRow.accessibleName : switchRow.text
            onToggled: card._setValue(switchRow.anchor, checked)

            Binding {
                target: rowSwitch
                property: "checked"
                value: card._boolValue(switchRow.anchor)
                restoreMode: Binding.RestoreNone
            }
        }
    }

    component WheelTriggerRow: SettingRow {
        id: wheelRow

        required property string anchor
        required property var triggers
        required property var defaultTriggers
        required property var writeTriggers
        property string triggerListObjectName: ""

        readonly property string searchAnchor: wheelRow.anchor

        property int _capturingIndex: -1
        property int _capturedMask: 0
        property bool _capturingNew: false
        property bool _nonModifierPressed: false
        property Item _returnFocusTarget: null

        readonly property var _triggerLabels: {
            const out = [];
            const list = wheelRow.triggers || [];
            for (let i = 0; i < list.length; ++i)
                out.push(card._labelsForEntry(list[i]));
            if (wheelRow._capturingNew)
                out.push([]);
            return out;
        }

        objectName: "row_" + wheelRow.anchor
        modified: !card._triggersEqual(wheelRow.triggers, wheelRow.defaultTriggers)

        Component.onCompleted: {
            if (card.scroller)
                card.scroller.registerSearchAnchor(wheelRow.searchAnchor, wheelRow);
        }
        Component.onDestruction: {
            if (card.scroller)
                card.scroller.unregisterSearchAnchor(wheelRow.searchAnchor, wheelRow);
        }

        onEnabledChanged: {
            if (!enabled && wheelRow._capturingIndex >= 0)
                wheelRow._cancelCapture();
        }
        onVisibleChanged: {
            if (!visible && wheelRow._capturingIndex >= 0)
                wheelRow._cancelCapture();
        }
        onReset: {
            wheelRow._cancelCapture();
            const copy = [];
            const defs = wheelRow.defaultTriggers || [];
            for (let i = 0; i < defs.length; ++i) {
                copy.push({
                    "modifier": Number(defs[i].modifier || 0),
                    "mouseButton": Number(defs[i].mouseButton || 0)
                });
            }
            wheelRow.writeTriggers(copy);
        }

        function _restoreCaptureFocus(restoreTarget: var): void {
            if (!wheelRow || !wheelRow.visible || !wheelRow.enabled)
                return;
            if (restoreTarget && restoreTarget.parent && restoreTarget.visible && restoreTarget.enabled) {
                restoreTarget.forceActiveFocus(Qt.OtherFocusReason);
                return;
            }
            if (centerFocusedColumnCombo.visible && centerFocusedColumnCombo.enabled)
                centerFocusedColumnCombo.forceActiveFocus(Qt.OtherFocusReason);
        }

        function _closeCaptureState(): var {
            const restoreTarget = wheelRow._returnFocusTarget;
            wheelRow._returnFocusTarget = null;
            wheelRow._capturedMask = 0;
            wheelRow._nonModifierPressed = false;
            wheelRow._capturingNew = false;
            wheelRow._capturingIndex = -1;
            if (wheelCapturePopup.opened)
                wheelCapturePopup.close();
            return restoreTarget;
        }

        function _startCapture(index: int, isNew: bool): void {
            wheelRow._returnFocusTarget = Window.activeFocusItem ?? centerFocusedColumnCombo;
            wheelRow._capturedMask = 0;
            wheelRow._nonModifierPressed = false;
            wheelRow._capturingNew = isNew;
            wheelRow._capturingIndex = index;
            wheelCapturePopup.open();
        }

        function _cancelCapture(): void {
            const restoreTarget = wheelRow._closeCaptureState();
            wheelRow._restoreCaptureFocus(restoreTarget);
        }

        function _commitCapture(mask: int, mouseButton: int): void {
            if (!wheelCapturePopup.opened)
                return;
            const targetIndex = wheelRow._capturingNew ? -1 : wheelRow._capturingIndex;
            const restoreTarget = wheelRow._closeCaptureState();
            if (mask === 0 && mouseButton === 0) {
                wheelRow._restoreCaptureFocus(restoreTarget);
                return;
            }
            const current = wheelRow.triggers || [];
            const next = [];
            for (let i = 0; i < current.length; ++i) {
                next.push({
                    "modifier": Number(current[i].modifier || 0),
                    "mouseButton": Number(current[i].mouseButton || 0)
                });
            }
            const entry = {
                "modifier": mask,
                "mouseButton": mouseButton
            };
            if (targetIndex >= 0 && targetIndex < next.length)
                next[targetIndex] = entry;
            else if (next.length < 4)
                next.push(entry);
            else {
                wheelRow._restoreCaptureFocus(restoreTarget);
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
            wheelRow.writeTriggers(deduped);
            Qt.callLater(() => {
                if (wheelRow)
                    wheelRow._restoreCaptureFocus(restoreTarget);
            });
        }

        function _removeTrigger(index: int): void {
            wheelRow._cancelCapture();
            const current = wheelRow.triggers || [];
            if (current.length <= 1)
                return;
            const next = [];
            for (let i = 0; i < current.length; ++i) {
                if (i !== index) {
                    next.push({
                        "modifier": Number(current[i].modifier || 0),
                        "mouseButton": Number(current[i].mouseButton || 0)
                    });
                }
            }
            wheelRow.writeTriggers(next);
        }

        TriggerList {
            id: wheelTriggerList

            objectName: wheelRow.triggerListObjectName !== "" ? wheelRow.triggerListObjectName : (wheelRow.anchor + "List")
            triggers: wheelRow._triggerLabels
            maximum: 4
            capturing: wheelRow._capturingIndex
            label: wheelRow.text

            onChangeRequested: index => {
                if (wheelRow._capturingIndex === index)
                    wheelRow._cancelCapture();
                else
                    wheelRow._startCapture(index, false);
            }

            onAddRequested: wheelRow._startCapture((wheelRow.triggers || []).length, true)

            onRemoved: index => wheelRow._removeTrigger(index)

            TriggerCaptureHints {
                id: captureHints

                capturing: wheelRow._capturingIndex >= 0
            }
        }

        T.Popup {
            id: wheelCapturePopup

            objectName: wheelRow.anchor + "CapturePopup"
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

            onVisibleChanged: PlacementWindow.holdHistoryInput(wheelRow, wheelCapturePopup, visible)
            onOpened: wheelCaptureTarget.forceActiveFocus()
            onClosed: {
                if (wheelRow._capturingIndex >= 0)
                    wheelRow._cancelCapture();
            }
            Component.onDestruction: PlacementWindow.holdHistoryInput(wheelRow, wheelCapturePopup, false)

            contentItem: FocusScope {
                id: wheelCaptureTarget

                anchors.fill: parent
                focus: true

                Accessible.role: Accessible.Button
                Accessible.name: PlacementI18n.i18n("Press modifier keys or a mouse button for %1", wheelRow.text)
                Accessible.description: PlacementI18n.i18n("Press Escape or click to cancel")

                onActiveFocusChanged: {
                    if (!activeFocus && wheelRow._capturingIndex >= 0 && wheelCapturePopup.opened)
                        wheelRow._cancelCapture();
                }

                Keys.onPressed: event => {
                    if (wheelRow._capturingIndex < 0)
                        return;
                    if (event.isAutoRepeat) {
                        event.accepted = true;
                        return;
                    }
                    if (event.key === Qt.Key_Escape) {
                        wheelRow._cancelCapture();
                        event.accepted = true;
                        return;
                    }
                    const keyBit = card._modifierBitForKey(event.key);
                    if (keyBit === 0) {
                        wheelRow._nonModifierPressed = true;
                        wheelRow._capturedMask = 0;
                        event.accepted = true;
                        return;
                    }
                    if (!wheelRow._nonModifierPressed) {
                        const mask = (event.modifiers & card._modifierFilter) | keyBit;
                        wheelRow._capturedMask |= mask;
                    }
                    event.accepted = true;
                }

                Keys.onReleased: event => {
                    if (wheelRow._capturingIndex < 0)
                        return;
                    if (event.isAutoRepeat) {
                        event.accepted = true;
                        return;
                    }
                    const releasedBit = card._modifierBitForKey(event.key);
                    const remaining = (event.modifiers & card._modifierFilter) & ~releasedBit;
                    if (remaining === 0) {
                        if (wheelRow._nonModifierPressed) {
                            wheelRow._nonModifierPressed = false;
                            wheelRow._capturedMask = 0;
                        } else if (wheelRow._capturedMask !== 0) {
                            wheelRow._commitCapture(wheelRow._capturedMask, 0);
                        }
                        event.accepted = true;
                    }
                }

                MouseArea {
                    anchors.fill: parent
                    acceptedButtons: Qt.AllButtons
                    onPressed: mouse => {
                        if (wheelRow._capturingIndex < 0)
                            return;
                        if (mouse.button === Qt.LeftButton) {
                            wheelRow._cancelCapture();
                            mouse.accepted = true;
                            return;
                        }
                        if (wheelRow._nonModifierPressed) {
                            mouse.accepted = true;
                            return;
                        }
                        const bit = Number(mouse.button);
                        if (bit < 2 || bit > 128) {
                            captureHints.refuse();
                            mouse.accepted = true;
                            return;
                        }
                        // Wheel chords are either a modifier combination or a
                        // single mouse button, never both, matching
                        // canonicalWheelTriggerList.
                        wheelRow._commitCapture(0, bit);
                        mouse.accepted = true;
                    }
                }
            }
        }
    }

    SettingGroup {
        width: parent.width

        SettingRow {
            id: centerFocusedColumnRow

            readonly property string searchAnchor: "centerFocusedColumn"

            objectName: "row_centerFocusedColumn"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Center the focused column")
            modified: card._isModified(searchAnchor)
            Accessible.description: PlacementI18n.i18nc("the words Never, Always, and On overflow must match the option labels shown in the picker beside this text", "With Never, the strip stays still until the focused column or its linked group would leave the screen. With Always, the focused column or its fitting linked group parks in the middle. With On overflow, it centers only once the strip runs past the edge of the screen.")
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, centerFocusedColumnRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, centerFocusedColumnRow);
            }

            Style.ComboBox {
                id: centerFocusedColumnCombo

                objectName: "centerFocusedColumnCombo"
                width: 220
                model: card._centerColumnOptions.map(o => o.text)
                Accessible.name: PlacementI18n.i18n("Center the focused column")
                onModelChanged: {
                    if (!popup.visible && count > 0)
                        currentIndex = card._optionIndex(card._centerColumnOptions, card._intValue("centerFocusedColumn", 0));
                }
                onActivated: idx => {
                    if (idx >= 0 && idx < card._centerColumnOptions.length)
                        card._setValue("centerFocusedColumn", card._centerColumnOptions[idx].value);
                }

                Binding {
                    target: centerFocusedColumnCombo
                    property: "currentIndex"
                    value: card._optionIndex(card._centerColumnOptions, card._intValue("centerFocusedColumn", 0))
                    when: !centerFocusedColumnCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: centerFocusedColumnCombo.popup
                    property: "width"
                    value: Math.max(centerFocusedColumnCombo.width, 260)
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: centerFocusedColumnCombo.popup
                    property: "x"
                    value: centerFocusedColumnCombo.width - centerFocusedColumnCombo.popup.width
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: centerFocusedColumnCombo.popup
                    property: "leftMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: centerFocusedColumnCombo.popup
                    property: "rightMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SwitchRow {
            anchor: "alwaysCenterSingleColumn"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Center a lone column")
            accessibleName: PlacementI18n.i18n("Center a lone column")
        }

        SwitchRow {
            anchor: "cropStraddlers"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Crop columns at the screen edge")
            accessibleName: PlacementI18n.i18n("Crop columns at the screen edge")
        }

        SwitchRow {
            anchor: "scrollingFocusNewWindows"
            text: PlacementI18n.i18n("Focus new windows")
            accessibleName: PlacementI18n.i18n("Focus newly opened windows")
        }

        SwitchRow {
            anchor: "scrollingFocusFollowsMouse"
            text: PlacementI18n.i18n("Focus follows mouse")
            accessibleName: PlacementI18n.i18n("Focus follows mouse pointer")
        }

        SettingRow {
            id: maxScrollRow

            readonly property string searchAnchor: "scrollingFocusFollowsMouseMaxScroll"
            readonly property var meta: card._meta(searchAnchor)
            readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
            readonly property int maxVal: Math.round(Number(meta.maximum ?? 100))

            objectName: "row_scrollingFocusFollowsMouseMaxScroll"
            enabled: card._focusFollowsMouse
            text: PlacementI18n.i18n("Limit how far the strip scrolls")
            modified: card._isModified(searchAnchor)
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, maxScrollRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, maxScrollRow);
            }

            Style.Slider {
                id: maxScrollSlider

                objectName: "scrollingFocusFollowsMouseMaxScrollSlider"
                from: maxScrollRow.minVal
                to: maxScrollRow.maxVal
                stepSize: 1
                decimals: 0
                suffix: PlacementI18n.i18nc("percent unit", "%")
                Accessible.name: PlacementI18n.i18n("Limit how far the strip scrolls")
                onMoved: card._setValue("scrollingFocusFollowsMouseMaxScroll", Math.round(value))

                Binding {
                    target: maxScrollSlider
                    property: "value"
                    value: card._intValue("scrollingFocusFollowsMouseMaxScroll", maxScrollRow.maxVal)
                    when: !maxScrollSlider.pressed
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SwitchRow {
            anchor: "wheelFocusEnabled"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Scroll the strip with the mouse wheel")
            accessibleName: PlacementI18n.i18n("Scroll the strip with the mouse wheel")
        }

        InlineMessage {
            objectName: "wheelCollisionMessage"
            width: parent.width
            kind: "warning"
            visible: !card._hasStandaloneScrollingModule && card._wheelTriggersCollide && card._wheelEnabled
            text: PlacementI18n.i18n("Both scroll keys use the same chord, so the view scroll key never runs. Give them different chords to use both.")
        }

        WheelTriggerRow {
            anchor: "wheelFocusTriggers"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Scroll key for column focus")
            enabled: card._wheelEnabled
            triggers: card._triggersPart ? card._triggersPart.scrollingWheelFocusTriggers : []
            defaultTriggers: card._triggersPart ? card._triggersPart.defaultScrollingWheelFocusTriggers : []
            writeTriggers: function (list) {
                if (card._triggersPart)
                    card._triggersPart.scrollingWheelFocusTriggers = list;
            }
        }

        WheelTriggerRow {
            anchor: "wheelViewTriggers"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Scroll key for the view")
            enabled: card._wheelEnabled
            triggers: card._triggersPart ? card._triggersPart.scrollingWheelViewTriggers : []
            defaultTriggers: card._triggersPart ? card._triggersPart.defaultScrollingWheelViewTriggers : []
            writeTriggers: function (list) {
                if (card._triggersPart)
                    card._triggersPart.scrollingWheelViewTriggers = list;
            }
        }

        SwitchRow {
            anchor: "wheelFocusInverted"
            visible: !card._hasStandaloneScrollingModule
            enabled: card._wheelEnabled
            text: PlacementI18n.i18n("Invert wheel direction")
            accessibleName: PlacementI18n.i18n("Invert wheel direction")
        }
    }
}
