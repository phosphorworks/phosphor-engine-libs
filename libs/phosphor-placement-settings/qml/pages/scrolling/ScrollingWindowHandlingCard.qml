// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Scrolling Window Handling section shared by Scrolling > Window and the
// simple Scrolling page.
SettingSection {
    id: card

    required property QtObject controller
    property Item scroller: null

    readonly property string searchAnchor: "scrollingWindowHandling"
    readonly property QtObject _values: card.controller ? card.controller.values : null
    readonly property bool _hasStandaloneScrollingModule: Boolean(card.controller && card.controller.hasStandaloneScrollingModule)
    readonly property var _newWindowPlacementOptions: card.controller ? card.controller.options("scrollingNewWindowPlacement") : []
    readonly property var _stickyOptions: card.controller ? card.controller.options("scrollingStickyWindows") : []
    property int _rev: 0

    objectName: "sectionScrollingWindowHandling"
    text: PlacementI18n.i18n("Window handling")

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

    component ChoiceRow: SettingRow {
        id: choiceRow

        required property string anchor
        required property var optionsModel
        property string accessibleName: ""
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

    component IntPercentRow: SettingRow {
        id: percentRow

        required property string anchor
        property string accessibleName: ""

        readonly property string searchAnchor: percentRow.anchor
        readonly property var meta: card._meta(percentRow.anchor)
        readonly property int minVal: Math.round(Number(percentRow.meta.minimum ?? 1))
        readonly property int maxVal: Math.round(Number(percentRow.meta.maximum ?? 50))

        objectName: "row_" + percentRow.anchor
        modified: card._isModified(percentRow.anchor)
        onReset: card._reset(percentRow.anchor)

        Component.onCompleted: {
            if (card.scroller)
                card.scroller.registerSearchAnchor(percentRow.searchAnchor, percentRow);
        }
        Component.onDestruction: {
            if (card.scroller)
                card.scroller.unregisterSearchAnchor(percentRow.searchAnchor, percentRow);
        }

        Style.Slider {
            id: percentSlider

            objectName: percentRow.anchor + "Slider"
            from: percentRow.minVal
            to: percentRow.maxVal
            stepSize: 1
            decimals: 0
            suffix: PlacementI18n.i18nc("percent unit", "%")
            Accessible.name: percentRow.accessibleName !== "" ? percentRow.accessibleName : percentRow.text
            onMoved: card._setValue(percentRow.anchor, Math.round(value))

            Binding {
                target: percentSlider
                property: "value"
                value: card._intValue(percentRow.anchor, percentRow.minVal)
                when: !percentSlider.pressed
                restoreMode: Binding.RestoreNone
            }
        }
    }

    SettingGroup {
        width: parent.width

        ChoiceRow {
            anchor: "scrollingNewWindowPlacement"
            text: PlacementI18n.i18n("New window placement")
            accessibleName: PlacementI18n.i18n("New window placement")
            optionsModel: card._newWindowPlacementOptions
        }

        SwitchRow {
            anchor: "scrollingGroupSameAppAsTabs"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Group windows of the same application as tabs")
            accessibleName: PlacementI18n.i18n("Group windows of the same application as tabs")
        }

        SwitchRow {
            anchor: "scrollingSmartGaps"
            text: PlacementI18n.i18n("Smart gaps")
            accessibleName: PlacementI18n.i18n("Smart gaps")
        }

        SwitchRow {
            anchor: "scrollingRespectMinimumSize"
            text: PlacementI18n.i18n("Respect minimum size")
            accessibleName: PlacementI18n.i18n("Respect window minimum size")
        }

        SwitchRow {
            anchor: "scrollingCenterShortColumns"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Center short columns")
            accessibleName: PlacementI18n.i18n("Center short columns")
        }

        SwitchRow {
            anchor: "scrollingRestoreStripsOnLogin"
            text: PlacementI18n.i18n("Restore columns on login")
            accessibleName: PlacementI18n.i18n("Restore columns on login")
        }

        SwitchRow {
            anchor: "scrollingRestoreFloatedOnLogin"
            text: PlacementI18n.i18n("Restore floated windows to their previous position and size")
            accessibleName: PlacementI18n.i18n("Restore floated windows to their previous position and size")
        }

        SwitchRow {
            anchor: "scrollingKeepFloatingAbove"
            text: PlacementI18n.i18n("Keep floating windows above")
            accessibleName: PlacementI18n.i18n("Keep floating windows above")
        }

        ChoiceRow {
            anchor: "scrollingStickyWindows"
            text: PlacementI18n.i18n("Sticky windows")
            accessibleName: PlacementI18n.i18n("Sticky window handling")
            optionsModel: card._stickyOptions
        }

        IntPercentRow {
            anchor: "scrollingColumnWidthStep"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Width adjustment step")
            accessibleName: PlacementI18n.i18n("Column width adjustment step")
        }

        IntPercentRow {
            anchor: "scrollingWindowHeightStep"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("Height adjustment step")
            accessibleName: PlacementI18n.i18n("Window height adjustment step")
        }

        IntPercentRow {
            anchor: "scrollingViewScrollStep"
            visible: !card._hasStandaloneScrollingModule
            text: PlacementI18n.i18n("View scroll step")
            accessibleName: PlacementI18n.i18n("View scroll step")
        }
    }
}
