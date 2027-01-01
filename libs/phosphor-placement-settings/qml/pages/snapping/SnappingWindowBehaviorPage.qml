// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Snapping > Window > Behavior: Snap Assist picker settings, shared Window
// Handling section, and shared Focus section.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property Item _overlay: T.Overlay.overlay
    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject _triggersPart: root.controller && root.controller.parts ? root.controller.parts.triggers : null
    readonly property bool _hasStandaloneSnappingModule: Boolean(root.controller && root.controller.hasStandaloneSnappingModule)
    readonly property int _modifierFilter: Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier

    property int _rev: 0
    property bool _syncingSpinBoxes: false
    property int _capturingIndex: -1
    property int _capturedMask: 0
    property bool _capturingNew: false
    property bool _nonModifierPressed: false
    property Item _returnFocusTarget: null

    readonly property bool _snapAssistOn: root._boolValue("snapAssist")
    readonly property bool _alwaysShowAfterSnapping: root._boolValue("alwaysShowAfterSnapping")
    readonly property var _snapAssistTriggers: root._triggersPart ? root._triggersPart.snapAssistTriggers : []
    readonly property var _defaultSnapAssistTriggers: root._triggersPart ? root._triggersPart.defaultSnapAssistTriggers : []
    readonly property var _snapAssistTriggerLabels: {
        const out = [];
        for (let i = 0; i < root._snapAssistTriggers.length; ++i)
            out.push(root._labelsForEntry(root._snapAssistTriggers[i]));
        if (root._capturingNew)
            out.push([]);
        return out;
    }

    on_SnapAssistOnChanged: {
        if (!root._snapAssistOn && root._capturingIndex >= 0)
            root._cancelCapture();
    }
    on_AlwaysShowAfterSnappingChanged: {
        if (root._alwaysShowAfterSnapping && root._capturingIndex >= 0)
            root._cancelCapture();
    }
    on_HasStandaloneSnappingModuleChanged: {
        if (root._hasStandaloneSnappingModule && root._capturingIndex >= 0)
            root._cancelCapture();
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
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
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
        const btnLabel = root._mouseButtonLabel(btn);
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
        root._returnFocusTarget = Window.activeFocusItem ?? snapAssistTriggerList;
        root._capturedMask = 0;
        root._nonModifierPressed = false;
        root._capturingNew = isNew;
        root._capturingIndex = index;
        snapAssistCapturePopup.open();
    }

    function _cancelCapture(): void {
        const restoreTarget = root._returnFocusTarget;
        root._returnFocusTarget = null;
        root._capturedMask = 0;
        root._nonModifierPressed = false;
        root._capturingNew = false;
        root._capturingIndex = -1;
        if (snapAssistCapturePopup.opened)
            snapAssistCapturePopup.close();
        if (restoreTarget && root.visible && root._snapAssistOn && !root._alwaysShowAfterSnapping && !root._hasStandaloneSnappingModule && restoreTarget.visible)
            restoreTarget.forceActiveFocus();
    }

    function _commitCapture(mask: int, mouseButton: int): void {
        const targetIndex = root._capturingNew ? -1 : root._capturingIndex;
        root._cancelCapture();
        if (!root._triggersPart || (mask === 0 && mouseButton === 0))
            return;
        const next = [];
        for (let i = 0; i < root._snapAssistTriggers.length; ++i) {
            next.push({
                "modifier": Number(root._snapAssistTriggers[i].modifier || 0),
                "mouseButton": Number(root._snapAssistTriggers[i].mouseButton || 0)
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
        root._triggersPart.snapAssistTriggers = deduped;
    }

    function _removeSnapAssistTrigger(index: int): void {
        root._cancelCapture();
        if (!root._triggersPart || root._snapAssistTriggers.length <= 1)
            return;
        const next = [];
        for (let i = 0; i < root._snapAssistTriggers.length; ++i) {
            if (i !== index) {
                next.push({
                    "modifier": Number(root._snapAssistTriggers[i].modifier || 0),
                    "mouseButton": Number(root._snapAssistTriggers[i].mouseButton || 0)
                });
            }
        }
        root._triggersPart.snapAssistTriggers = next;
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

            // ── Snap Assist ──────────────────────────────────────────────
            SettingSection {
                id: snapAssistSection

                readonly property string searchAnchor: "snapAssist"

                objectName: "sectionSnapAssist"
                text: PlacementI18n.i18n("Snap Assist")
                active: root._snapAssistOn

                trailing: Style.Switch {
                    id: snapAssistSwitch

                    objectName: "snapAssistSwitch"
                    visible: !root._hasStandaloneSnappingModule
                    width: visible ? implicitWidth : 0
                    height: visible ? implicitHeight : 0
                    Accessible.name: PlacementI18n.i18n("Snap Assist")
                    onToggled: root._setValue("snapAssist", checked)

                    Binding {
                        target: snapAssistSwitch
                        property: "checked"
                        value: root._snapAssistOn
                        restoreMode: Binding.RestoreNone
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, snapAssistSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, snapAssistSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: alwaysShowRow

                        readonly property string searchAnchor: "alwaysShowAfterSnapping"

                        objectName: "row_alwaysShowAfterSnapping"
                        visible: !root._hasStandaloneSnappingModule
                        text: PlacementI18n.i18n("Always show after snapping")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, alwaysShowRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, alwaysShowRow)

                        Style.Switch {
                            id: snapAssistAlwaysSwitch

                            objectName: "alwaysShowAfterSnappingSwitch"
                            Accessible.name: PlacementI18n.i18n("Always show after snapping")
                            onToggled: root._setValue("alwaysShowAfterSnapping", checked)

                            Binding {
                                target: snapAssistAlwaysSwitch
                                property: "checked"
                                value: root._alwaysShowAfterSnapping
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: holdToEnableRow

                        readonly property string searchAnchor: "holdToEnable"

                        objectName: "row_holdToEnable"
                        visible: !root._hasStandaloneSnappingModule
                        enabled: !root._alwaysShowAfterSnapping
                        text: PlacementI18n.i18n("Hold to enable")
                        modified: !root._triggersEqual(root._snapAssistTriggers, root._defaultSnapAssistTriggers)
                        onReset: {
                            root._cancelCapture();
                            if (!root._triggersPart)
                                return;
                            const copy = [];
                            for (let i = 0; i < root._defaultSnapAssistTriggers.length; ++i) {
                                copy.push({
                                    "modifier": Number(root._defaultSnapAssistTriggers[i].modifier || 0),
                                    "mouseButton": Number(root._defaultSnapAssistTriggers[i].mouseButton || 0)
                                });
                            }
                            root._triggersPart.snapAssistTriggers = copy;
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, holdToEnableRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, holdToEnableRow)

                        TriggerList {
                            id: snapAssistTriggerList

                            objectName: "snapAssistTriggerList"
                            triggers: root._snapAssistTriggerLabels
                            maximum: 4
                            capturing: root._capturingIndex
                            label: PlacementI18n.i18n("Hold to enable")

                            onChangeRequested: index => {
                                if (root._capturingIndex === index)
                                    root._cancelCapture();
                                else
                                    root._startCapture(index, false);
                            }

                            onAddRequested: root._startCapture(root._snapAssistTriggers.length, true)

                            onRemoved: index => root._removeSnapAssistTrigger(index)

                            TriggerCaptureHints {
                                id: captureHints

                                capturing: root._capturingIndex >= 0
                            }
                        }
                    }

                    SettingRow {
                        id: snapAssistGraceRow

                        readonly property string searchAnchor: "snapAssistReleaseGracePeriod"
                        readonly property var meta: root._meta(searchAnchor)
                        readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
                        readonly property int maxVal: Math.round(Number(meta.maximum ?? 1000))
                        readonly property string unitMs: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")

                        objectName: "row_snapAssistReleaseGracePeriod"
                        enabled: !root._alwaysShowAfterSnapping
                        text: PlacementI18n.i18n("Release grace period")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            root._reset(searchAnchor);
                            root._syncSpinEditor(snapAssistGraceSpin, root._intValue(searchAnchor, snapAssistGraceRow.minVal));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, snapAssistGraceRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, snapAssistGraceRow)

                        Style.SpinBox {
                            id: snapAssistGraceSpin

                            objectName: "snapAssistReleaseGracePeriodSpin"
                            width: 148
                            from: snapAssistGraceRow.minVal
                            to: snapAssistGraceRow.maxVal
                            stepSize: 10
                            editable: true
                            validator: null
                            suffix: snapAssistGraceRow.unitMs
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, snapAssistGraceSpin.value, snapAssistGraceRow.minVal, snapAssistGraceRow.maxVal, snapAssistGraceRow.unitMs)
                            Accessible.name: PlacementI18n.i18n("Release grace period for the snap assist picker")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("snapAssistReleaseGracePeriod", value);
                            }

                            Binding {
                                target: snapAssistGraceSpin
                                property: "value"
                                value: root._intValue("snapAssistReleaseGracePeriod", snapAssistGraceRow.minVal)
                                when: !snapAssistGraceSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Shared Window Handling and Focus sections ────────────────
            SnappingWindowHandlingCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            SnappingFocusCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }
        }
    }

    T.Popup {
        id: snapAssistCapturePopup

        objectName: "snapAssistTriggerCapturePopup"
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

        onVisibleChanged: PlacementWindow.holdHistoryInput(root, snapAssistCapturePopup, visible)
        onOpened: snapAssistCaptureTarget.forceActiveFocus()
        onClosed: {
            if (root._capturingIndex >= 0)
                root._cancelCapture();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, snapAssistCapturePopup, false)

        contentItem: FocusScope {
            id: snapAssistCaptureTarget

            anchors.fill: parent
            focus: true

            Accessible.role: Accessible.Button
            Accessible.name: PlacementI18n.i18n("Press modifier keys or a mouse button for Hold to enable")
            Accessible.description: PlacementI18n.i18n("Press Escape or click to cancel")

            onActiveFocusChanged: {
                if (!activeFocus && root._capturingIndex >= 0 && snapAssistCapturePopup.opened)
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
