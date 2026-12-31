// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Snapping Window Handling section shared by Snapping > Window > Behavior and
// Snapping > General (SimpleOnly).
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "windowHandling"
    readonly property QtObject _values: card.controller ? card.controller.values : null
    readonly property var _overflowOptions: card.controller ? card.controller.options("snappingOverflowBehavior") : []
    readonly property var _stickyOptions: card.controller ? card.controller.options("stickyWindows") : []
    property int _rev: 0

    // SnappingOverflowBehavior::NextDesktop (3) or NextScreenThenDesktop (4).
    readonly property int _overflowBehavior: card._intValue("snappingOverflowBehavior", 0)
    readonly property bool canMoveToDesktop: card._overflowBehavior === 3 || card._overflowBehavior === 4

    objectName: "sectionWindowHandling"
    text: PlacementI18n.i18n("Window handling")

    Component.onCompleted: {
        if (card.scroller)
            card.scroller.registerSearchAnchor(card.searchAnchor, card);
    }
    Component.onDestruction: {
        if (card.scroller)
            card.scroller.unregisterSearchAnchor(card.searchAnchor, card);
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

    Connections {
        target: card.controller

        function onChanged() {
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

    component ChoiceRow: SettingRow {
        id: choiceRow

        required property string anchor
        required property var optionsModel
        property string accessibleName: ""
        property string accessibleDescription: ""
        property int comboWidth: 240
        property int popupMinWidth: 280

        readonly property string searchAnchor: choiceRow.anchor

        objectName: "row_" + choiceRow.anchor
        modified: card._isModified(choiceRow.anchor)
        onReset: card._reset(choiceRow.anchor)

        Component.onCompleted: {
            if (card.scroller)
                card.scroller.registerSearchAnchor(choiceRow.searchAnchor, choiceRow);
        }
        Component.onDestruction: {
            if (card.scroller)
                card.scroller.unregisterSearchAnchor(choiceRow.searchAnchor, choiceRow);
        }

        Style.ComboBox {
            id: rowCombo

            objectName: choiceRow.anchor + "Combo"
            width: choiceRow.comboWidth
            model: choiceRow.optionsModel.map(o => o.text)
            Accessible.name: choiceRow.accessibleName !== "" ? choiceRow.accessibleName : choiceRow.text
            Accessible.description: choiceRow.accessibleDescription
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = card._optionIndex(choiceRow.optionsModel, card._intValue(choiceRow.anchor, 0));
            }
            onActivated: idx => {
                if (idx >= 0 && idx < choiceRow.optionsModel.length)
                    card._setValue(choiceRow.anchor, choiceRow.optionsModel[idx].value);
            }

            Binding {
                target: rowCombo
                property: "currentIndex"
                value: card._optionIndex(choiceRow.optionsModel, card._intValue(choiceRow.anchor, 0))
                when: !rowCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "width"
                value: Math.max(rowCombo.width, choiceRow.popupMinWidth)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "x"
                value: rowCombo.width - rowCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: rowCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }
        }
    }

    SettingGroup {
        width: parent.width

        SwitchRow {
            anchor: "reSnapOnResolutionChange"
            text: PlacementI18n.i18n("Re-snap on resolution change")
            accessibleName: PlacementI18n.i18n("Re-snap on resolution change")
        }

        SwitchRow {
            anchor: "openNewWindowsInLastUsedZone"
            text: PlacementI18n.i18n("Open new windows in the last-used zone")
            accessibleName: PlacementI18n.i18n("Open new windows in the last-used zone")
        }

        SwitchRow {
            anchor: "autoAssignNewWindowsAllLayouts"
            text: PlacementI18n.i18n("Auto-assign new windows for all layouts")
            accessibleName: PlacementI18n.i18n("Auto-assign new windows for all layouts")
        }

        ChoiceRow {
            anchor: "snappingOverflowBehavior"
            text: PlacementI18n.i18n("Overflow behavior")
            accessibleName: PlacementI18n.i18n("Snapping overflow behavior")
            accessibleDescription: PlacementI18n.i18n("Selects what happens to a new window when auto-assign is on and every zone is full.")
            optionsModel: card._overflowOptions
        }

        SwitchRow {
            anchor: "snappingOverflowFollowWindow"
            enabled: card.canMoveToDesktop
            text: PlacementI18n.i18n("Show the moved window")
            accessibleName: PlacementI18n.i18n("Show the moved window")
        }

        SwitchRow {
            anchor: "restoreSizeOnUnsnap"
            text: PlacementI18n.i18n("Restore size on unsnap")
            accessibleName: PlacementI18n.i18n("Restore original size on unsnap")
        }

        SwitchRow {
            anchor: "restoreWindowsToPreviousZone"
            text: PlacementI18n.i18n("Restore windows to their previous zone")
            accessibleName: PlacementI18n.i18n("Restore windows to their previous zone")
        }

        SwitchRow {
            anchor: "restoreUnsnappedWindowsPosition"
            text: PlacementI18n.i18n("Restore unsnapped windows to their previous position and size")
            accessibleName: PlacementI18n.i18n("Restore unsnapped windows to their previous position and size")
        }

        SwitchRow {
            anchor: "keepFloatingAbove"
            text: PlacementI18n.i18n("Keep floating windows above")
            accessibleName: PlacementI18n.i18n("Keep floating windows above")
        }

        SwitchRow {
            anchor: "unfloatToZoneFallback"
            text: PlacementI18n.i18n("Unfloat to a zone when there is no previous zone")
            accessibleName: PlacementI18n.i18n("Unfloat to a zone when there is no previous zone")
        }

        ChoiceRow {
            anchor: "stickyWindows"
            text: PlacementI18n.i18n("Sticky windows")
            accessibleName: PlacementI18n.i18n("Sticky windows")
            optionsModel: card._stickyOptions
        }
    }
}
