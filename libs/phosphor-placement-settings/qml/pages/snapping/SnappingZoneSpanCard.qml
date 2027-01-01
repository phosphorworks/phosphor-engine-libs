// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Snapping Zone Span section shared by Snapping > Overlay > Behavior and
// Snapping > General (SimpleOnly).
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "zoneSpan"
    readonly property Item _overlay: T.Overlay.overlay
    readonly property QtObject _values: card.controller ? card.controller.values : null
    readonly property QtObject _triggersPart: card.controller && card.controller.parts ? card.controller.parts.triggers : null
    readonly property bool _hasStandaloneSnappingModule: Boolean(card.controller && card.controller.hasStandaloneSnappingModule)
    readonly property int _modifierFilter: Qt.ShiftModifier | Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier

    property int _rev: 0
    property bool _syncingSpinBoxes: false
    property int _capturingIndex: -1
    property int _capturedMask: 0
    property bool _capturingNew: false
    property bool _nonModifierPressed: false
    property Item _returnFocusTarget: null

    readonly property bool _zoneSpanOn: card._boolValue("zoneSpan")
    readonly property bool _toggleModeOn: card._boolValue("zoneSpanToggleMode")
    readonly property var _spanTriggers: card._triggersPart ? card._triggersPart.zoneSpanTriggers : []
    readonly property var _defaultSpanTriggers: card._triggersPart ? card._triggersPart.defaultZoneSpanTriggers : []
    readonly property var _spanTriggerLabels: {
        const out = [];
        for (let i = 0; i < card._spanTriggers.length; ++i)
            out.push(card._labelsForEntry(card._spanTriggers[i]));
        if (card._capturingNew)
            out.push([]);
        return out;
    }

    objectName: "sectionZoneSpan"
    text: PlacementI18n.i18n("Zone span")
    active: card._zoneSpanOn

    trailing: Style.Switch {
        id: zoneSpanSwitch

        objectName: "zoneSpanSwitch"
        visible: !card._hasStandaloneSnappingModule
        width: visible ? implicitWidth : 0
        height: visible ? implicitHeight : 0
        Accessible.name: PlacementI18n.i18n("Zone span")
        onToggled: card._setValue("zoneSpan", checked)

        Binding {
            target: zoneSpanSwitch
            property: "checked"
            value: card._zoneSpanOn
            restoreMode: Binding.RestoreNone
        }
    }

    Component.onCompleted: {
        if (card.scroller)
            card.scroller.registerSearchAnchor(card.searchAnchor, card);
    }
    Component.onDestruction: {
        if (card.scroller)
            card.scroller.unregisterSearchAnchor(card.searchAnchor, card);
    }

    on_ZoneSpanOnChanged: {
        if (!card._zoneSpanOn && card._capturingIndex >= 0)
            card._cancelCapture();
    }
    on_HasStandaloneSnappingModuleChanged: {
        if (card._hasStandaloneSnappingModule && card._capturingIndex >= 0)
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
            card._syncingSpinBoxes = true;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
            spin.focus = false;
        } finally {
            card._syncingSpinBoxes = false;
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
        const btnLabel = card._mouseButtonLabel(btn);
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
        card._returnFocusTarget = Window.activeFocusItem ?? spanTriggerList;
        card._capturedMask = 0;
        card._nonModifierPressed = false;
        card._capturingNew = isNew;
        card._capturingIndex = index;
        spanCapturePopup.open();
    }

    function _cancelCapture(): void {
        const restoreTarget = card._returnFocusTarget;
        card._returnFocusTarget = null;
        card._capturedMask = 0;
        card._nonModifierPressed = false;
        card._capturingNew = false;
        card._capturingIndex = -1;
        if (spanCapturePopup.opened)
            spanCapturePopup.close();
        if (restoreTarget && card.visible && card._zoneSpanOn && !card._hasStandaloneSnappingModule && restoreTarget.visible)
            restoreTarget.forceActiveFocus();
    }

    function _commitCapture(mask: int, mouseButton: int): void {
        const targetIndex = card._capturingNew ? -1 : card._capturingIndex;
        card._cancelCapture();
        if (!card._triggersPart || (mask === 0 && mouseButton === 0))
            return;
        const next = [];
        for (let i = 0; i < card._spanTriggers.length; ++i) {
            next.push({
                "modifier": Number(card._spanTriggers[i].modifier || 0),
                "mouseButton": Number(card._spanTriggers[i].mouseButton || 0)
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
        card._triggersPart.zoneSpanTriggers = deduped;
    }

    function _removeSpanTrigger(index: int): void {
        card._cancelCapture();
        if (!card._triggersPart || card._spanTriggers.length <= 1)
            return;
        const next = [];
        for (let i = 0; i < card._spanTriggers.length; ++i) {
            if (i !== index) {
                next.push({
                    "modifier": Number(card._spanTriggers[i].modifier || 0),
                    "mouseButton": Number(card._spanTriggers[i].mouseButton || 0)
                });
            }
        }
        card._triggersPart.zoneSpanTriggers = next;
    }

    Connections {
        target: card.controller

        function onChanged() {
            card._rev = card._rev + 1;
        }
    }

    SettingGroup {
        width: parent.width

        SettingRow {
            id: spanModifierRow

            readonly property string searchAnchor: "spanModifier"

            objectName: "row_spanModifier"
            visible: !card._hasStandaloneSnappingModule
            text: PlacementI18n.i18n("Span modifier")
            modified: !card._triggersEqual(card._spanTriggers, card._defaultSpanTriggers)
            onReset: {
                card._cancelCapture();
                if (!card._triggersPart)
                    return;
                const copy = [];
                for (let i = 0; i < card._defaultSpanTriggers.length; ++i) {
                    copy.push({
                        "modifier": Number(card._defaultSpanTriggers[i].modifier || 0),
                        "mouseButton": Number(card._defaultSpanTriggers[i].mouseButton || 0)
                    });
                }
                card._triggersPart.zoneSpanTriggers = copy;
            }

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, spanModifierRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, spanModifierRow);
            }

            TriggerList {
                id: spanTriggerList

                objectName: "zoneSpanTriggerList"
                triggers: card._spanTriggerLabels
                maximum: 4
                capturing: card._capturingIndex
                label: PlacementI18n.i18n("Span modifier")

                onChangeRequested: index => {
                    if (card._capturingIndex === index)
                        card._cancelCapture();
                    else
                        card._startCapture(index, false);
                }

                onAddRequested: card._startCapture(card._spanTriggers.length, true)

                onRemoved: index => card._removeSpanTrigger(index)

                TriggerCaptureHints {
                    id: captureHints

                    capturing: card._capturingIndex >= 0
                }
            }
        }

        SettingRow {
            id: spanToggleModeRow

            readonly property string searchAnchor: "zoneSpanToggleMode"

            objectName: "row_zoneSpanToggleMode"
            visible: !card._hasStandaloneSnappingModule
            text: PlacementI18n.i18n("Toggle mode")
            modified: card._isModified(searchAnchor)
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, spanToggleModeRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, spanToggleModeRow);
            }

            Style.Switch {
                id: spanToggleSwitch

                objectName: "zoneSpanToggleModeSwitch"
                Accessible.name: PlacementI18n.i18n("Zone span toggle mode")
                onToggled: card._setValue("zoneSpanToggleMode", checked)

                Binding {
                    target: spanToggleSwitch
                    property: "checked"
                    value: card._toggleModeOn
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SettingRow {
            id: spanGraceRow

            readonly property string searchAnchor: "zoneSpanReleaseGracePeriod"
            readonly property var meta: card._meta(searchAnchor)
            readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
            readonly property int maxVal: Math.round(Number(meta.maximum ?? 1000))
            readonly property string unitMs: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")

            objectName: "row_zoneSpanReleaseGracePeriod"
            enabled: !card._toggleModeOn
            text: PlacementI18n.i18n("Release grace period")
            modified: card._isModified(searchAnchor)
            onReset: {
                card._reset(searchAnchor);
                card._syncSpinEditor(spanGraceSpin, card._intValue(searchAnchor, spanGraceRow.minVal));
            }

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, spanGraceRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, spanGraceRow);
            }

            Style.SpinBox {
                id: spanGraceSpin

                objectName: "zoneSpanReleaseGracePeriodSpin"
                width: 148
                from: spanGraceRow.minVal
                to: spanGraceRow.maxVal
                stepSize: 10
                editable: true
                validator: null
                suffix: spanGraceRow.unitMs
                valueFromText: (text, locale) => card._parseUnitSpin(text, locale, spanGraceSpin.value, spanGraceRow.minVal, spanGraceRow.maxVal, spanGraceRow.unitMs)
                Accessible.name: PlacementI18n.i18n("Zone span release grace period")
                onValueModified: {
                    if (card._syncingSpinBoxes)
                        return;
                    card._setValue("zoneSpanReleaseGracePeriod", value);
                }

                Binding {
                    target: spanGraceSpin
                    property: "value"
                    value: card._intValue("zoneSpanReleaseGracePeriod", spanGraceRow.minVal)
                    when: !spanGraceSpin.activeFocus
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        SettingRow {
            id: edgeThresholdRow

            readonly property string searchAnchor: "edgeThreshold"
            readonly property var meta: card._meta(searchAnchor)
            readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
            readonly property int maxVal: Math.round(Number(meta.maximum ?? 500))
            readonly property string unitPx: PlacementI18n.i18nc("pixel unit", "px")

            objectName: "row_edgeThreshold"
            visible: !card._hasStandaloneSnappingModule
            text: PlacementI18n.i18n("Edge threshold")
            modified: card._isModified(searchAnchor)
            onReset: {
                card._reset(searchAnchor);
                card._syncSpinEditor(edgeThresholdSpin, card._intValue(searchAnchor, edgeThresholdRow.minVal));
            }

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, edgeThresholdRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, edgeThresholdRow);
            }

            Style.SpinBox {
                id: edgeThresholdSpin

                objectName: "edgeThresholdSpin"
                width: 148
                from: edgeThresholdRow.minVal
                to: edgeThresholdRow.maxVal
                stepSize: 1
                editable: true
                validator: null
                suffix: edgeThresholdRow.unitPx
                valueFromText: (text, locale) => card._parseUnitSpin(text, locale, edgeThresholdSpin.value, edgeThresholdRow.minVal, edgeThresholdRow.maxVal, edgeThresholdRow.unitPx)
                Accessible.name: PlacementI18n.i18n("Edge threshold")
                onValueModified: {
                    if (card._syncingSpinBoxes)
                        return;
                    card._setValue("edgeThreshold", value);
                }

                Binding {
                    target: edgeThresholdSpin
                    property: "value"
                    value: card._intValue("edgeThreshold", edgeThresholdRow.minVal)
                    when: !edgeThresholdSpin.activeFocus
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    T.Popup {
        id: spanCapturePopup

        objectName: "zoneSpanTriggerCapturePopup"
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

        onVisibleChanged: PlacementWindow.holdHistoryInput(card, spanCapturePopup, visible)
        onOpened: spanCaptureTarget.forceActiveFocus()
        onClosed: {
            if (card._capturingIndex >= 0)
                card._cancelCapture();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(card, spanCapturePopup, false)

        contentItem: FocusScope {
            id: spanCaptureTarget

            anchors.fill: parent
            focus: true

            Accessible.role: Accessible.Button
            Accessible.name: PlacementI18n.i18n("Press modifier keys or a mouse button for Span modifier")
            Accessible.description: PlacementI18n.i18n("Press Escape or click to cancel")

            onActiveFocusChanged: {
                if (!activeFocus && card._capturingIndex >= 0 && spanCapturePopup.opened)
                    card._cancelCapture();
            }

            Keys.onPressed: event => {
                if (card._capturingIndex < 0)
                    return;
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
