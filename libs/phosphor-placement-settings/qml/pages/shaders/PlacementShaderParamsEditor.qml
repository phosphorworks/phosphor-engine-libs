// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Schema-driven shader parameter editor built on Phosphor.Design and
// Phosphor.Style. Renders flat or grouped ParamRows with lock, randomize,
// reset, and typed controls (float/number slider, editable int spinbox,
// bool switch, enum combo, color button, and optional image picker).
Column {
    id: root

    required property var parameters
    required property var currentValues
    property string effectId: ""
    property var lockedParams: ({})
    property var overriddenParams: ({})
    property var resetValues: ({})
    property bool hasPreset: false
    property bool supportsSingleParamClear: false
    property bool enableLocking: true
    property bool enableRandomize: true
    property bool enableReset: enableRandomize
    property bool enableImage: false
    property bool enableGroups: true
    property bool subjectMissing: false
    // What the parameters are for, when a page has more than one editor.
    property string subject: ""
    property bool compact: true
    // For an editor with little space for the names: the places of the reset button and of the longest number stay
    // free, and the tracks are shorter.
    property bool reservesReset: false
    property real trackWidth: 190
    property int expandedGroupIndex: 0

    property bool _syncingSpinBoxes: false

    signal valueChanged(string effectId, string paramId, var value)
    signal paramResetRequested(string effectId, string paramId)
    signal randomizeRequested(var rolled)
    signal resetRequested(var defaults)
    signal lockToggled(string paramId, bool locked)
    signal lockAllRequested(bool locked)
    signal requestImagePicker(string paramId)

    readonly property var _visibleParams: {
        const list = root.parameters || [];
        const out = [];
        for (let i = 0; i < list.length; ++i) {
            const p = list[i];
            if (!p || !p.id)
                continue;
            if (p.type === "image" && !root.enableImage)
                continue;
            out.push(p);
        }
        return out;
    }

    readonly property var _parameterGroups: {
        if (!root.enableGroups || root._visibleParams.length === 0)
            return [];
        let hasGroups = false;
        for (let i = 0; i < root._visibleParams.length; ++i) {
            if (root._visibleParams[i].group) {
                hasGroups = true;
                break;
            }
        }
        if (!hasGroups)
            return [];
        const defaultGroup = PlacementI18n.i18nc("@title:group", "General");
        const groupMap = {};
        const groupOrder = [];
        for (let j = 0; j < root._visibleParams.length; ++j) {
            const p = root._visibleParams[j];
            const gName = p.group || defaultGroup;
            if (!groupMap[gName]) {
                groupMap[gName] = [];
                groupOrder.push(gName);
            }
            groupMap[gName].push(p);
        }
        const out = [];
        for (let k = 0; k < groupOrder.length; ++k) {
            const name = groupOrder[k];
            out.push({
                "name": name,
                "params": groupMap[name]
            });
        }
        return out;
    }

    readonly property bool _hasAnyLocked: {
        if (!root.lockedParams)
            return false;
        const keys = Object.keys(root.lockedParams);
        for (let i = 0; i < keys.length; ++i) {
            if (root.lockedParams[keys[i]] === true)
                return true;
        }
        return false;
    }

    readonly property bool _showToolbar: !root.subjectMissing && root._visibleParams.length > 0 && (root.enableReset || root.enableLocking || root.enableRandomize)

    function _numberOr(value: var, fallback: real): real {
        if (value === undefined || value === null)
            return fallback;
        const n = Number(value);
        return isFinite(n) ? n : fallback;
    }

    readonly property int _maxDecimals: 3

    // The number of decimals that shows a number in full, up to a limit.
    function _decimalsOf(number: real, limit: int): int {
        for (let decimals = 0; decimals < limit; ++decimals) {
            const scaled = number * Math.pow(10, decimals);
            if (Math.abs(scaled - Math.round(scaled)) < 1e-6 * Math.max(1, Math.abs(scaled)))
                return decimals;
        }
        return limit;
    }

    // The steps start at the minimum, so its decimals count. The value counts too, because the user
    // can have a value between two steps.
    function _sliderDecimals(step: real, from: real, value: real): int {
        const forStep = isFinite(step) && step > 0 ? root._decimalsOf(step, root._maxDecimals) : 2;
        return Math.max(forStep, Math.max(root._decimalsOf(from, root._maxDecimals), root._decimalsOf(value, root._maxDecimals)));
    }

    // A pack can leave out the step of a number. The range then has at least 100 steps, see _rangeStep().
    function _hasStep(param: var): bool {
        return root._numberOr(param ? param.step : 0, 0) > 0;
    }

    function _sliderStep(param: var, from: real, to: real): real {
        return root._hasStep(param) ? Number(param.step) : root._rangeStep(Math.abs(to - from));
    }

    // A hundredth of the range, rounded down to 1, 2 or 5 times a power of ten.
    function _rangeStep(range: real): real {
        if (!(range > 0))
            return 0;
        // A range such as 1.1 - 0.1 can be a little below its real value.
        const hundredth = range / 100 * (1 + 1e-9);
        const exponent = Math.floor(Math.log10(hundredth));
        const lead = hundredth / Math.pow(10, exponent);
        const digit = lead >= 5 ? 5 : lead >= 2 ? 2 : 1;
        return exponent < 0 ? digit / Math.pow(10, -exponent) : digit * Math.pow(10, exponent);
    }

    // For a slider without a step from the pack: two steps never show the same number, up to six decimals. A value
    // between two steps shows rounded, so the number has the same width at each value.
    function _rangeDecimals(step: real, from: real): int {
        // Qt 6.12 compiles Math.max() with three numbers wrong: 0, -1 and 0 give -1.
        const forStep = step > 0 ? Math.max(0, Math.ceil(-Math.log10(step) - 1e-9)) : 0;
        return Math.max(Math.min(forStep, 6), root._decimalsOf(from, root._maxDecimals));
    }

    function _paramValue(param: var): var {
        if (!param)
            return undefined;
        if (root.currentValues && root.currentValues[param.id] !== undefined)
            return root.currentValues[param.id];
        return param.default;
    }

    function _isLocallyOverridden(param: var): bool {
        if (!param || !param.id || !root.overriddenParams)
            return false;
        return root.overriddenParams[param.id] === true;
    }

    function _inheritedHint(param: var): string {
        if (!param || !param.id || !root.overriddenParams)
            return "";
        const mark = root.overriddenParams[param.id];
        if (typeof mark === "string")
            return mark;
        // A row with a reset button already shows the change.
        return mark === true && root.hasPreset && !root.supportsSingleParamClear ? PlacementI18n.i18nc("@info:tooltip", "Changed here, on top of the selected preset.") : "";
    }

    function _differsFromDefault(param: var): bool {
        if (!param || param.default === undefined)
            return false;
        const cur = root._paramValue(param);
        const def = param.default;
        const pType = String(param.type || "");
        if (pType === "float" || pType === "number")
            return Math.abs(root._numberOr(cur, 0) - root._numberOr(def, 0)) > 1e-9;
        if (pType === "int")
            return Math.round(root._numberOr(cur, 0)) !== Math.round(root._numberOr(def, 0));
        if (pType === "bool")
            return Boolean(cur) !== Boolean(def);
        if (pType === "color")
            return String(cur || "").toUpperCase() !== String(def || "").toUpperCase();
        return String(cur ?? "") !== String(def ?? "");
    }

    function _isRowModified(param: var): bool {
        if (!param || !param.id)
            return false;
        if (root.hasPreset)
            return root.supportsSingleParamClear && root._isLocallyOverridden(param);
        return root._differsFromDefault(param);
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

    function _visitParamRows(callback: var): void {
        if (root._parameterGroups.length === 0) {
            for (let i = 0; i < flatRepeater.count; ++i) {
                const row = flatRepeater.itemAt(i);
                if (row)
                    callback(row);
            }
            return;
        }
        for (let g = 0; g < groupRepeater.count; ++g) {
            const groupItem = groupRepeater.itemAt(g);
            if (!groupItem || !groupItem.paramRepeater)
                continue;
            const rep = groupItem.paramRepeater;
            for (let i = 0; i < rep.count; ++i) {
                const row = rep.itemAt(i);
                if (row)
                    callback(row);
            }
        }
    }

    function _clearParamSpinFocus(onlyParamId: string): void {
        try {
            root._syncingSpinBoxes = true;
            root._visitParamRows(row => {
                if (row._pType !== "int")
                    return;
                if (onlyParamId.length > 0 && row._pId !== onlyParamId)
                    return;
                if (row.controlItem)
                    row.controlItem.focus = false;
            });
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _syncParamSpinEditors(onlyParamId: string): void {
        root._visitParamRows(row => {
            if (row._pType !== "int" || !row.controlItem)
                return;
            if (onlyParamId.length > 0 && row._pId !== onlyParamId)
                return;
            const fb = Math.round(root._numberOr(row.modelData ? row.modelData.default : 0, 0));
            const targetVal = Math.round(root._numberOr(root._paramValue(row.modelData), fb));
            root._syncSpinEditor(row.controlItem, targetVal);
        });
    }

    // The name of a control for a screen reader, with the subject when a page has more than one editor.
    function _named(text: string): string {
        return root.subject === "" ? text : PlacementI18n.i18nc("@label %1 is a setting, %2 is an animation event", "%1, %2", text, root.subject);
    }

    function clearSpinFocus(): void {
        root._clearParamSpinFocus("");
    }

    function syncEditors(): void {
        root._syncParamSpinEditors("");
    }

    function _toggleLock(paramId: string): void {
        const next = Object.assign({}, root.lockedParams || {});
        const nowLocked = next[paramId] !== true;
        if (nowLocked)
            next[paramId] = true;
        else
            delete next[paramId];
        root.lockedParams = next;
        root.lockToggled(paramId, nowLocked);
    }

    function _toggleAllLocks(): void {
        const nextLocked = !root._hasAnyLocked;
        const next = {};
        if (nextLocked) {
            const list = root.parameters || [];
            for (let i = 0; i < list.length; ++i) {
                const p = list[i];
                if (p && p.id !== undefined && p.type !== "image")
                    next[p.id] = true;
            }
        }
        root.lockedParams = next;
        root.lockAllRequested(nextLocked);
    }

    function _rollParam(param: var): var {
        switch (param.type) {
        case "number":
        case "float":
            {
                const minF = root._numberOr(param.min, 0);
                const maxF = root._numberOr(param.max, 1);
                const stepF = root._numberOr(param.step, 0);
                let f = minF + Math.random() * (maxF - minF);
                if (stepF > 0) {
                    f = Math.round(f / stepF) * stepF;
                    f = Math.min(maxF, Math.max(minF, f));
                }
                return f;
            }
        case "int":
            {
                const minI = Math.round(root._numberOr(param.min, 0));
                const maxI = Math.round(root._numberOr(param.max, 100));
                return Math.min(maxI, Math.max(minI, Math.floor(minI + Math.random() * (maxI - minI + 1))));
            }
        case "bool":
            return Math.random() < 0.5;
        case "enum":
            {
                const opts = param.enumOptions || [];
                return opts.length > 0 ? opts[Math.floor(Math.random() * opts.length)] : param.default;
            }
        case "color":
            {
                const r = Math.floor(Math.random() * 256).toString(16).padStart(2, "0");
                const g = Math.floor(Math.random() * 256).toString(16).padStart(2, "0");
                const b = Math.floor(Math.random() * 256).toString(16).padStart(2, "0");
                return ("#FF" + r + g + b).toUpperCase();
            }
        default:
            return param.default;
        }
    }

    // The size of a vector image is in a key that the schema does not have. It stays with its image.
    function _keepImageSize(next: var, paramId: string): void {
        const key = paramId + "_svgSize";
        if (root.currentValues && root.currentValues[key] !== undefined)
            next[key] = root.currentValues[key];
    }

    function _computeRandomized(): var {
        const next = {};
        const list = root.parameters || [];
        for (let i = 0; i < list.length; ++i) {
            const p = list[i];
            if (!p || p.id === undefined)
                continue;
            if ((root.lockedParams && root.lockedParams[p.id] === true) || p.type === "image") {
                const preserved = root._paramValue(p);
                if (preserved !== undefined)
                    next[p.id] = preserved;
                if (p.type === "image")
                    root._keepImageSize(next, p.id);
                continue;
            }
            const rolled = root._rollParam(p);
            if (rolled !== undefined)
                next[p.id] = rolled;
        }
        return next;
    }

    function _computeDefaults(): var {
        const next = {};
        const list = root.parameters || [];
        for (let i = 0; i < list.length; ++i) {
            const p = list[i];
            if (!p || p.id === undefined)
                continue;
            const locked = Boolean(root.lockedParams && root.lockedParams[p.id] === true);
            const target = locked ? root._paramValue(p) : p.default;
            if (target !== undefined)
                next[p.id] = target;
            if (locked && p.type === "image")
                root._keepImageSize(next, p.id);
        }
        return next;
    }

    function _resetSingleParam(param: var): void {
        if (!param || !param.id)
            return;
        const paramId = String(param.id);
        root._clearParamSpinFocus(paramId);
        if (root.hasPreset && root.supportsSingleParamClear) {
            root.paramResetRequested(root.effectId, paramId);
        } else {
            const target = (root.resetValues && root.resetValues[paramId] !== undefined) ? root.resetValues[paramId] : param.default;
            if (target !== undefined)
                root.valueChanged(root.effectId, paramId, target);
        }
        root._syncParamSpinEditors(paramId);
    }

    width: parent ? parent.width : 0
    spacing: 0

    // The name of a parameter that the row cuts, its description, from the author of the pack, and the source of a
    // value that the assignment inherits. A row has no text for the last two. The item covers the row and takes no press.
    component ParamTip: Item {
        id: paramTip

        required property var row

        parent: row
        anchors.fill: parent

        HoverHandler {
            id: rowHover
        }

        HoverTip {
            objectName: "paramTip_" + paramTip.row._pId
            text: [paramTip.row.textCut ? paramTip.row.text : "", String(paramTip.row.modelData?.description ?? ""), root._inheritedHint(paramTip.row.modelData)].filter(part => part !== "").join("\n")
            shown: rowHover.hovered
        }
    }

    // Toolbar row
    SettingRow {
        objectName: "shaderParamsToolbarRow"
        width: parent.width
        visible: root._showToolbar
        text: PlacementI18n.i18n("Parameters")
        accessibleName: root._named(text)

        Row {
            spacing: Metrics.space6

            TipIconButton {
                objectName: "resetParamsButton"
                visible: root.enableReset
                iconName: "restart"
                text: PlacementI18n.i18n("Reset parameters")
                Accessible.name: root._named(text)
                onClicked: {
                    root._clearParamSpinFocus("");
                    root.resetRequested(root._computeDefaults());
                    root._syncParamSpinEditors("");
                }
            }

            TipIconButton {
                objectName: "lockAllParamsButton"
                visible: root.enableLocking
                iconName: root._hasAnyLocked ? "lock" : "unlock"
                color: root._hasAnyLocked ? Theme.accent : Theme.muted
                text: root._hasAnyLocked ? PlacementI18n.i18n("Unlock all parameters") : PlacementI18n.i18n("Lock all parameters")
                Accessible.name: root._named(text)
                onClicked: root._toggleAllLocks()
            }

            TipIconButton {
                objectName: "randomizeParamsButton"
                visible: root.enableRandomize
                iconName: "sync"
                text: PlacementI18n.i18n("Randomize parameters")
                Accessible.name: root._named(text)
                onClicked: {
                    root._clearParamSpinFocus("");
                    root.randomizeRequested(root._computeRandomized());
                    root._syncParamSpinEditors("");
                }
            }
        }
    }

    // Flat parameter rows (when ungrouped)
    Repeater {
        id: flatRepeater

        model: root._parameterGroups.length === 0 ? root._visibleParams : []

        ParamRow {
            id: flatRow

            required property var modelData
            required property int index

            readonly property string _pType: flatRow.modelData ? String(flatRow.modelData.type || "") : ""
            readonly property string _pId: flatRow.modelData ? String(flatRow.modelData.id || "") : ""
            readonly property string _pName: flatRow.modelData ? String(flatRow.modelData.name || flatRow.modelData.id || "") : ""
            readonly property bool _isNumber: _pType === "float" || _pType === "number"
            readonly property Item controlItem: flatControlLoader.item

            objectName: "paramRow_" + flatRow._pId
            width: root.width
            text: flatRow._pName
            accessibleName: root._named(flatRow._pName)
            lockable: root.enableLocking && flatRow._pType !== "image"
            modified: root._isRowModified(flatRow.modelData)
            reservesReset: root.reservesReset
            Accessible.description: [String(flatRow.modelData?.description ?? ""), root._inheritedHint(flatRow.modelData)].filter(part => part !== "").join(" ")
            onLockToggled: root._toggleLock(flatRow._pId)
            onReset: root._resetSingleParam(flatRow.modelData)

            ParamTip {
                row: flatRow
            }

            Binding {
                target: flatRow
                property: "locked"
                value: Boolean(root.lockedParams && root.lockedParams[flatRow._pId] === true)
                restoreMode: Binding.RestoreNone
            }

            Loader {
                id: flatControlLoader

                readonly property var paramData: flatRow.modelData
                readonly property string paramId: flatRow._pId
                readonly property string paramName: flatRow._pName

                sourceComponent: {
                    if (flatRow._isNumber)
                        return floatParamComp;
                    if (flatRow._pType === "int")
                        return intParamComp;
                    if (flatRow._pType === "bool")
                        return boolParamComp;
                    if (flatRow._pType === "enum")
                        return enumParamComp;
                    if (flatRow._pType === "color")
                        return colorParamComp;
                    if (flatRow._pType === "image")
                        return imageParamComp;
                    return null;
                }
            }
        }
    }

    // Grouped parameter rows (when enableGroups && groups exist)
    Repeater {
        id: groupRepeater

        model: root._parameterGroups

        ExpandRow {
            id: groupRow

            required property var modelData
            required property int index

            readonly property alias paramRepeater: groupedParamsRepeater

            objectName: "paramGroup_" + groupRow.index
            width: root.width
            text: groupRow.modelData ? String(groupRow.modelData.name || "") : ""
            onExpandedChanged: {
                if (expanded && root.expandedGroupIndex !== groupRow.index)
                    root.expandedGroupIndex = groupRow.index;
                else if (!expanded && root.expandedGroupIndex === groupRow.index)
                    root.expandedGroupIndex = -1;
            }

            Binding {
                target: groupRow
                property: "expanded"
                value: root.expandedGroupIndex === groupRow.index
                restoreMode: Binding.RestoreNone
            }

            Repeater {
                id: groupedParamsRepeater

                model: groupRow.modelData ? (groupRow.modelData.params || []) : []

                ParamRow {
                    id: groupedRow

                    required property var modelData
                    required property int index

                    readonly property string _pType: groupedRow.modelData ? String(groupedRow.modelData.type || "") : ""
                    readonly property string _pId: groupedRow.modelData ? String(groupedRow.modelData.id || "") : ""
                    readonly property string _pName: groupedRow.modelData ? String(groupedRow.modelData.name || groupedRow.modelData.id || "") : ""
                    readonly property bool _isNumber: _pType === "float" || _pType === "number"
                    readonly property Item controlItem: groupedControlLoader.item

                    objectName: "paramRow_" + groupedRow._pId
                    width: parent ? parent.width : root.width
                    text: groupedRow._pName
                    accessibleName: root._named(groupedRow._pName)
                    lockable: root.enableLocking && groupedRow._pType !== "image"
                    modified: root._isRowModified(groupedRow.modelData)
                    reservesReset: root.reservesReset
                    Accessible.description: [String(groupedRow.modelData?.description ?? ""), root._inheritedHint(groupedRow.modelData)].filter(part => part !== "").join(" ")
                    onLockToggled: root._toggleLock(groupedRow._pId)
                    onReset: root._resetSingleParam(groupedRow.modelData)

                    ParamTip {
                        row: groupedRow
                    }

                    Binding {
                        target: groupedRow
                        property: "locked"
                        value: Boolean(root.lockedParams && root.lockedParams[groupedRow._pId] === true)
                        restoreMode: Binding.RestoreNone
                    }

                    Loader {
                        id: groupedControlLoader

                        readonly property var paramData: groupedRow.modelData
                        readonly property string paramId: groupedRow._pId
                        readonly property string paramName: groupedRow._pName

                        sourceComponent: {
                            if (groupedRow._isNumber)
                                return floatParamComp;
                            if (groupedRow._pType === "int")
                                return intParamComp;
                            if (groupedRow._pType === "bool")
                                return boolParamComp;
                            if (groupedRow._pType === "enum")
                                return enumParamComp;
                            if (groupedRow._pType === "color")
                                return colorParamComp;
                            if (groupedRow._pType === "image")
                                return imageParamComp;
                            return null;
                        }
                    }
                }
            }
        }
    }

    // ── Parameter control delegates ──────────────────────────────────────
    Component {
        id: floatParamComp

        Style.Slider {
            id: paramFloatSlider

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""

            objectName: "paramSlider_" + paramId
            // The number of the value is in the inset at the end of the track.
            implicitWidth: root.trackWidth + leftInset + rightInset
            from: root._numberOr(paramData ? paramData.min : 0, 0)
            to: root._numberOr(paramData ? paramData.max : 1, 1)
            stepSize: root._sliderStep(paramData, from, to)
            Accessible.name: root._named(paramName)
            onMoved: root.valueChanged(root.effectId, paramId, value)

            Binding {
                target: paramFloatSlider
                property: "value"
                value: {
                    const fb = root._numberOr(paramFloatSlider.paramData ? paramFloatSlider.paramData.default : 0.5, 0.5);
                    return root._numberOr(root._paramValue(paramFloatSlider.paramData), fb);
                }
                when: !paramFloatSlider.pressed
                restoreMode: Binding.RestoreNone
            }

            // A drag keeps the number of decimals, because the width of the track depends on it.
            Binding {
                target: paramFloatSlider
                property: "decimals"
                value: root._hasStep(paramFloatSlider.paramData) ? root._sliderDecimals(paramFloatSlider.stepSize, paramFloatSlider.from, paramFloatSlider.value) : root._rangeDecimals(paramFloatSlider.stepSize, paramFloatSlider.from)
                when: !paramFloatSlider.pressed
                restoreMode: Binding.RestoreNone
            }

            // A drag can give a value between the steps of the pack, which has more decimals. The SettingGroup also
            // counts the number of a hidden slider, so the name does not get shorter then.
            Loader {
                active: root.reservesReset && root._hasStep(paramFloatSlider.paramData)
                visible: false
                sourceComponent: Style.Slider {
                    from: paramFloatSlider.from
                    to: paramFloatSlider.to
                    decimals: root._maxDecimals
                }
            }
        }
    }

    Component {
        id: intParamComp

        Style.SpinBox {
            id: paramIntSpin

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""
            readonly property int minVal: Math.round(root._numberOr(paramData ? paramData.min : 0, 0))
            readonly property int maxVal: Math.round(root._numberOr(paramData ? paramData.max : 100, 100))

            objectName: "paramSpin_" + paramId
            width: 132
            from: minVal
            to: maxVal
            stepSize: Math.max(1, Math.round(root._numberOr(paramData ? paramData.step : 1, 1)))
            editable: true
            validator: null
            // Return applies the number. The dialog around the editor must not take it as its answer.
            Keys.onReturnPressed: event => event.accepted = true
            Keys.onEnterPressed: event => event.accepted = true
            valueFromText: (text, locale) => root._parseIntSpin(text, locale, paramIntSpin.value, paramIntSpin.minVal, paramIntSpin.maxVal)
            Accessible.name: root._named(paramName)
            onValueModified: {
                if (root._syncingSpinBoxes)
                    return;
                root.valueChanged(root.effectId, paramId, value);
            }

            Binding {
                target: paramIntSpin
                property: "value"
                value: {
                    const fb = Math.round(root._numberOr(paramIntSpin.paramData ? paramIntSpin.paramData.default : 0, 0));
                    return Math.round(root._numberOr(root._paramValue(paramIntSpin.paramData), fb));
                }
                when: !paramIntSpin.activeFocus
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: boolParamComp

        Style.Switch {
            id: paramBoolSwitch

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""

            objectName: "paramSwitch_" + paramId
            Accessible.name: root._named(paramName)
            onToggled: root.valueChanged(root.effectId, paramId, checked)

            Binding {
                target: paramBoolSwitch
                property: "checked"
                value: Boolean(root._paramValue(paramBoolSwitch.paramData) ?? false)
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: enumParamComp

        Style.ComboBox {
            id: paramEnumCombo

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""
            readonly property var enumOpts: paramData && paramData.enumOptions ? paramData.enumOptions : []

            function _enumIndex(): int {
                const val = root._paramValue(paramEnumCombo.paramData);
                return enumOpts.indexOf(val);
            }

            objectName: "paramCombo_" + paramId
            width: 180
            model: enumOpts
            // The pack can lose an option that an assignment still has. The combo box then shows the stored value.
            displayText: currentIndex >= 0 ? currentText : String(root._paramValue(paramData) ?? "")
            Accessible.name: root._named(paramName)
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = _enumIndex();
            }
            onActivated: idx => {
                if (idx >= 0 && idx < enumOpts.length)
                    root.valueChanged(root.effectId, paramId, enumOpts[idx]);
            }

            Binding {
                target: paramEnumCombo
                property: "currentIndex"
                value: paramEnumCombo._enumIndex()
                when: !paramEnumCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "width"
                value: Math.max(paramEnumCombo.width, 220)
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "x"
                value: paramEnumCombo.width - paramEnumCombo.popup.width
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: paramEnumCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: colorParamComp

        ColorButton {
            id: paramColorBtn

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""

            objectName: "paramColor_" + paramId
            text: paramName
            Accessible.name: root._named(paramName)
            alpha: true
            onEdited: root.valueChanged(root.effectId, paramId, root._toHexArgb(color))

            Binding {
                target: paramColorBtn
                property: "color"
                value: String(root._paramValue(paramColorBtn.paramData) || Theme.accent)
                when: !paramColorBtn.open
                restoreMode: Binding.RestoreNone
            }
        }
    }

    Component {
        id: imageParamComp

        Column {
            id: imageField

            readonly property var paramData: parent ? parent.paramData : null
            readonly property string paramId: parent ? parent.paramId : ""
            readonly property string paramName: parent ? parent.paramName : ""
            readonly property string path: String(root._paramValue(paramData) || "")
            // The renderer reads the size of a vector image from the key next to the path.
            readonly property string sizeKey: paramId + "_svgSize"
            readonly property bool vector: /\.svgz?$/i.test(path)

            spacing: Metrics.space6

            Row {
                anchors.right: parent.right
                spacing: Metrics.space6

                PushButton {
                    objectName: "paramImage_" + imageField.paramId
                    width: Math.min(implicitWidth, 200)
                    text: imageField.path === "" ? PlacementI18n.i18nc("@action:button", "Choose image…") : imageField.path.substring(imageField.path.lastIndexOf("/") + 1)
                    Accessible.name: root._named(PlacementI18n.i18nc("@action:button %1 is a shader parameter", "Choose image for %1", imageField.paramName))
                    Accessible.description: imageField.path
                    onClicked: root.requestImagePicker(imageField.paramId)
                }

                TipIconButton {
                    objectName: "paramImageClear_" + imageField.paramId
                    anchors.verticalCenter: parent.verticalCenter
                    visible: imageField.path !== ""
                    iconName: "close"
                    text: PlacementI18n.i18nc("@action:button", "Clear image")
                    onClicked: root.valueChanged(root.effectId, imageField.paramId, "")
                }
            }

            Style.SpinBox {
                id: imageSizeSpin

                objectName: "paramImageSize_" + imageField.paramId
                anchors.right: parent.right
                visible: imageField.vector
                width: 132
                from: 64
                to: 4096
                stepSize: 128
                suffix: "px"
                editable: true
                Keys.onReturnPressed: event => event.accepted = true
                Keys.onEnterPressed: event => event.accepted = true
                Accessible.name: root._named(PlacementI18n.i18nc("@label:spinbox %1 is a shader parameter", "Longest side of %1", imageField.paramName))
                onValueModified: root.valueChanged(root.effectId, imageField.sizeKey, value)

                Binding {
                    target: imageSizeSpin
                    property: "value"
                    value: Math.round(root._numberOr(root.currentValues ? root.currentValues[imageField.sizeKey] : undefined, 1024))
                    when: !imageSizeSpin.activeFocus
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }
}
