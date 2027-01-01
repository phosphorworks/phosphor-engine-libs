// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Edge auto-scroll during a drag re-insert.
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "scrollingDragScroll"
    readonly property QtObject _values: card.controller ? card.controller.values : null
    readonly property bool _hasStandaloneScrollingModule: Boolean(card.controller && card.controller.hasStandaloneScrollingModule)
    property int _rev: 0
    property bool _syncingSpinBoxes: false

    readonly property bool _enabled: card._boolValue("scrollingDragScroll")

    objectName: "sectionScrollingDragScroll"
    visible: !card._hasStandaloneScrollingModule
    text: PlacementI18n.i18n("Edge auto-scroll")
    active: card._enabled

    trailing: Style.Switch {
        id: dragScrollSwitch

        objectName: "scrollingDragScrollSwitch"
        Accessible.name: PlacementI18n.i18n("Edge auto-scroll")
        onToggled: card._setValue("scrollingDragScroll", checked)

        Binding {
            target: dragScrollSwitch
            property: "checked"
            value: card._enabled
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
        return Math.abs(Number(card._values[anchor]) - Number(meta.defaultValue)) > 0.0001;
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

    component UnitSpinRow: SettingRow {
        id: spinRow

        required property string anchor
        required property string unitText
        property int step: 1
        property string accessibleName: ""

        readonly property string searchAnchor: spinRow.anchor
        readonly property var meta: card._meta(spinRow.anchor)
        readonly property int minVal: Math.round(Number(spinRow.meta.minimum ?? 0))
        readonly property int maxVal: Math.round(Number(spinRow.meta.maximum ?? 10000))

        objectName: "row_" + spinRow.anchor
        modified: card._isModified(spinRow.anchor)
        onReset: {
            card._clearSpinFocus(rowSpin);
            card._reset(spinRow.anchor);
            card._syncSpinEditor(rowSpin, card._intValue(spinRow.anchor, spinRow.minVal));
        }

        Component.onCompleted: {
            if (card.scroller)
                card.scroller.registerSearchAnchor(spinRow.searchAnchor, spinRow);
        }
        Component.onDestruction: {
            if (card.scroller)
                card.scroller.unregisterSearchAnchor(spinRow.searchAnchor, spinRow);
        }

        Style.SpinBox {
            id: rowSpin

            objectName: spinRow.anchor + "Spin"
            width: 152
            from: spinRow.minVal
            to: spinRow.maxVal
            stepSize: spinRow.step
            editable: true
            validator: null
            suffix: spinRow.unitText
            valueFromText: (text, locale) => card._parseUnitSpin(text, locale, rowSpin.value, spinRow.minVal, spinRow.maxVal, spinRow.unitText)
            Accessible.name: spinRow.accessibleName !== "" ? spinRow.accessibleName : spinRow.text
            onValueModified: {
                if (card._syncingSpinBoxes)
                    return;
                card._setValue(spinRow.anchor, value);
            }

            Binding {
                target: rowSpin
                property: "value"
                value: card._intValue(spinRow.anchor, spinRow.minVal)
                when: !rowSpin.activeFocus
                restoreMode: Binding.RestoreNone
            }
        }
    }

    SettingGroup {
        width: parent.width

        UnitSpinRow {
            anchor: "scrollingDragScrollTriggerWidth"
            text: PlacementI18n.i18n("Trigger width")
            accessibleName: PlacementI18n.i18n("Edge auto-scroll trigger width")
            unitText: PlacementI18n.i18nc("pixel unit", "px")
            step: 5
        }

        UnitSpinRow {
            anchor: "scrollingDragScrollDelayMs"
            text: PlacementI18n.i18n("Start delay")
            accessibleName: PlacementI18n.i18n("Edge auto-scroll start delay")
            unitText: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")
            step: 10
        }

        UnitSpinRow {
            anchor: "scrollingDragScrollMaxSpeed"
            text: PlacementI18n.i18n("Maximum speed")
            accessibleName: PlacementI18n.i18n("Edge auto-scroll maximum speed")
            unitText: PlacementI18n.i18nc("pixels per second unit suffix in a spin box", "px/s")
            step: 50
        }
    }
}
