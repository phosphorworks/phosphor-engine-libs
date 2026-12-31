// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Drop-target highlight painted while a drag re-insert is armed.
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null
    // Retained as an optional property for caller compatibility; ColorButton
    // hosts its own inline picker popup.
    property var picker: null

    readonly property string searchAnchor: "scrollingDropIndicator"
    readonly property QtObject _values: card.controller ? card.controller.values : null
    property int _rev: 0
    property bool _syncingSpinBoxes: false

    readonly property bool _enabled: card._boolValue("scrollingDropIndicator")

    objectName: "sectionScrollingDropIndicator"
    text: PlacementI18n.i18n("Drop indicator")
    active: card._enabled

    trailing: Style.Switch {
        id: dropIndicatorSwitch

        objectName: "scrollingDropIndicatorSwitch"
        Accessible.name: PlacementI18n.i18n("Drop indicator")
        onToggled: card._setValue("scrollingDropIndicator", checked)

        Binding {
            target: dropIndicatorSwitch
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

    function _stringValue(anchor: string): string {
        void card._rev;
        return card._values ? String(card._values[anchor] ?? "") : "";
    }

    function _percentValue(anchor: string): int {
        void card._rev;
        if (!card._values)
            return 0;
        const n = Number(card._values[anchor] ?? 0);
        return isFinite(n) ? Math.round(n * 100) : 0;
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

    function _toHexArgb(c: color, opaque: bool): string {
        function pad(v: real): string {
            return Math.max(0, Math.min(255, Math.round(v * 255))).toString(16).padStart(2, "0");
        }
        const a = opaque ? "FF" : pad(c.a);
        return ("#" + a + pad(c.r) + pad(c.g) + pad(c.b)).toUpperCase();
    }

    function _parsePxSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        const unit = PlacementI18n.i18nc("pixel unit", "px").toLowerCase();
        const cleaned = trimmed.toLowerCase().endsWith(unit) ? trimmed.slice(0, trimmed.length - unit.length).trim() : trimmed;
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

    component ThemeColorRow: SettingRow {
        id: colorRow

        required property string anchor
        required property color themeColor
        property bool stripAlpha: false
        property string swatchAccessibleName: ""

        readonly property string searchAnchor: colorRow.anchor
        readonly property string _stored: card._stringValue(colorRow.anchor)
        readonly property bool _followsTheme: colorRow._stored === ""

        objectName: "row_" + colorRow.anchor
        modified: !colorRow._followsTheme
        onReset: {
            card._reset(colorRow.anchor);
            swatchButton.forceActiveFocus();
        }

        Component.onCompleted: {
            if (card.scroller)
                card.scroller.registerSearchAnchor(colorRow.searchAnchor, colorRow);
        }
        Component.onDestruction: {
            if (card.scroller)
                card.scroller.unregisterSearchAnchor(colorRow.searchAnchor, colorRow);
        }

        Row {
            spacing: Metrics.space8

            Text {
                anchors.verticalCenter: parent.verticalCenter
                visible: colorRow._followsTheme
                text: PlacementI18n.i18n("Color scheme")
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            ColorButton {
                id: swatchButton

                objectName: colorRow.anchor + "Button"
                anchors.verticalCenter: parent.verticalCenter
                text: colorRow.swatchAccessibleName !== "" ? colorRow.swatchAccessibleName : colorRow.text
                alpha: !colorRow.stripAlpha
                showValue: !colorRow._followsTheme
                onEdited: card._setValue(colorRow.anchor, card._toHexArgb(color, colorRow.stripAlpha))

                Binding {
                    target: swatchButton
                    property: "color"
                    value: colorRow._followsTheme ? colorRow.themeColor : colorRow._stored
                    when: !swatchButton.open
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    component PixelSpinRow: SettingRow {
        id: spinRow

        required property string anchor
        property string accessibleName: ""

        readonly property string searchAnchor: spinRow.anchor
        readonly property var meta: card._meta(spinRow.anchor)
        readonly property int minVal: Math.round(Number(spinRow.meta.minimum ?? 0))
        readonly property int maxVal: Math.round(Number(spinRow.meta.maximum ?? 100))

        objectName: "row_" + spinRow.anchor
        modified: card._isModified(spinRow.anchor)
        onReset: {
            card._clearSpinFocus(pixelSpin);
            card._reset(spinRow.anchor);
            card._syncSpinEditor(pixelSpin, card._intValue(spinRow.anchor, spinRow.minVal));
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
            id: pixelSpin

            objectName: spinRow.anchor + "Spin"
            width: 140
            from: spinRow.minVal
            to: spinRow.maxVal
            editable: true
            validator: null
            suffix: PlacementI18n.i18nc("pixel unit", "px")
            valueFromText: (text, locale) => card._parsePxSpin(text, locale, pixelSpin.value, spinRow.minVal, spinRow.maxVal)
            Accessible.name: spinRow.accessibleName !== "" ? spinRow.accessibleName : spinRow.text
            onValueModified: {
                if (card._syncingSpinBoxes)
                    return;
                card._setValue(spinRow.anchor, value);
            }

            Binding {
                target: pixelSpin
                property: "value"
                value: card._intValue(spinRow.anchor, spinRow.minVal)
                when: !pixelSpin.activeFocus
                restoreMode: Binding.RestoreNone
            }
        }
    }

    SettingGroup {
        width: parent.width

        ThemeColorRow {
            anchor: "scrollingDropIndicatorColor"
            text: PlacementI18n.i18n("Fill color")
            swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Drop indicator fill color")
            stripAlpha: true
            themeColor: PlacementContext.settings ? Qt.rgba(PlacementContext.settings.scrollingDropIndicatorColor.r, PlacementContext.settings.scrollingDropIndicatorColor.g, PlacementContext.settings.scrollingDropIndicatorColor.b, 1) : Theme.accent
        }

        SettingRow {
            id: opacityRow

            readonly property string searchAnchor: "scrollingDropIndicatorOpacity"
            readonly property var meta: card._meta(searchAnchor)

            objectName: "row_scrollingDropIndicatorOpacity"
            text: PlacementI18n.i18n("Fill opacity")
            modified: card._isModified(searchAnchor)
            onReset: card._reset(searchAnchor)

            Component.onCompleted: {
                if (card.scroller)
                    card.scroller.registerSearchAnchor(searchAnchor, opacityRow);
            }
            Component.onDestruction: {
                if (card.scroller)
                    card.scroller.unregisterSearchAnchor(searchAnchor, opacityRow);
            }

            Style.Slider {
                id: opacitySlider

                objectName: "scrollingDropIndicatorOpacitySlider"
                from: Math.round(Number(opacityRow.meta.minimum ?? 0) * 100)
                to: Math.round(Number(opacityRow.meta.maximum ?? 1) * 100)
                stepSize: 1
                decimals: 0
                suffix: PlacementI18n.i18nc("percent unit", "%")
                Accessible.name: PlacementI18n.i18n("Fill opacity")
                onMoved: card._setValue("scrollingDropIndicatorOpacity", Math.round(value) / 100)

                Binding {
                    target: opacitySlider
                    property: "value"
                    value: card._percentValue("scrollingDropIndicatorOpacity")
                    when: !opacitySlider.pressed
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        ThemeColorRow {
            anchor: "scrollingDropIndicatorBorderColor"
            text: PlacementI18n.i18n("Border color")
            swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Drop indicator border color")
            stripAlpha: false
            themeColor: PlacementContext.settings ? PlacementContext.settings.scrollingDropIndicatorBorderColor : Theme.accent
        }

        PixelSpinRow {
            anchor: "scrollingDropIndicatorBorderWidth"
            text: PlacementI18n.i18n("Border width")
            accessibleName: PlacementI18n.i18n("Border width")
        }

        PixelSpinRow {
            anchor: "scrollingDropIndicatorBorderRadius"
            text: PlacementI18n.i18n("Corner radius")
            accessibleName: PlacementI18n.i18n("Corner radius")
        }
    }
}
