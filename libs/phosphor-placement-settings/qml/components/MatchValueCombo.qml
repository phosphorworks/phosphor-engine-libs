// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import "../js/MatchWireValue.js" as MatchWireValue

/**
 * @brief The dropdown a rule condition uses when its value is picked from a
 *        list: a monitor, an activity, a desktop, a layout, a window type, a
 *        placement mode, an orientation, an aspect ratio or a color scheme.
 *
 * The host passes the list as `model` (an array of JS objects), names the
 * label and value keys with `textRole` / `valueRole`, and binds `value` to the
 * stored wire value. The selection is DERIVED from `value` by walking the
 * model, never stored, so the combo follows an external edit and a list that
 * republishes under it. A stored value the list does not hold (an unplugged
 * monitor, a deleted layout, a token from a newer build) is shown raw rather
 * than as a blank combo, and an unset one shows `placeholderText`.
 *
 * String values match ignoring case, as the rule engine's Equals does, so a
 * hand-edited id in another case still selects its entry (MatchWireValue.same).
 * That is why this is a condition control: the action editors match exactly,
 * because whatever applies an action looks its value up exactly. `picked(value)`
 * fires only when the user picks a value other than the stored one.
 */
Style.ComboBox {
    id: combo

    /// The stored wire value. Unset is undefined, null or "".
    property var value
    /// Shown while no value is set.
    property string placeholderText

    signal picked(var value)

    readonly property bool _hasValue: combo.value !== undefined && combo.value !== null && combo.value !== ""

    function _matchedIndex(): int {
        const items = combo.model || [];
        for (let i = 0; i < items.length; ++i) {
            const entry = items[i];
            if (!entry)
                continue;
            const candidate = (combo.valueRole && typeof entry === "object") ? entry[combo.valueRole] : entry;
            if (MatchWireValue.same(candidate, combo.value))
                return i;
        }
        return -1;
    }

    function _labelForEntry(entry: var): string {
        if (entry === undefined || entry === null)
            return "";
        if (combo.textRole && typeof entry === "object")
            return String(entry[combo.textRole] ?? "");
        return String(entry);
    }

    function _valueForEntry(entry: var): var {
        if (entry === undefined || entry === null)
            return undefined;
        if (combo.valueRole && typeof entry === "object")
            return entry[combo.valueRole];
        return entry;
    }

    readonly property string _selectedLabel: {
        const items = combo.model || [];
        if (combo.currentIndex >= 0 && combo.currentIndex < items.length)
            return combo._labelForEntry(items[combo.currentIndex]);
        return "";
    }

    displayText: combo.currentIndex >= 0 ? combo._selectedLabel : (combo._hasValue ? String(combo.value) : combo.placeholderText)

    onModelChanged: {
        if (!popup.visible)
            currentIndex = combo._matchedIndex();
    }

    onActivated: index => {
        const items = combo.model || [];
        if (index < 0 || index >= items.length)
            return;
        const chosen = combo._valueForEntry(items[index]);
        if (!MatchWireValue.same(chosen, combo.value))
            combo.picked(chosen);
    }

    Binding {
        target: combo
        property: "currentIndex"
        value: combo._matchedIndex()
        when: !combo.popup.visible
        restoreMode: Binding.RestoreNone
    }

    Binding {
        target: combo.popup
        property: "width"
        value: {
            const winW = combo.Window.window ? combo.Window.window.width : 0;
            const preferred = Math.max(combo.width, 280);
            return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
        }
        restoreMode: Binding.RestoreNone
    }

    Binding {
        target: combo.popup
        property: "leftMargin"
        value: Metrics.space8
        restoreMode: Binding.RestoreNone
    }

    Binding {
        target: combo.popup
        property: "rightMargin"
        value: Metrics.space8
        restoreMode: Binding.RestoreNone
    }

    contentItem: Text {
        text: combo.displayText
        textFormat: Text.PlainText
        font: combo.font
        color: (combo.currentIndex < 0 && !combo._hasValue) ? Theme.muted : Theme.text
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }

    delegate: Style.ItemDelegate {
        required property var modelData
        required property int index

        width: ListView.view ? ListView.view.width : combo.popup.width
        text: combo._labelForEntry(modelData)
        font.pixelSize: combo.font.pixelSize
        highlighted: combo.highlightedIndex === index
    }
}
