// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief The per-parameter editor Components for ActionRow, hoisted out of it.
 *
 * ActionRow's `_params` Repeater/Loader picks one of these `Component`s by the
 * param `kind` (never an action-type ladder). Each Component reads `row.*`
 * (the ActionRow instance, injected below) and `parent.modelData` (the hosting
 * Loader's param descriptor, reached at runtime).
 */
QtObject {
    id: editors

    /// The ActionRow these editors belong to.
    required property var row

    /// The reserved explicit-opt-out word (PhosphorZones::NoSnappingLayout /
    /// NoTilingAlgorithm).
    readonly property string noLayoutToken: "none"

    /// The three routing-target pickers (RouteToScreen / RouteToDesktop /
    /// RouteToWorkspace).
    property ActionParamPickers pickers: ActionParamPickers {
        row: editors.row
    }

    function _toHexArgb(c: color): string {
        function pad(v: real): string {
            return Math.max(0, Math.min(255, Math.round(v * 255))).toString(16).padStart(2, "0");
        }
        return ("#" + pad(c.a) + pad(c.r) + pad(c.g) + pad(c.b)).toUpperCase();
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

    function _snapToZoneBound(key: string): real {
        const params = row._params || [];
        for (let i = 0; i < params.length; ++i) {
            if (params[i].key === key && params[i].max !== undefined)
                return params[i].max;
        }
        return Number.POSITIVE_INFINITY;
    }

    function _isListLike(raw: var): bool {
        return raw !== null && raw !== undefined && typeof raw !== "string" && (Array.isArray(raw) || typeof raw.length === "number");
    }

    function _snapToZoneHasNames(action: var): bool {
        const names = action ? action[row._zoneNamesKey] : undefined;
        if (!editors._isListLike(names))
            return false;
        const max = editors._snapToZoneBound(row._zoneNamesKey);
        for (let i = 0; i < names.length; ++i) {
            if (typeof names[i] !== "string")
                continue;
            const len = names[i].trim().length;
            if (len > 0 && len <= max)
                return true;
        }
        return false;
    }

    function _snapToZoneHasOrdinals(action: var): bool {
        const zones = action ? action[row._zoneOrdinalsKey] : undefined;
        if (!editors._isListLike(zones))
            return false;
        const max = editors._snapToZoneBound(row._zoneOrdinalsKey);
        for (let i = 0; i < zones.length; ++i) {
            const n = Number(zones[i]);
            if (Number.isInteger(n) && n >= 1 && n <= max)
                return true;
        }
        return false;
    }

    property Component _stringParamEditor: Component {
        Style.TextField {
            readonly property var _param: parent.modelData

            objectName: "actionStringParamField"
            text: row.action[_param.key] !== undefined ? String(row.action[_param.key]) : ""
            placeholderText: _param.label
            Accessible.name: _param.label
            maximumLength: _param.max !== undefined ? _param.max : 32767
            onEditingFinished: row.actionEdited(row._withParam(_param.key, text.trim()))
        }
    }

    property Component _zoneNamesEditor: Component {
        RowLayout {
            id: zoneNamesRow

            readonly property var _param: parent.modelData
            readonly property var _names: editors._isListLike(row.action[_param.key]) ? Array.from(row.action[_param.key]) : []
            readonly property var _addable: {
                const known = row.controller ? row.controller.zoneNames : [];
                const chosen = Object.create(null);
                for (let i = 0; i < _names.length; ++i)
                    chosen[String(_names[i]).trim().toLowerCase()] = true;
                const out = [];
                for (let k = 0; k < known.length; ++k) {
                    const name = String(known[k]);
                    if (chosen[name.trim().toLowerCase()])
                        continue;
                    out.push({
                        "id": name,
                        "name": name
                    });
                }
                return out;
            }

            spacing: Metrics.space8

            function commit(parsed: var): void {
                if (parsed.length === 0 && !editors._snapToZoneHasOrdinals(row.action)) {
                    zoneNamesField.text = Qt.binding(function () {
                        return row.controller ? row.controller.formatZoneNameList(zoneNamesRow._names) : Array.from(zoneNamesRow._names).join(", ");
                    });
                    return;
                }
                row.actionEdited(row._withParam(_param.key, parsed));
            }

            // The field always shows a name of a normal length.
            TextMetrics {
                id: zoneNameMetrics

                font: zoneNamesField.font
                text: "Editor, Terminal"
            }

            Style.TextField {
                id: zoneNamesField

                objectName: "actionZoneNamesField"
                Layout.fillWidth: true
                Layout.minimumWidth: Math.ceil(zoneNameMetrics.advanceWidth) + leftPadding + rightPadding
                text: row.controller ? row.controller.formatZoneNameList(zoneNamesRow._names) : Array.from(zoneNamesRow._names).join(", ")
                placeholderText: PlacementI18n.i18nc("@info:placeholder zone names for a snap-to-zone rule", "e.g. Editor, Terminal")
                Accessible.name: zoneNamesRow._param.label
                Accessible.description: PlacementI18n.i18nc("@info:accessibility zone names field of a snap-to-zone rule", "Zone names to snap matched windows to, found in whichever layout is active. Multiple zones span their combined area.")
                onEditingFinished: zoneNamesRow.commit(row.controller ? Array.from(row.controller.parseZoneNameList(text)) : [])
            }

            Style.ComboBox {
                id: zoneNamePicker

                objectName: "actionZoneNameAddCombo"
                // The button gets shorter before the field does.
                Layout.fillWidth: true
                Layout.minimumWidth: Metrics.targetMin
                Layout.maximumWidth: implicitWidth
                model: zoneNamesRow._addable
                enabled: zoneNamesRow._addable.length > 0
                currentIndex: -1
                displayText: PlacementI18n.i18nc("@action:button", "Add a name…")
                Accessible.name: displayText
                Accessible.description: PlacementI18n.i18nc("@info:accessibility", "Add a zone name from your layouts")
                onModelChanged: {
                    if (!popup.visible)
                        currentIndex = -1;
                }
                onActivated: index => {
                    if (index < 0 || index >= zoneNamesRow._addable.length) {
                        currentIndex = -1;
                        return;
                    }
                    const id = String(zoneNamesRow._addable[index].id || "");
                    currentIndex = -1;
                    if (!id || id.length === 0)
                        return;
                    const next = row.controller ? Array.from(row.controller.parseZoneNameList(zoneNamesField.text)) : Array.from(zoneNamesRow._names);
                    for (let i = 0; i < next.length; ++i) {
                        if (String(next[i]).trim().toLowerCase() === id.trim().toLowerCase())
                            return;
                    }
                    next.push(id);
                    zoneNamesRow.commit(next);
                }

                Binding {
                    target: zoneNamePicker
                    property: "currentIndex"
                    value: -1
                    when: !zoneNamePicker.popup.visible
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: zoneNamePicker.popup
                    property: "width"
                    value: {
                        const winW = zoneNamePicker.Window.window ? zoneNamePicker.Window.window.width : 0;
                        const preferred = Math.max(zoneNamePicker.width, 220);
                        return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                    }
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: zoneNamePicker.popup
                    property: "leftMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: zoneNamePicker.popup
                    property: "rightMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }

                contentItem: Text {
                    text: zoneNamePicker.displayText
                    textFormat: Text.PlainText
                    font: zoneNamePicker.font
                    color: Theme.muted
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }

                delegate: Style.ItemDelegate {
                    required property var modelData
                    required property int index

                    width: ListView.view ? ListView.view.width : zoneNamePicker.popup.width
                    text: String(modelData.name || "")
                    font.pixelSize: zoneNamePicker.font.pixelSize
                    highlighted: zoneNamePicker.highlightedIndex === index
                }
            }
        }
    }

    property Component _zoneOrdinalsEditor: Component {
        Style.TextField {
            readonly property var _param: parent.modelData
            readonly property var _zones: editors._isListLike(row.action[_param.key]) ? Array.from(row.action[_param.key]) : []
            readonly property real _maxZoneOrdinal: editors._snapToZoneBound(_param.key)

            objectName: "actionZoneOrdinalsField"
            text: Array.from(_zones).join(", ")
            placeholderText: PlacementI18n.i18nc("@info:placeholder zone numbers for a snap-to-zone rule", "e.g. 1, 2 or 1-2")
            Accessible.name: _param.label
            Accessible.description: PlacementI18n.i18nc("@info:accessibility zone numbers field of a snap-to-zone rule", "One or more 1-based zone numbers to snap matched windows to. Multiple zones span their combined area.")
            onEditingFinished: {
                const seen = ({});
                const parsed = [];
                const tokens = text.split(/[,;\s]+/);
                for (let i = 0; i < tokens.length; ++i) {
                    const t = tokens[i].trim();
                    if (t.length === 0)
                        continue;
                    const range = t.match(/^(\d+)-(\d+)$/);
                    if (range) {
                        if (!isFinite(_maxZoneOrdinal))
                            continue;
                        const lo = parseInt(range[1], 10);
                        let hi = parseInt(range[2], 10);
                        if (hi > _maxZoneOrdinal)
                            hi = _maxZoneOrdinal;
                        if (lo >= 1 && hi >= lo) {
                            for (let z = lo; z <= hi; ++z) {
                                if (!seen[z]) {
                                    seen[z] = true;
                                    parsed.push(z);
                                }
                            }
                        }
                        continue;
                    }
                    if (/^\d+$/.test(t)) {
                        const n = parseInt(t, 10);
                        if (n >= 1 && n <= _maxZoneOrdinal && !seen[n]) {
                            seen[n] = true;
                            parsed.push(n);
                        }
                    }
                }
                parsed.sort((a, b) => a - b);
                if (parsed.length === 0 && !editors._snapToZoneHasNames(row.action)) {
                    text = Qt.binding(function () {
                        return Array.from(_zones).join(", ");
                    });
                    return;
                }
                row.actionEdited(row._withParam(_param.key, parsed));
            }
        }
    }

    property Component _numberParamEditor: Component {
        Style.SpinBox {
            id: paramSpin

            readonly property var _param: parent.modelData
            readonly property real _scale: {
                const s = _param.scale !== undefined ? Number(_param.scale) : 1;
                return (isFinite(s) && s > 0) ? s : 1;
            }
            readonly property real _stored: {
                const raw = Number(row.action[_param.key]);
                return isFinite(raw) ? raw : 0;
            }
            readonly property int _minVal: _param.min !== undefined ? Math.round(_param.min) : 0
            readonly property int _maxVal: _param.max !== undefined ? Math.round(_param.max) : 999999
            readonly property int _targetValue: _scale > 0 ? Math.round(_stored / _scale) : Math.round(_stored)

            property bool _syncing: false
            property bool _emitting: false

            function _syncSpin(targetValue: int): void {
                try {
                    paramSpin._syncing = true;
                    paramSpin.focus = false;
                    paramSpin.value = targetValue;
                    if (paramSpin.contentItem && paramSpin.contentItem.text !== undefined) {
                        paramSpin.contentItem.text = paramSpin.textFromValue(targetValue, paramSpin.locale);
                        paramSpin.contentItem.text = Qt.binding(() => paramSpin.displayText);
                    }
                } finally {
                    paramSpin._syncing = false;
                }
            }

            function clearSpinFocus(): void {
                try {
                    paramSpin._syncing = true;
                    paramSpin.focus = false;
                } finally {
                    paramSpin._syncing = false;
                }
            }

            objectName: "actionNumberParamSpin"
            from: _minVal
            to: _maxVal
            editable: true
            validator: null
            suffix: _param.kind === "percent" ? PlacementI18n.i18nc("percent sign suffix", "%") : ""
            valueFromText: (text, locale) => editors._parseIntSpin(text, locale, paramSpin.value, paramSpin._minVal, paramSpin._maxVal)
            Accessible.name: _param.label
            onValueModified: {
                if (paramSpin._syncing)
                    return;
                paramSpin._emitting = true;
                try {
                    row.actionEdited(row._withParam(_param.key, value * _scale));
                } finally {
                    paramSpin._emitting = false;
                }
            }

            Binding {
                target: paramSpin
                property: "value"
                value: paramSpin._targetValue
                when: !paramSpin.activeFocus
                restoreMode: Binding.RestoreNone
            }

            Connections {
                target: row
                function onActionChanged() {
                    if (paramSpin._emitting)
                        return;
                    paramSpin._syncSpin(paramSpin._targetValue);
                }
            }
        }
    }

    property Component _boolParamEditor: Component {
        Item {
            readonly property var _param: parent.modelData

            implicitWidth: boolToggle.implicitWidth
            implicitHeight: boolToggle.implicitHeight

            Style.Switch {
                id: boolToggle

                objectName: "actionBoolParamSwitch"
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                Accessible.name: _param.label
                text: checked ? (_param.onLabel !== undefined ? _param.onLabel : PlacementI18n.i18n("On")) : (_param.offLabel !== undefined ? _param.offLabel : PlacementI18n.i18n("Off"))
                onToggled: row.actionEdited(row._withParam(_param.key, checked))

                Binding {
                    target: boolToggle
                    property: "checked"
                    value: row.action[_param.key] === true
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    // Color swatch + hex + optional Accent reset using Phosphor.Design ColorButton.
    // When a page-level `appSettings.colorPicker` is supplied (RulesPage), opens
    // it with self-disconnecting handlers; otherwise uses ColorButton's built-in
    // ColorPicker popup directly.
    property Component _colorParamEditor: Component {
        RowLayout {
            id: colorEditorRoot

            readonly property var _param: parent.modelData
            readonly property string _hex: (row.action[_param.key] !== undefined && row.action[_param.key] !== "") ? String(row.action[_param.key]) : String(Theme.accent)
            readonly property bool _accentCapable: colorEditorRoot._param.acceptsAccent === true
            readonly property bool _followsAccent: colorEditorRoot._accentCapable && colorEditorRoot._hex === "accent"
            readonly property color _accentColor: {
                if (!row.appSettings)
                    return Theme.accent;
                const candidate = row.action.type === "setBorderColorInactive" ? row.appSettings.inactiveColor : row.appSettings.highlightColor;
                return (candidate !== undefined && candidate !== null && candidate !== "") ? candidate : Theme.accent;
            }
            readonly property var _externalPicker: (row.appSettings && row.appSettings.colorPicker) ? row.appSettings.colorPicker : null

            property var _disconnectPending: null

            Component.onDestruction: {
                if (colorEditorRoot._disconnectPending)
                    colorEditorRoot._disconnectPending();
            }

            spacing: Metrics.space8

            ColorButton {
                id: swatchButton

                objectName: "actionColorSwatchButton"
                Layout.alignment: Qt.AlignVCenter
                text: colorEditorRoot._param.label
                showValue: false
                alpha: true
                picker: colorEditorRoot._externalPicker === null
                Accessible.description: colorEditorRoot._followsAccent ? PlacementI18n.i18n("Following the system accent color") : PlacementI18n.i18n("Current color: %1", swatchButton.color.toString())
                onEdited: {
                    if (colorEditorRoot._externalPicker === null)
                        row.actionEdited(row._withParam(colorEditorRoot._param.key, editors._toHexArgb(color)));
                }
                onClicked: {
                    const dialog = colorEditorRoot._externalPicker;
                    if (!dialog || dialog.visible)
                        return;

                    function acceptedHandler() {
                        colorEditorRoot._disconnectPending = null;
                        dialog.accepted.disconnect(acceptedHandler);
                        dialog.rejected.disconnect(rejectedHandler);
                        row.actionEdited(row._withParam(colorEditorRoot._param.key, editors._toHexArgb(dialog.selectedColor)));
                    }

                    function rejectedHandler() {
                        colorEditorRoot._disconnectPending = null;
                        dialog.accepted.disconnect(acceptedHandler);
                        dialog.rejected.disconnect(rejectedHandler);
                    }

                    dialog.accepted.connect(acceptedHandler);
                    dialog.rejected.connect(rejectedHandler);
                    colorEditorRoot._disconnectPending = function () {
                        if (!dialog)
                            return;
                        dialog.accepted.disconnect(acceptedHandler);
                        dialog.rejected.disconnect(rejectedHandler);
                    };
                    dialog.selectedColor = swatchButton.color;
                    dialog.open();
                }

                Binding {
                    target: swatchButton
                    property: "color"
                    value: colorEditorRoot._followsAccent ? colorEditorRoot._accentColor : colorEditorRoot._hex
                    when: !swatchButton.open
                    restoreMode: Binding.RestoreNone
                }
            }

            Text {
                objectName: "actionColorHexLabel"
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: Math.min(implicitWidth, 108)
                text: colorEditorRoot._followsAccent ? PlacementI18n.i18n("Accent") : colorEditorRoot._hex.toUpperCase()
                textFormat: Text.PlainText
                color: colorEditorRoot._followsAccent ? Theme.muted : Theme.text
                font.family: colorEditorRoot._followsAccent ? Metrics.fontUi : Metrics.fontMono
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                LayoutMirroring.enabled: false
            }

            IconButton {
                id: resetColorButton

                objectName: "actionColorResetButton"
                Layout.alignment: Qt.AlignVCenter
                visible: colorEditorRoot._accentCapable
                enabled: !colorEditorRoot._followsAccent
                iconName: "restart"
                text: PlacementI18n.i18n("Reset to the system accent color")
                onClicked: {
                    row.actionEdited(row._withParam(colorEditorRoot._param.key, "accent"));
                    swatchButton.forceActiveFocus();
                }

                Style.ToolTip {
                    visible: resetColorButton.visible && (resetColorButton.hovered || resetColorButton.activeFocus)
                    text: PlacementI18n.i18n("Follow the system accent color")
                    delay: 500
                }
            }

            Item {
                Layout.fillWidth: true
            }
        }
    }

    property Component _enumParamEditor: Component {
        Style.ComboBox {
            id: enumCombo

            readonly property var _param: parent.modelData
            readonly property var _options: _param.options || []

            function _matchedIndex(): int {
                const target = row.action[_param.key];
                for (let i = 0; i < _options.length; ++i) {
                    if (_options[i].value === target)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: enumCombo._matchedIndex()

            objectName: "actionEnumParamCombo"
            model: _options
            displayText: _matchedIdx >= 0 && _matchedIdx < _options.length ? String(_options[_matchedIdx].label || "") : String(row.action[_param.key] || "")
            Accessible.name: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = enumCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _options.length)
                    return;
                row.actionEdited(row._withParam(_param.key, _options[index].value));
            }

            Binding {
                target: enumCombo
                property: "currentIndex"
                value: enumCombo._matchedIdx
                when: !enumCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: enumCombo.popup
                property: "width"
                value: {
                    const winW = enumCombo.Window.window ? enumCombo.Window.window.width : 0;
                    const preferred = Math.max(enumCombo.width, 220);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: enumCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: enumCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : enumCombo.popup.width
                text: String(modelData.label || "")
                font.pixelSize: enumCombo.font.pixelSize
                highlighted: enumCombo.highlightedIndex === index
            }
        }
    }

    property Component _snappingLayoutEditor: Component {
        LayoutComboBox {
            readonly property var _param: parent.modelData

            Accessible.name: _param.label
            appSettings: row.appSettings
            currentLayoutId: row.action[_param.key] || ""
            layoutFilter: 0
            showNoneOption: false
            showExplicitNoneOption: true
            explicitNoneValue: editors.noLayoutToken
            showPreview: true
            displayText: currentIndex >= 0 ? currentText : (row.action[_param.key] || "")
            onActivated: index => {
                if (index < 0 || index >= count)
                    return;
                const picked = String(valueAt(index) ?? currentValue ?? "");
                if (picked.length === 0)
                    return;
                row.actionEdited(row._withParam(_param.key, picked));
            }
        }
    }

    property Component _scrollingTemplateEditor: Component {
        Style.ComboBox {
            id: templateCombo

            readonly property var _param: parent.modelData
            readonly property string _noTemplateToken: "none"
            readonly property var _templates: {
                const entries = [];
                const all = (row.appSettings && row.appSettings.layouts) || [];
                for (let i = 0; i < all.length; ++i) {
                    if (all[i].isScrollingTemplate === true)
                        entries.push({
                            "label": all[i].displayName,
                            "id": all[i].id
                        });
                }
                entries.push({
                    "label": PlacementI18n.i18nc("@item:inlistbox scrolling template rule action, use no template at all", "None"),
                    "id": templateCombo._noTemplateToken
                });
                return entries;
            }

            function _matchedIndex(): int {
                const target = row.action[_param.key] || "";
                for (let i = 0; i < templateCombo._templates.length; ++i) {
                    if (templateCombo._templates[i].id === target)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: templateCombo._matchedIndex()

            objectName: "actionScrollingTemplateCombo"
            model: _templates
            displayText: _matchedIdx >= 0 && _matchedIdx < _templates.length ? String(_templates[_matchedIdx].label || "") : (row.action[_param.key] || PlacementI18n.i18n("Choose a template…"))
            Accessible.name: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = templateCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _templates.length)
                    return;
                row.actionEdited(row._withParam(_param.key, _templates[index].id));
            }

            Binding {
                target: templateCombo
                property: "currentIndex"
                value: templateCombo._matchedIdx
                when: !templateCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: templateCombo.popup
                property: "width"
                value: {
                    const winW = templateCombo.Window.window ? templateCombo.Window.window.width : 0;
                    const preferred = Math.max(templateCombo.width, 240);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: templateCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: templateCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            contentItem: Text {
                text: templateCombo.displayText
                textFormat: Text.PlainText
                font: templateCombo.font
                color: (templateCombo._matchedIdx < 0 && !row.action[templateCombo._param.key]) ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : templateCombo.popup.width
                text: String(modelData.label || "")
                font.pixelSize: templateCombo.font.pixelSize
                highlighted: templateCombo.highlightedIndex === index
            }
        }
    }

    property Component _tilingAlgorithmEditor: Component {
        LayoutComboBox {
            readonly property var _param: parent.modelData

            Accessible.name: _param.label
            appSettings: row.appSettings
            currentLayoutId: {
                const stored = row.action[_param.key] || "";
                if (stored === "autotile:" + editors.noLayoutToken)
                    return editors.noLayoutToken;
                if (stored === "" || stored === editors.noLayoutToken || stored.startsWith("autotile:"))
                    return stored;
                return "autotile:" + stored;
            }
            layoutFilter: 1
            showNoneOption: false
            showExplicitNoneOption: row.action.type !== "setAlgorithmParam"
            explicitNoneValue: editors.noLayoutToken
            showPreview: true
            displayText: currentIndex >= 0 ? currentText : (row.action[_param.key] || "")
            onActivated: index => {
                if (index < 0 || index >= count)
                    return;
                const picked = String(valueAt(index) ?? currentValue ?? "");
                if (picked.length === 0)
                    return;
                const bareId = picked.startsWith("autotile:") ? picked.substring(9) : picked;
                row.actionEdited(row._withParam(_param.key, bareId));
            }
        }
    }

    property Component _animationEventEditor: Component {
        Style.ComboBox {
            id: animEventCombo

            readonly property var _param: parent.modelData
            readonly property string _storedEvent: row.action[_param.key] || ""
            readonly property var _items: {
                const controller = row.appSettings ? row.appSettings.animationsController : null;
                if (!controller)
                    return [];

                const sections = controller.eventSections() || [];
                const out = [];
                for (let s = 0; s < sections.length; ++s) {
                    const section = sections[s];
                    const paths = section.paths || [];
                    for (let p = 0; p < paths.length; ++p) {
                        const entry = paths[p];
                        if (entry.isCategory)
                            continue;

                        const windowless = !entry.acceptsWindowRules;
                        if (windowless && entry.path !== _storedEvent)
                            continue;

                        out.push({
                            "id": String(entry.path),
                            "name": String(entry.label),
                            "category": String(section.label || ""),
                            "dimmed": windowless,
                            "dimReason": windowless ? PlacementI18n.i18n("This event is not driven per window, so a rule cannot change it. It stays here because this action already names it.") : ""
                        });
                    }
                }
                return out;
            }

            function _matchedIndex(): int {
                if (_storedEvent.length === 0)
                    return -1;
                for (let i = 0; i < _items.length; ++i) {
                    if (_items[i].id === _storedEvent)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: animEventCombo._matchedIndex()

            objectName: "actionAnimationEventCombo"
            model: _items
            displayText: {
                if (_matchedIdx >= 0 && _matchedIdx < _items.length)
                    return _items[_matchedIdx].name;
                if (_storedEvent.length > 0)
                    return PlacementI18n.i18nc("@info item missing", "(missing: %1)", _storedEvent);
                return PlacementI18n.i18n("Choose an event…");
            }
            Accessible.name: displayText
            Accessible.description: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = animEventCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _items.length)
                    return;
                row.actionEdited(row._withParam(_param.key, _items[index].id));
            }

            Binding {
                target: animEventCombo
                property: "currentIndex"
                value: animEventCombo._matchedIdx
                when: !animEventCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: animEventCombo.popup
                property: "width"
                value: {
                    const winW = animEventCombo.Window.window ? animEventCombo.Window.window.width : 0;
                    const preferred = Math.max(animEventCombo.width, 300);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: animEventCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: animEventCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            contentItem: Text {
                text: animEventCombo.displayText
                textFormat: Text.PlainText
                font: animEventCombo.font
                color: (animEventCombo._matchedIdx < 0 && animEventCombo._storedEvent.length === 0) ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                id: eventDel

                required property var modelData
                required property int index

                readonly property bool _dimmed: modelData.dimmed === true
                readonly property string _reason: String(modelData.dimReason || "")

                width: ListView.view ? ListView.view.width : animEventCombo.popup.width
                text: modelData.category ? (modelData.category + " / " + modelData.name) : modelData.name
                opacity: _dimmed ? Theme.disabled : 1
                highlighted: animEventCombo.highlightedIndex === index
                Accessible.description: _reason

                Style.ToolTip {
                    visible: animEventCombo.popup.visible && eventDel.visible && eventDel._dimmed && eventDel.hovered && eventDel._reason !== ""
                    text: eventDel._reason
                    delay: 500
                }

                contentItem: RowLayout {
                    spacing: Metrics.space6

                    Icon {
                        visible: eventDel._dimmed
                        name: "warning"
                        size: Metrics.iconSmall
                        color: Theme.warning
                        Layout.alignment: Qt.AlignVCenter
                    }

                    Text {
                        Layout.fillWidth: true
                        text: eventDel.text
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        font: animEventCombo.font
                        color: Theme.text
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    property Component _curveEditorEditor: Component {
        Item {
            id: curveSlot

            readonly property var _param: parent.modelData
            readonly property string _stored: row.action[_param.key] !== undefined ? String(row.action[_param.key]) : ""
            readonly property bool _isSpring: _stored.indexOf("spring:") === 0
            readonly property var _spring: CurvePresets.parseSpring(_stored)
            readonly property real _springOmega: _spring.omega
            readonly property real _springZeta: _spring.zeta
            readonly property string _easingCurve: _isSpring ? CurvePresets.defaultEasingCurve : (_stored || CurvePresets.defaultEasingCurve)
            readonly property string _displayName: CurvePresets.curveLabel(_isSpring ? _stored : _easingCurve)

            property var _disconnectPending: null

            Component.onDestruction: {
                if (curveSlot._disconnectPending)
                    curveSlot._disconnectPending();
            }

            implicitHeight: curveButton.implicitHeight
            implicitWidth: curveButton.implicitWidth

            PushButton {
                id: curveButton

                objectName: "actionCurvePickerButton"
                anchors.fill: parent
                text: curveSlot._displayName
                Accessible.name: curveSlot._param.label
                onClicked: {
                    const picker = row.appSettings ? row.appSettings.curvePicker : null;
                    if (!picker || picker.visible)
                        return;
                    if (curveSlot._disconnectPending)
                        curveSlot._disconnectPending();
                    const key = curveSlot._param.key;
                    function cleanup() {
                        curveSlot._disconnectPending = null;
                        if (!picker)
                            return;
                        picker.curveApplied.disconnect(curveHandler);
                        picker.springApplied.disconnect(springHandler);
                        picker.closed.disconnect(cleanup);
                    }
                    function curveHandler(curve) {
                        cleanup();
                        row.actionEdited(row._withParam(key, curve));
                    }
                    function springHandler(omega, zeta) {
                        cleanup();
                        row.actionEdited(row._withParam(key, "spring:" + omega.toFixed(2) + "," + zeta.toFixed(2)));
                    }
                    picker.curveApplied.connect(curveHandler);
                    picker.springApplied.connect(springHandler);
                    picker.closed.connect(cleanup);
                    curveSlot._disconnectPending = cleanup;
                    if (picker.focusReturnItem !== undefined)
                        picker.focusReturnItem = curveButton;
                    picker.openFor({
                        "eventLabel": (row.action.event && row.appSettings && row.appSettings.animationsController) ? row.appSettings.animationsController.eventLabel(row.action.event) : "",
                        "timingMode": curveSlot._isSpring ? CurvePresets.timingModeSpring : CurvePresets.timingModeEasing,
                        "easingCurve": curveSlot._easingCurve,
                        "springOmega": curveSlot._springOmega,
                        "springZeta": curveSlot._springZeta,
                        "duration": row.appSettings ? row.appSettings.animationDuration : CurvePresets.defaultDurationMs
                    });
                }
            }
        }
    }

    property Component _decorationChainEditor: Component {
        Style.ComboBox {
            id: decoAddCombo

            readonly property var _param: parent.modelData
            readonly property var _chain: editors._isListLike(row.action[row._decorationChainKey]) ? Array.from(row.action[row._decorationChainKey]) : []
            readonly property var _addable: {
                const all = row.appSettings && row.appSettings.decorationPage ? row.appSettings.decorationPage.availableShaderEffects() : [];
                const out = [];
                for (let i = 0; i < all.length; ++i) {
                    if (all[i] && all[i].id && _chain.indexOf(all[i].id) < 0)
                        out.push(all[i]);
                }
                out.sort((a, b) => {
                    const catA = String(a.category || "");
                    const catB = String(b.category || "");
                    if (catA !== catB)
                        return catA.localeCompare(catB);
                    return String(a.name || a.id).localeCompare(String(b.name || b.id));
                });
                return out;
            }

            objectName: "actionDecorationAddCombo"
            model: _addable
            enabled: _addable.length > 0
            currentIndex: -1
            displayText: PlacementI18n.i18nc("@action:button", "Add a pack…")
            Accessible.name: displayText
            Accessible.description: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = -1;
            }
            onActivated: index => {
                if (index < 0 || index >= _addable.length) {
                    currentIndex = -1;
                    return;
                }
                const id = String(_addable[index].id || "");
                currentIndex = -1;
                if (!id || id.length === 0)
                    return;
                const next = Array.from(_chain);
                next.push(id);
                row.actionEdited(row._withParam(row._decorationChainKey, next));
            }

            Binding {
                target: decoAddCombo
                property: "currentIndex"
                value: -1
                when: !decoAddCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: decoAddCombo.popup
                property: "width"
                value: {
                    const winW = decoAddCombo.Window.window ? decoAddCombo.Window.window.width : 0;
                    const preferred = Math.max(decoAddCombo.width, 280);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: decoAddCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: decoAddCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            contentItem: Text {
                text: decoAddCombo.displayText
                textFormat: Text.PlainText
                font: decoAddCombo.font
                color: Theme.muted
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : decoAddCombo.popup.width
                text: modelData.category ? (String(modelData.category) + " / " + String(modelData.name || modelData.id)) : String(modelData.name || modelData.id)
                font.pixelSize: decoAddCombo.font.pixelSize
                highlighted: decoAddCombo.highlightedIndex === index
            }
        }
    }

    property Component _decorationChainListEditor: Component {
        ChainEditor {
            availableShaders: row.appSettings && row.appSettings.decorationPage ? row.appSettings.decorationPage.availableShaderEffects() : []
            chain: row.action[row._decorationChainKey] || []
            packParameters: row.action[row._decorationParamsKey] || row._emptyShaderParams
            packOwnParameters: row.action[row._decorationParamsKey] || row._emptyShaderParams
            presetBridge: row.appSettings ? row.appSettings.surfacePresets : null
            packPresetIds: row.action[row._decorationPresetsKey] || row._emptyShaderParams
            showLayerToggles: false
            showAddRow: false
            onChainChangeRequested: newChain => {
                const cur = row.action[row._decorationParamsKey] || {};
                const pruned = {};
                for (const pid in cur) {
                    if (newChain.indexOf(pid) >= 0)
                        pruned[pid] = cur[pid];
                }
                const curPresets = row.action[row._decorationPresetsKey] || {};
                const prunedPresets = {};
                for (const ppid in curPresets) {
                    if (newChain.indexOf(ppid) >= 0)
                        prunedPresets[ppid] = curPresets[ppid];
                }
                const next = row._withParam(row._decorationChainKey, newChain);
                next[row._decorationParamsKey] = pruned;
                next[row._decorationPresetsKey] = prunedPresets;
                row.actionEdited(next);
            }
            onPresetChangeRequested: (packId, presetId) => {
                const cur = row.action[row._decorationPresetsKey] || {};
                const presets = {};
                for (const pid in cur)
                    presets[pid] = cur[pid];
                if (presetId.length > 0)
                    presets[packId] = presetId;
                else
                    delete presets[packId];
                row.actionEdited(row._withParam(row._decorationPresetsKey, presets));
            }
            onPresetRevertRequested: packId => {
                const cur = row.action[row._decorationParamsKey] || {};
                const params = {};
                for (const pid in cur) {
                    if (pid !== packId)
                        params[pid] = cur[pid];
                }
                row.actionEdited(row._withParam(row._decorationParamsKey, params));
            }
            onParamChangeRequested: (packId, paramId, value) => {
                const cur = row.action[row._decorationParamsKey] || {};
                const params = {};
                for (const pid in cur)
                    params[pid] = cur[pid];
                const packParams = {};
                const curPack = params[packId] || {};
                for (const k in curPack)
                    packParams[k] = curPack[k];
                packParams[paramId] = value;
                params[packId] = packParams;
                row.actionEdited(row._withParam(row._decorationParamsKey, params));
            }
            onParamsRandomizeRequested: (packId, rolled) => {
                const cur = row.action[row._decorationParamsKey] || {};
                const params = {};
                for (const pid in cur)
                    params[pid] = cur[pid];
                const packParams = {};
                const curPack = params[packId] || {};
                for (const k in curPack)
                    packParams[k] = curPack[k];
                for (const r in rolled)
                    packParams[r] = rolled[r];
                params[packId] = packParams;
                row.actionEdited(row._withParam(row._decorationParamsKey, params));
            }
            onParamsResetRequested: (packId, defaults) => {
                const cur = row.action[row._decorationParamsKey] || {};
                const params = {};
                for (const pid in cur)
                    params[pid] = cur[pid];
                const packParams = {};
                const curPack = params[packId] || {};
                for (const k in curPack)
                    packParams[k] = curPack[k];
                for (const d in defaults)
                    packParams[d] = defaults[d];
                params[packId] = packParams;
                row.actionEdited(row._withParam(row._decorationParamsKey, params));
            }
        }
    }

    property Component _shaderEffectEditor: Component {
        Style.ComboBox {
            id: shaderEffectCombo

            readonly property var _param: parent.modelData
            readonly property string _currentId: row.action[_param.key] || ""
            readonly property var _effects: {
                const controller = row.appSettings ? row.appSettings.animationsController : null;
                if (!controller)
                    return [];
                const list = (controller.availableShaderEffectsForPath(row.action.event || "") || []).filter(e => e && e.id);
                list.sort((a, b) => {
                    const catA = String(a.category || "");
                    const catB = String(b.category || "");
                    if (catA !== catB)
                        return catA.localeCompare(catB);
                    return String(a.name || a.id).localeCompare(String(b.name || b.id));
                });
                return list;
            }

            function _matchedIndex(): int {
                if (_currentId.length === 0)
                    return -1;
                for (let i = 0; i < _effects.length; ++i) {
                    if (_effects[i].id === _currentId)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: shaderEffectCombo._matchedIndex()

            objectName: "actionShaderEffectCombo"
            model: _effects
            displayText: {
                if (_matchedIdx >= 0 && _matchedIdx < _effects.length)
                    return String(_effects[_matchedIdx].name || _effects[_matchedIdx].id);
                if (_currentId.length > 0)
                    return PlacementI18n.i18nc("@info item missing", "(missing: %1)", _currentId);
                return PlacementI18n.i18n("Choose a shader…");
            }
            Accessible.name: displayText
            Accessible.description: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = shaderEffectCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _effects.length)
                    return;
                row.actionEdited(row._withParam(_param.key, String(_effects[index].id)));
            }

            Binding {
                target: shaderEffectCombo
                property: "currentIndex"
                value: shaderEffectCombo._matchedIdx
                when: !shaderEffectCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: shaderEffectCombo.popup
                property: "width"
                value: {
                    const winW = shaderEffectCombo.Window.window ? shaderEffectCombo.Window.window.width : 0;
                    const preferred = Math.max(shaderEffectCombo.width, 300);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: shaderEffectCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: shaderEffectCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            contentItem: Text {
                text: shaderEffectCombo.displayText
                textFormat: Text.PlainText
                font: shaderEffectCombo.font
                color: (shaderEffectCombo._matchedIdx < 0 && shaderEffectCombo._currentId.length === 0) ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                id: effectDel

                required property var modelData
                required property int index

                readonly property bool _dimmed: modelData.dimmed === true
                readonly property string _reason: String(modelData.dimReason || "")

                width: ListView.view ? ListView.view.width : shaderEffectCombo.popup.width
                text: modelData.category ? (String(modelData.category) + " / " + String(modelData.name || modelData.id)) : String(modelData.name || modelData.id)
                opacity: _dimmed ? Theme.disabled : 1
                highlighted: shaderEffectCombo.highlightedIndex === index
                Accessible.description: _reason

                Style.ToolTip {
                    visible: shaderEffectCombo.popup.visible && effectDel.visible && effectDel._dimmed && effectDel.hovered && effectDel._reason !== ""
                    text: effectDel._reason
                    delay: 500
                }

                contentItem: RowLayout {
                    spacing: Metrics.space6

                    Icon {
                        visible: effectDel._dimmed
                        name: "warning"
                        size: Metrics.iconSmall
                        color: Theme.warning
                        Layout.alignment: Qt.AlignVCenter
                    }

                    Text {
                        Layout.fillWidth: true
                        text: effectDel.text
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        font: shaderEffectCombo.font
                        color: Theme.text
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    property Component _overlayLayoutEditor: Component {
        Style.ComboBox {
            id: overlayLayoutCombo

            readonly property var _param: parent.modelData
            readonly property string _currentId: row.action[_param.key] || ""
            readonly property var _entries: {
                const out = [
                    {
                        "id": "",
                        "name": PlacementI18n.i18n("Global default")
                    }
                ];
                const controller = row.appSettings ? row.appSettings.overlaysPage : null;
                if (!controller)
                    return out;

                const rows = controller.assignableLayouts() || [];
                for (let i = 0; i < rows.length; ++i) {
                    const entry = rows[i];
                    out.push({
                        "id": String(entry.id),
                        "name": entry.missing ? controller.absentLayoutLabel(entry.id) : (entry.name || PlacementI18n.i18n("Unnamed Layout"))
                    });
                }
                return out;
            }

            function _matchedIndex(): int {
                for (let i = 0; i < _entries.length; ++i) {
                    if (_entries[i].id === _currentId)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: overlayLayoutCombo._matchedIndex()

            objectName: "actionOverlayLayoutCombo"
            model: _entries
            displayText: _matchedIdx >= 0 && _matchedIdx < _entries.length ? String(_entries[_matchedIdx].name || "") : (_currentId.length > 0 ? PlacementI18n.i18nc("@info item missing", "(missing: %1)", _currentId) : PlacementI18n.i18n("Global default"))
            Accessible.name: displayText
            Accessible.description: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = overlayLayoutCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _entries.length)
                    return;
                row.actionEdited(row._withParam(_param.key, _entries[index].id));
            }

            Binding {
                target: overlayLayoutCombo
                property: "currentIndex"
                value: overlayLayoutCombo._matchedIdx
                when: !overlayLayoutCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: overlayLayoutCombo.popup
                property: "width"
                value: {
                    const winW = overlayLayoutCombo.Window.window ? overlayLayoutCombo.Window.window.width : 0;
                    const preferred = Math.max(overlayLayoutCombo.width, 260);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: overlayLayoutCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: overlayLayoutCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : overlayLayoutCombo.popup.width
                text: String(modelData.name || "")
                font.pixelSize: overlayLayoutCombo.font.pixelSize
                highlighted: overlayLayoutCombo.highlightedIndex === index
            }
        }
    }

    property Component _overlayShaderEditor: Component {
        Style.ComboBox {
            id: overlayShaderCombo

            readonly property var _param: parent.modelData
            readonly property string _currentId: row.action[_param.key] || ""
            readonly property var _entries: {
                const out = [
                    {
                        "id": "",
                        "name": PlacementI18n.i18nc("@item no overlay shader assigned", "None"),
                        "category": ""
                    }
                ];
                const controller = row.appSettings ? row.appSettings.overlaysPage : null;
                const raw = controller ? (controller.availableShaderEffects() || []) : [];
                const sorted = raw.filter(e => e && e.id).slice();
                sorted.sort((a, b) => {
                    const catA = String(a.category || "");
                    const catB = String(b.category || "");
                    if (catA !== catB)
                        return catA.localeCompare(catB);
                    return String(a.name || a.id).localeCompare(String(b.name || b.id));
                });
                for (let i = 0; i < sorted.length; ++i)
                    out.push(sorted[i]);
                return out;
            }

            function _matchedIndex(): int {
                for (let i = 0; i < _entries.length; ++i) {
                    if (_entries[i].id === _currentId)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: overlayShaderCombo._matchedIndex()

            objectName: "actionOverlayShaderCombo"
            model: _entries
            displayText: {
                if (_matchedIdx >= 0 && _matchedIdx < _entries.length)
                    return String(_entries[_matchedIdx].name || _entries[_matchedIdx].id);
                if (_currentId.length > 0)
                    return PlacementI18n.i18nc("@info item missing", "(missing: %1)", _currentId);
                return PlacementI18n.i18nc("@item no overlay shader assigned", "None");
            }
            Accessible.name: displayText
            Accessible.description: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = overlayShaderCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _entries.length)
                    return;
                row.actionEdited(row._withParam(_param.key, String(_entries[index].id || "")));
            }

            Binding {
                target: overlayShaderCombo
                property: "currentIndex"
                value: overlayShaderCombo._matchedIdx
                when: !overlayShaderCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: overlayShaderCombo.popup
                property: "width"
                value: {
                    const winW = overlayShaderCombo.Window.window ? overlayShaderCombo.Window.window.width : 0;
                    const preferred = Math.max(overlayShaderCombo.width, 280);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: overlayShaderCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: overlayShaderCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : overlayShaderCombo.popup.width
                text: modelData.category ? (String(modelData.category) + " / " + String(modelData.name || modelData.id)) : String(modelData.name || modelData.id)
                font.pixelSize: overlayShaderCombo.font.pixelSize
                highlighted: overlayShaderCombo.highlightedIndex === index
            }
        }
    }

    property Component _shaderParamsEditor: Component {
        ActionShaderParamsEditor {
            row: editors.row
        }
    }

    property Component _algorithmParamsEditor: Component {
        PlacementShaderParamsEditor {
            id: algorithmParamEditor

            objectName: "actionAlgorithmParamsEditor"
            parameters: row._adaptedAlgorithmParamSchema
            currentValues: row._algorithmParamValues
            compact: true
            enableLocking: false
            enableRandomize: false
            enableReset: true
            enableImage: false
            enableGroups: false
            onValueChanged: (effectId, paramId, value) => {
                row._writeAlgorithmParam(paramId, value);
            }
            onResetRequested: defaults => {
                row.actionEdited(row._withParam("params", defaults));
            }
        }
    }
}
