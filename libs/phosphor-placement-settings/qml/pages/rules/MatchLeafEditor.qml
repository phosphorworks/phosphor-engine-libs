// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/MatchWireValue.js" as MatchWireValue
import org.phosphor.placementsettings

/**
 * @brief One leaf predicate row: `{ field, op, value }`.
 *
 * The field is a categorized picker and the operator is a dropdown; the value
 * editor is chosen by the field's value kind (see the Loader below): a text
 * field, a number, a switch, or a picker for kinds whose values come from a
 * list. In a narrow row, the value has a line of its own below the dropdowns.
 * Two-way: edits emit `leafChanged(updatedLeaf)`.
 */
GridLayout {
    id: leaf

    /// The leaf JSON object: `{ field: "appId", op: "equals", value: ... }`.
    required property var node
    /// The RuleController: operator lists, value hints and the zone options.
    required property QtObject controller
    /// RulesPage's editor settings surface (`_editorAppSettings`): the screens,
    /// activities, desktops and layouts the pickers list, and the shared
    /// running-windows picker.
    required property QtObject appSettings
    // Each entry carries `{ value, wire, label, valueKind }`.
    required property var fieldOptions
    // Widest operator label across the FULL operator vocabulary, in pixels.
    required property real widestOperatorTextWidth

    readonly property real _fieldWidth: 168
    readonly property real _operatorWidth: Math.max(120, leaf.widestOperatorTextWidth + Metrics.space12 + Metrics.space32 + Metrics.space8)
    readonly property real _valueWidth: 160
    /// True when the row has no room for the dropdowns and the value side by side.
    readonly property bool _narrow: leaf._hasField && leaf.width < Metrics.iconSmall + leaf._fieldWidth + leaf._operatorWidth + leaf._valueWidth + removeConditionButton.implicitWidth + 4 * leaf.columnSpacing

    readonly property var _fieldEntry: leaf._entryForWire(leaf.fieldOptions, leaf.node.field)
    readonly property bool _hasField: leaf.node.field !== undefined && String(leaf.node.field).length > 0
    readonly property var _operatorOptions: leaf._fieldEntry !== undefined ? leaf.controller.operatorsForField(leaf._fieldEntry.value) : []
    readonly property string _valueKind: leaf._fieldEntry !== undefined ? leaf._fieldEntry.valueKind : "string"

    /// Sorted categorized field entries for the field picker combo.
    readonly property var _sortedFieldItems: {
        const list = (leaf.fieldOptions || []).filter(o => o && o.wire);
        const out = list.map(o => ({
                    "id": String(o.wire),
                    "name": String(o.label || o.wire),
                    "category": String(o.category || ""),
                    "categoryOrder": (o.categoryOrder !== undefined && o.categoryOrder !== null && isFinite(Number(o.categoryOrder))) ? Number(o.categoryOrder) : Infinity
                }));
        out.sort((a, b) => {
            if (a.categoryOrder !== b.categoryOrder)
                return a.categoryOrder - b.categoryOrder;
            if (a.category !== b.category)
                return a.category.localeCompare(b.category);
            return a.name.localeCompare(b.name);
        });
        return out;
    }

    /// True when this condition may be removed. False at the ROOT of a match,
    /// where there is no enclosing group to remove it from.
    property bool removable: true
    /// The whole rule's match, so a screen-size condition can name the size of
    /// the monitor the rule pins elsewhere in it.
    property var ruleMatch
    /// Under a Screen width, Screen height or Screen aspect ratio value: the
    /// current device-pixel size and nearest ratio of each monitor the rule
    /// pins (RuleController::screenSizeHint).
    readonly property string _screenSizeHint: {
        const field = leaf.node.field;
        if (field !== "screenWidth" && field !== "screenHeight" && field !== "screenAspectRatio")
            return "";

        if (!leaf.controller || !leaf.appSettings || !leaf.ruleMatch)
            return "";

        return leaf.controller.screenSizeHint(leaf.appSettings.screens || [], leaf.ruleMatch);
    }

    property var _disconnectWindowPicker: null

    signal leafChanged(var updatedLeaf)
    signal removeRequested

    Component.onDestruction: {
        if (leaf._disconnectWindowPicker)
            leaf._disconnectWindowPicker();
    }

    function _entryForWire(options: var, wire: var): var {
        if (!options)
            return undefined;
        for (let i = 0; i < options.length; ++i) {
            if (options[i].wire === wire)
                return options[i];
        }
        return undefined;
    }

    function _indexForWire(options: var, wire: var): int {
        if (!options)
            return -1;
        for (let i = 0; i < options.length; ++i) {
            if (options[i].wire === wire)
                return i;
        }
        return -1;
    }

    function _fieldItemIndex(wire: var): int {
        const target = String(wire ?? "");
        if (target.length === 0)
            return -1;
        const items = leaf._sortedFieldItems;
        for (let i = 0; i < items.length; ++i) {
            if (items[i].id === target)
                return i;
        }
        return -1;
    }

    function _emit(field: var, op: var, value: var): void {
        leaf.leafChanged({
            "field": field,
            "op": op,
            "value": value
        });
    }

    function _fieldIsPickable(wire: var): bool {
        return wire === "appId" || wire === "windowClass" || wire === "desktopFile" || wire === "title";
    }

    function _openWindowPicker(triggerItem: Item): void {
        const picker = leaf.appSettings ? leaf.appSettings.windowPicker : null;
        if (!picker || picker.visible)
            return;

        if (leaf._disconnectWindowPicker)
            leaf._disconnectWindowPicker();

        function cleanup() {
            leaf._disconnectWindowPicker = null;
            if (!picker)
                return;
            picker.picked.disconnect(pickedHandler);
            picker.closed.disconnect(closedHandler);
        }

        function pickedHandler(value) {
            cleanup();
            leaf._emit(leaf.node.field, leaf.node.op, value);
        }

        function closedHandler() {
            cleanup();
        }

        if (triggerItem && picker.focusReturnItem !== undefined)
            picker.focusReturnItem = triggerItem;
        picker.picked.connect(pickedHandler);
        picker.closed.connect(closedHandler);
        leaf._disconnectWindowPicker = cleanup;
        if (leaf.node.field === "appId")
            picker.openForApps();
        else if (leaf.node.field === "desktopFile")
            picker.openForDesktopFiles();
        else if (leaf.node.field === "title")
            picker.openForTitles();
        else
            picker.openForClasses();
    }

    function _pickTooltip(wire: var): string {
        if (wire === "appId")
            return PlacementI18n.i18n("Pick from running applications");

        if (wire === "desktopFile")
            return PlacementI18n.i18n("Pick desktop file from running windows");

        if (wire === "title")
            return PlacementI18n.i18n("Pick title from running windows");

        return PlacementI18n.i18n("Pick from running windows");
    }

    function _parseIntSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        try {
            const parsed = Number.fromLocaleString(locale, trimmed);
            if (isFinite(parsed))
                return Math.max(minVal, Math.min(maxVal, Math.round(parsed)));
        } catch (e) {}
        return fallback;
    }

    function clearEditorFocus(): void {
        if (valueLoader.item && typeof valueLoader.item.clearSpinFocus === "function")
            valueLoader.item.clearSpinFocus();
    }

    columnSpacing: Metrics.space8
    rowSpacing: Metrics.space8

    Item {
        id: fieldInfoIcon

        readonly property string _fieldDesc: leaf._fieldEntry !== undefined ? (leaf._fieldEntry.description || "") : ""

        implicitWidth: Metrics.iconSmall
        implicitHeight: Metrics.iconSmall
        Layout.row: 0
        Layout.column: 0
        Layout.preferredWidth: Metrics.iconSmall
        Layout.preferredHeight: Metrics.iconSmall
        Layout.alignment: Qt.AlignTop
        Layout.topMargin: Math.max(0, (fieldCombo.height - height) / 2)
        Accessible.role: Accessible.StaticText
        Accessible.name: _fieldDesc

        Icon {
            anchors.centerIn: parent
            name: "info"
            size: Metrics.iconSmall
            color: Theme.accent
        }

        HoverHandler {
            id: fieldInfoHover
        }

        Style.ToolTip {
            text: fieldInfoIcon._fieldDesc
            visible: fieldInfoIcon.visible && fieldInfoHover.hovered && fieldInfoIcon._fieldDesc !== ""
            delay: 500
        }
    }

    Style.ComboBox {
        id: fieldCombo

        readonly property string _placeholder: PlacementI18n.i18n("Choose…")
        readonly property int _selectedIdx: leaf._fieldItemIndex(leaf.node.field)

        objectName: "matchFieldCombo"
        Layout.row: 0
        Layout.column: 1
        Layout.alignment: Qt.AlignTop
        // Shorter in a narrow window, so that the row stays in the card.
        Layout.fillWidth: true
        Layout.minimumWidth: 64
        Layout.preferredWidth: leaf._fieldWidth
        Layout.maximumWidth: leaf._fieldWidth
        model: leaf._sortedFieldItems
        displayText: {
            if (_selectedIdx >= 0 && _selectedIdx < leaf._sortedFieldItems.length)
                return leaf._sortedFieldItems[_selectedIdx].name;
            const raw = String(leaf.node.field ?? "");
            if (raw.length > 0)
                return PlacementI18n.i18nc("@info item missing", "(missing: %1)", raw);
            return _placeholder;
        }
        Accessible.name: displayText
        Accessible.description: PlacementI18n.i18n("Match field")
        onModelChanged: {
            if (!popup.visible)
                currentIndex = leaf._fieldItemIndex(leaf.node.field);
        }
        onActivated: index => {
            if (index < 0 || index >= leaf._sortedFieldItems.length)
                return;
            const value = leaf._sortedFieldItems[index].id;
            if (value === leaf.node.field)
                return;

            const newFieldEntry = leaf._entryForWire(leaf.fieldOptions, value);
            const newOps = newFieldEntry !== undefined ? leaf.controller.operatorsForField(newFieldEntry.value) : [];
            let carryOp = leaf.node.op;
            let opStillValid = false;
            for (let i = 0; i < newOps.length; ++i) {
                if (newOps[i].wire === carryOp) {
                    opStillValid = true;
                    break;
                }
            }
            if (!opStillValid)
                carryOp = newOps.length > 0 ? newOps[0].wire : "";

            const newKind = newFieldEntry !== undefined ? newFieldEntry.valueKind : "string";
            const seedValue = newKind === "bool" ? false : (newKind === "number" ? 0 : "");
            leaf.clearEditorFocus();
            leaf._emit(value, carryOp, seedValue);
        }

        Binding {
            target: fieldCombo
            property: "currentIndex"
            value: leaf._fieldItemIndex(leaf.node.field)
            when: !fieldCombo.popup.visible
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: fieldCombo.popup
            property: "width"
            value: {
                const winW = fieldCombo.Window.window ? fieldCombo.Window.window.width : 0;
                const preferred = Math.max(fieldCombo.width, 280);
                return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
            }
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: fieldCombo.popup
            property: "leftMargin"
            value: Metrics.space8
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: fieldCombo.popup
            property: "rightMargin"
            value: Metrics.space8
            restoreMode: Binding.RestoreNone
        }

        contentItem: Text {
            text: fieldCombo.displayText
            textFormat: Text.PlainText
            font: fieldCombo.font
            color: (fieldCombo._selectedIdx < 0 && !leaf._hasField) ? Theme.muted : Theme.text
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }

        delegate: Style.ItemDelegate {
            required property var modelData
            required property int index

            readonly property string _label: modelData.category ? (modelData.category + " / " + modelData.name) : modelData.name

            width: ListView.view ? ListView.view.width : fieldCombo.popup.width
            text: _label
            font.pixelSize: fieldCombo.font.pixelSize
            highlighted: fieldCombo.highlightedIndex === index
        }
    }

    Style.ComboBox {
        id: opCombo

        objectName: "matchOperatorCombo"
        visible: leaf._hasField
        Layout.row: 0
        Layout.column: 2
        Layout.alignment: Qt.AlignTop
        Layout.fillWidth: true
        Layout.minimumWidth: 64
        Layout.preferredWidth: leaf._operatorWidth
        Layout.maximumWidth: leaf._operatorWidth
        model: leaf._operatorOptions
        displayText: {
            const idx = leaf._indexForWire(leaf._operatorOptions, leaf.node.op);
            if (idx >= 0 && idx < leaf._operatorOptions.length)
                return String(leaf._operatorOptions[idx].label || "");
            return String(leaf.node.op ?? "");
        }
        Accessible.name: PlacementI18n.i18n("Match operator")
        onModelChanged: {
            if (!popup.visible)
                currentIndex = leaf._indexForWire(leaf._operatorOptions, leaf.node.op);
        }
        onActivated: index => {
            if (index < 0 || index >= leaf._operatorOptions.length)
                return;
            const chosen = leaf._operatorOptions[index].wire;
            if (chosen !== leaf.node.op)
                leaf._emit(leaf.node.field, chosen, leaf.node.value);
        }

        Binding {
            target: opCombo
            property: "currentIndex"
            value: leaf._indexForWire(leaf._operatorOptions, leaf.node.op)
            when: !opCombo.popup.visible
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: opCombo.popup
            property: "width"
            value: {
                const winW = opCombo.Window.window ? opCombo.Window.window.width : 0;
                const preferred = Math.max(opCombo.width, 200);
                return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
            }
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: opCombo.popup
            property: "leftMargin"
            value: Metrics.space8
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: opCombo.popup
            property: "rightMargin"
            value: Metrics.space8
            restoreMode: Binding.RestoreNone
        }

        delegate: Style.ItemDelegate {
            required property var modelData
            required property int index

            width: ListView.view ? ListView.view.width : opCombo.popup.width
            text: String(modelData.label || "")
            font.pixelSize: opCombo.font.pixelSize
            highlighted: opCombo.highlightedIndex === index
        }
    }

    Loader {
        id: valueLoader

        Layout.row: leaf._narrow ? 1 : 0
        Layout.column: leaf._narrow ? 1 : 3
        Layout.columnSpan: leaf._narrow ? 4 : 1
        Layout.fillWidth: true
        // The rest of the row. A long hint below a value does not make the
        // dropdowns shorter.
        Layout.preferredWidth: leaf._valueWidth
        visible: leaf._hasField
        active: leaf._hasField
        Layout.alignment: leaf._valueKind === "bool" ? Qt.AlignVCenter : Qt.AlignTop
        sourceComponent: {
            if (leaf._valueKind === "bool")
                return boolValueEditor;

            if (leaf._valueKind === "number")
                return numberValueEditor;

            if (leaf._valueKind === "virtualDesktop")
                return virtualDesktopValueEditor;

            if (leaf._valueKind === "screen")
                return screenValueEditor;

            if (leaf._valueKind === "activity")
                return activityValueEditor;

            if (leaf._valueKind === "windowType")
                return windowTypeValueEditor;

            if (leaf._valueKind === "mode")
                return modeValueEditor;

            if (leaf._valueKind === "orientation")
                return orientationValueEditor;

            if (leaf._valueKind === "aspectRatio")
                return aspectRatioValueEditor;

            if (leaf._valueKind === "colorScheme")
                return colorSchemeValueEditor;

            if (leaf._valueKind === "layout")
                return layoutValueEditor;

            if (leaf._valueKind === "zone")
                return zoneValueEditor;

            return stringValueEditor;
        }
    }

    // Keeps the remove button at the end of the first line.
    Item {
        Layout.row: 0
        Layout.column: 3
        Layout.fillWidth: true
        Layout.preferredWidth: 0
        visible: !leaf._hasField || leaf._narrow
    }

    IconButton {
        id: removeConditionButton

        objectName: "removeConditionButton"
        visible: leaf.removable
        iconName: "trash"
        text: PlacementI18n.i18n("Remove this condition")
        Layout.row: 0
        Layout.column: 4
        Layout.alignment: Qt.AlignTop
        onClicked: {
            leaf.clearEditorFocus();
            leaf.removeRequested();
        }

        Style.ToolTip {
            text: PlacementI18n.i18n("Remove condition")
            visible: removeConditionButton.visible && (removeConditionButton.hovered || removeConditionButton.activeFocus)
            delay: 500
        }
    }

    Component {
        id: stringValueEditor

        ColumnLayout {
            id: stringEditorRoot

            spacing: Metrics.space4

            readonly property string _valueHint: leaf.controller ? leaf.controller.matchValueHint(leaf.node.op) : ""

            RowLayout {
                Layout.fillWidth: true
                spacing: Metrics.space6

                Style.TextField {
                    id: stringValueField

                    function _commitText(): void {
                        const stored = leaf.node.value !== undefined ? String(leaf.node.value) : "";
                        if (text !== stored)
                            leaf._emit(leaf.node.field, leaf.node.op, text);
                    }

                    objectName: "matchStringValueField"
                    Accessible.name: PlacementI18n.i18n("Match value")
                    Layout.fillWidth: true
                    placeholderText: PlacementI18n.i18n("Value")
                    onTextEdited: stringValueField._commitText()
                    onEditingFinished: stringValueField._commitText()

                    Binding {
                        target: stringValueField
                        property: "text"
                        value: leaf.node.value !== undefined ? String(leaf.node.value) : ""
                        restoreMode: Binding.RestoreNone
                    }
                }

                IconButton {
                    id: pickWindowButton

                    objectName: "pickWindowButton"
                    Layout.alignment: Qt.AlignVCenter
                    iconName: "window"
                    text: leaf._pickTooltip(leaf.node.field)
                    visible: leaf._fieldIsPickable(leaf.node.field)
                    onClicked: leaf._openWindowPicker(pickWindowButton)

                    Style.ToolTip {
                        text: leaf._pickTooltip(leaf.node.field)
                        visible: pickWindowButton.visible && (pickWindowButton.hovered || pickWindowButton.activeFocus)
                        delay: 500
                    }
                }
            }

            Text {
                Layout.fillWidth: true
                visible: stringEditorRoot._valueHint.length > 0
                text: stringEditorRoot._valueHint
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textCaption
                font.weight: Metrics.weightBody
                color: Theme.muted
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
                Accessible.ignored: true
            }
        }
    }

    Component {
        id: numberValueEditor

        ColumnLayout {
            id: numberEditorRoot

            property bool _syncing: false
            property bool _emitting: false

            function _syncSpin(targetValue: int): void {
                try {
                    numberEditorRoot._syncing = true;
                    numberSpin.focus = false;
                    numberSpin.value = targetValue;
                    if (numberSpin.contentItem && numberSpin.contentItem.text !== undefined) {
                        numberSpin.contentItem.text = numberSpin.textFromValue(targetValue, numberSpin.locale);
                        numberSpin.contentItem.text = Qt.binding(() => numberSpin.displayText);
                    }
                } finally {
                    numberEditorRoot._syncing = false;
                }
            }

            function clearSpinFocus(): void {
                try {
                    numberEditorRoot._syncing = true;
                    numberSpin.focus = false;
                } finally {
                    numberEditorRoot._syncing = false;
                }
            }

            spacing: Metrics.space4

            Connections {
                function onNodeChanged() {
                    if (numberEditorRoot._emitting)
                        return;
                    numberEditorRoot._syncSpin(Math.round(Number(leaf.node.value) || 0));
                }

                target: leaf
            }

            Style.SpinBox {
                id: numberSpin

                readonly property bool _signed: leaf.node.field === "positionX" || leaf.node.field === "positionY"
                readonly property int _minVal: _signed ? -5e+06 : 0
                readonly property int _maxVal: 5e+06

                objectName: "matchNumberValueSpin"
                Layout.fillWidth: true
                from: _minVal
                to: _maxVal
                editable: true
                validator: null
                valueFromText: (text, locale) => leaf._parseIntSpin(text, locale, numberSpin.value, numberSpin._minVal, numberSpin._maxVal)
                Accessible.name: PlacementI18n.i18n("Match value")
                onValueModified: {
                    if (numberEditorRoot._syncing)
                        return;
                    numberEditorRoot._emitting = true;
                    try {
                        leaf._emit(leaf.node.field, leaf.node.op, value);
                    } finally {
                        numberEditorRoot._emitting = false;
                    }
                }

                Binding {
                    target: numberSpin
                    property: "value"
                    value: Math.round(Number(leaf.node.value) || 0)
                    when: !numberSpin.activeFocus
                    restoreMode: Binding.RestoreNone
                }
            }

            Text {
                Layout.fillWidth: true
                visible: text.length > 0
                text: leaf._screenSizeHint
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textCaption
                font.weight: Metrics.weightBody
                color: Theme.muted
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
            }
        }
    }

    Component {
        id: boolValueEditor

        Item {
            implicitHeight: boolToggle.implicitHeight

            Style.Switch {
                id: boolToggle

                objectName: "matchBoolValueSwitch"
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                Accessible.name: PlacementI18n.i18n("Match value")
                text: checked ? PlacementI18n.i18n("On") : PlacementI18n.i18n("Off")
                onToggled: leaf._emit(leaf.node.field, leaf.node.op, checked)

                Binding {
                    target: boolToggle
                    property: "checked"
                    value: leaf.node.value === true
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    Component {
        id: virtualDesktopValueEditor

        MatchValueCombo {
            id: desktopCombo

            readonly property int _count: leaf.appSettings && leaf.appSettings.virtualDesktopCount > 0 ? leaf.appSettings.virtualDesktopCount : 1
            readonly property var _names: (leaf.appSettings && leaf.appSettings.virtualDesktopNames) || []

            model: {
                const items = [];
                for (let i = 1; i <= desktopCombo._count; ++i) {
                    const name = desktopCombo._names.length >= i ? desktopCombo._names[i - 1] : "";
                    items.push({
                        "label": name && name.length > 0 ? PlacementI18n.i18nc("virtual desktop number, then its name", "%1: %2", i, name) : ("" + i),
                        "value": i
                    });
                }
                return items;
            }
            textRole: "label"
            valueRole: "value"
            value: Number(leaf.node.value) || ""
            placeholderText: PlacementI18n.i18n("Choose a desktop…")
            Accessible.name: PlacementI18n.i18n("Desktop")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: screenValueEditor

        MatchValueCombo {
            readonly property var _screens: (leaf.appSettings && leaf.appSettings.screens) || []

            model: _screens.map(s => {
                let label = s.displayLabel || s.name || "";
                if (s.isPrimary)
                    label = PlacementI18n.i18nc("monitor name, then the primary-monitor marker", "%1 · %2", label, PlacementI18n.i18n("Primary"));
                return {
                    "label": label,
                    "name": s.name
                };
            })
            textRole: "label"
            valueRole: "name"
            value: leaf.node.value
            placeholderText: PlacementI18n.i18n("Choose a monitor…")
            Accessible.name: PlacementI18n.i18n("Monitor")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: activityValueEditor

        MatchValueCombo {
            model: (leaf.appSettings && leaf.appSettings.activities) || []
            textRole: "name"
            valueRole: "id"
            value: leaf.node.value
            placeholderText: PlacementI18n.i18n("Choose an activity…")
            Accessible.name: PlacementI18n.i18n("Activity")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: windowTypeValueEditor

        MatchValueCombo {
            model: leaf._fieldEntry !== undefined ? (leaf._fieldEntry.options || []) : []
            textRole: "label"
            valueRole: "value"
            value: leaf.node.value
            placeholderText: PlacementI18n.i18n("Choose a window type…")
            Accessible.name: PlacementI18n.i18n("Window type")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: modeValueEditor

        MatchValueCombo {
            model: leaf._fieldEntry !== undefined ? (leaf._fieldEntry.options || []) : []
            textRole: "label"
            valueRole: "value"
            value: leaf.node.value
            placeholderText: PlacementI18n.i18n("Choose a mode…")
            Accessible.name: PlacementI18n.i18n("Placement mode")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: orientationValueEditor

        MatchValueCombo {
            model: leaf._fieldEntry !== undefined ? (leaf._fieldEntry.options || []) : []
            textRole: "label"
            valueRole: "value"
            value: leaf.node.value
            placeholderText: PlacementI18n.i18n("Choose an orientation…")
            Accessible.name: PlacementI18n.i18n("Screen orientation")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: aspectRatioValueEditor

        ColumnLayout {
            spacing: Metrics.space4

            MatchValueCombo {
                Layout.fillWidth: true
                model: leaf._fieldEntry !== undefined ? (leaf._fieldEntry.options || []) : []
                textRole: "label"
                valueRole: "value"
                value: leaf.node.value
                placeholderText: PlacementI18n.i18n("Choose an aspect ratio…")
                Accessible.name: PlacementI18n.i18n("Screen aspect ratio")
                onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
            }

            Text {
                Layout.fillWidth: true
                visible: text.length > 0
                text: leaf._screenSizeHint
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textCaption
                font.weight: Metrics.weightBody
                color: Theme.muted
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
            }
        }
    }

    Component {
        id: colorSchemeValueEditor

        MatchValueCombo {
            model: leaf._fieldEntry !== undefined ? (leaf._fieldEntry.options || []) : []
            textRole: "label"
            valueRole: "value"
            value: leaf.node.value
            placeholderText: PlacementI18n.i18n("Choose a scheme…")
            Accessible.name: PlacementI18n.i18n("Color scheme")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: layoutValueEditor

        MatchValueCombo {
            model: (leaf.appSettings && leaf.appSettings.activeLayoutMatchOptions) || []
            textRole: "displayName"
            valueRole: "id"
            value: leaf.node.value
            placeholderText: PlacementI18n.i18n("Choose a layout…")
            Accessible.name: PlacementI18n.i18n("Active layout")
            onPicked: value => leaf._emit(leaf.node.field, leaf.node.op, value)
        }
    }

    Component {
        id: zoneValueEditor

        Style.ComboBox {
            id: zonePicker

            readonly property var _zones: (leaf.controller && leaf.controller.zoneMatchOptions) || []
            readonly property string _placeholder: zonePicker._zones.length > 0 ? PlacementI18n.i18n("Choose a zone…") : PlacementI18n.i18n("No zones in your layouts")
            readonly property int _matchedIdx: {
                const target = String(leaf.node.value || "");
                if (target === "")
                    return -1;
                for (let i = 0; i < zonePicker._zones.length; ++i) {
                    if (MatchWireValue.same(String(zonePicker._zones[i].id), target))
                        return i;
                }
                return -1;
            }
            readonly property var _current: zonePicker._matchedIdx >= 0 ? zonePicker._zones[zonePicker._matchedIdx] : null

            objectName: "matchZoneCombo"
            model: zonePicker._zones
            enabled: zonePicker._zones.length > 0
            displayText: zonePicker._current ? String(zonePicker._current.displayName || "") : (leaf.node.value ? String(leaf.node.value) : zonePicker._placeholder)
            Accessible.name: displayText
            Accessible.description: PlacementI18n.i18n("Zone")
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = zonePicker._matchedIdx;
            }
            onActivated: index => {
                if (index < 0 || index >= zonePicker._zones.length)
                    return;
                const id = String(zonePicker._zones[index].id || "");
                if (id && !MatchWireValue.same(id, String(leaf.node.value || "")))
                    leaf._emit(leaf.node.field, leaf.node.op, id);
            }

            Binding {
                target: zonePicker
                property: "currentIndex"
                value: zonePicker._matchedIdx
                when: !zonePicker.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: zonePicker.popup
                property: "width"
                value: {
                    const winW = zonePicker.Window.window ? zonePicker.Window.window.width : 0;
                    const preferred = Math.max(zonePicker.width, 300);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: zonePicker.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: zonePicker.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            contentItem: Text {
                text: zonePicker.displayText
                textFormat: Text.PlainText
                font: zonePicker.font
                color: (!zonePicker._current && !leaf.node.value) ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : zonePicker.popup.width
                text: String(modelData.displayName || modelData.zoneName || "")
                font.pixelSize: zonePicker.font.pixelSize
                highlighted: zonePicker.highlightedIndex === index
            }
        }
    }
}
