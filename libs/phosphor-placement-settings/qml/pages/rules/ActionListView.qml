// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Read-only display of a rule's actions list, the "THEN" half of
 *        the rule preview.
 *
 * Mirrors `MatchExpressionView` structurally for visual consistency: each
 * action renders at depth-1 in a flat tree, with a vertical guide and
 * L-stub at column 0 plus an accent bullet at the row's content edge. The
 * row carries a strong action-type label, then a sequence of
 * `LABEL value-pill` pairs (one per parameter), all aligned in tabular
 * columns that line up with the WHEN section's operator and value-pill
 * columns above.
 */
ColumnLayout {
    id: root

    /// The actions list: `[{ type, ...params }, ...]`.
    required property var actionsJson
    /// Cached `controller.actionTypes()` table.
    required property var actionTypeOptions
    /// The composite app-settings surface. May be null while the page is
    /// still wiring things up (resolution falls back to the raw wire string).
    property var appSettings: null
    /// Bumped whenever either preset bridge reports a change, so the summary
    /// rows below re-resolve a preset NAME they read imperatively.
    property int _presetRev: 0

    Connections {
        target: root.appSettings ? root.appSettings.animationPresets : null
        function onPresetsChanged() {
            ++root._presetRev;
        }
    }
    Connections {
        target: root.appSettings ? root.appSettings.overlayPresets : null
        function onPresetsChanged() {
            ++root._presetRev;
        }
    }

    /// Tree visualization constants, kept in lockstep with MatchExpressionView.
    readonly property real _indentStep: Metrics.space24
    readonly property color _guideColor: Theme.tint(Theme.muted, 0.4)
    readonly property int _guideThickness: 2

    /// Look up the `{ value, label, params }` entry for a wire type
    /// string, or null when the type isn't in the registry.
    function _typeEntry(typeWire: string): var {
        for (let i = 0; i < root.actionTypeOptions.length; ++i) {
            if (root.actionTypeOptions[i].value === typeWire)
                return root.actionTypeOptions[i];
        }
        return null;
    }

    /// Wire → label resolver for an action type.
    function _typeLabel(typeWire: string): string {
        const e = root._typeEntry(typeWire);
        return e ? e.label : typeWire;
    }

    /// The param descriptor list for an action type (empty when unknown).
    function _paramsFor(typeWire: string): var {
        const e = root._typeEntry(typeWire);
        return e ? e.params : [];
    }

    /// The advisory `max` a param descriptor publishes, or no cap when absent.
    function _paramBound(param: var): real {
        return param && param.max !== undefined ? param.max : Number.POSITIVE_INFINITY;
    }

    /// True when `raw` is a JS Array or a Qt QVariantList sequence.
    function _isListLike(raw: var): bool {
        return Array.isArray(raw) || (raw !== null && typeof raw === "object" && typeof raw.length === "number");
    }

    /// The SnapToZone target entries of `action` under `param` that the
    /// validator accepts, deduplicated.
    function _validZoneTargets(param: var, action: var): var {
        const raw = action ? action[param.key] : undefined;
        if (!root._isListLike(raw))
            return [];
        const out = [];
        const seen = Object.create(null);
        const max = root._paramBound(param);
        for (let i = 0; i < raw.length; ++i) {
            if (param.kind === "zoneOrdinals") {
                if (typeof raw[i] !== "number")
                    continue;
                const n = raw[i];
                if (Number.isInteger(n) && n >= 1 && n <= max && !seen[n]) {
                    seen[n] = true;
                    out.push(n);
                }
            } else if (param.kind === "zoneNames") {
                const name = typeof raw[i] === "string" ? raw[i].trim() : "";
                const key = name.toLowerCase();
                if (name.length > 0 && name.length <= max && !seen[key]) {
                    seen[key] = true;
                    out.push(name);
                }
            }
        }
        return out;
    }

    /// Whether a param row renders at all.
    function _paramVisible(param: var, action: var): bool {
        if (param.kind !== "zoneOrdinals" && param.kind !== "zoneNames")
            return true;
        return root._validZoneTargets(param, action).length > 0;
    }

    /// Resolve a single param value to the user-facing string the rule editor
    /// would show.
    function _resolveParamValue(param: var, action: var): string {
        const raw = action[param.key];
        if (raw === undefined || raw === null)
            return "";

        const kind = param.kind;
        const rawStr = String(raw);
        if (rawStr === "" && param.emptyLabel)
            return param.emptyLabel;
        if (kind === "enum") {
            const opts = param.options || [];
            for (let i = 0; i < opts.length; ++i) {
                if (opts[i].value === raw)
                    return opts[i].label;
            }
            return rawStr;
        }
        if ((kind === "scrollingTemplate" || kind === "snappingLayout" || kind === "tilingAlgorithm") && (rawStr === "none" || (kind === "tilingAlgorithm" && rawStr === "autotile:none"))) {
            return PlacementI18n.i18nc("@item rule action layout value, explicitly none at all", "None");
        }
        if (kind === "snappingLayout" || kind === "tilingAlgorithm" || kind === "scrollingTemplate" || kind === "overlayLayout") {
            const layouts = root.appSettings && root.appSettings.layouts ? root.appSettings.layouts : [];
            let candidates = [raw];
            if (kind === "tilingAlgorithm" && rawStr.indexOf("autotile:") !== 0)
                candidates = ["autotile:" + rawStr, rawStr];
            for (let c = 0; c < candidates.length; ++c) {
                for (let j = 0; j < layouts.length; ++j) {
                    if (layouts[j].id === candidates[c]) {
                        const name = layouts[j].displayName;
                        return name ? name : rawStr;
                    }
                }
            }
            return rawStr;
        }
        if (kind === "animationEvent") {
            const controller = root.appSettings ? root.appSettings.animationsController : null;
            if (!controller)
                return rawStr;

            const sections = controller.eventSections() || [];
            for (let s = 0; s < sections.length; ++s) {
                const paths = sections[s].paths || [];
                for (let p = 0; p < paths.length; ++p) {
                    if (paths[p].path === raw && !paths[p].isCategory)
                        return PlacementI18n.i18nc("animation section, then the event inside it", "%1 · %2", sections[s].label, paths[p].label);
                }
            }
            return rawStr;
        }
        if (kind === "shaderEffect") {
            const animCtl = root.appSettings ? root.appSettings.animationsController : null;
            if (!animCtl)
                return rawStr;

            const effects = animCtl.availableShaderEffects() || [];
            for (let k = 0; k < effects.length; ++k) {
                if (effects[k].id === raw)
                    return effects[k].name;
            }
            return rawStr;
        }
        if (kind === "decorationChain") {
            const chainIds = raw || [];
            if (!chainIds.length)
                return PlacementI18n.i18nc("@item no decoration packs in the chain", "None");
            const decoCtl = root.appSettings ? root.appSettings.decorationPage : null;
            const packs = decoCtl ? (decoCtl.availableShaderEffects() || []) : [];
            const names = [];
            for (let ci = 0; ci < chainIds.length; ++ci) {
                let packName = chainIds[ci];
                for (let pj = 0; pj < packs.length; ++pj) {
                    if (packs[pj].id === chainIds[ci]) {
                        packName = packs[pj].name;
                        break;
                    }
                }
                names.push(packName);
            }
            return names.join(", ");
        }
        if (kind === "overlayShader") {
            const ssCtl = root.appSettings ? root.appSettings.overlaysPage : null;
            if (!ssCtl)
                return rawStr;

            const overlayEffects = ssCtl.availableShaderEffects() || [];
            for (let oe = 0; oe < overlayEffects.length; ++oe) {
                if (overlayEffects[oe].id === raw)
                    return overlayEffects[oe].name;
            }
            return rawStr;
        }
        if (kind === "shaderPreset") {
            void root._presetRev;
            if (raw && typeof raw === "object") {
                const packIds = Object.keys(raw);
                if (packIds.length === 0)
                    return "";
                return PlacementI18n.i18ncp("@info:status number of decoration layers with a preset", "%n layer with a preset", "%n layers with a preset", packIds.length);
            }
            if (rawStr.length === 0)
                return "";
            const presetBridge = root.appSettings ? (action.type === "overrideOverlayShader" ? root.appSettings.overlayPresets : root.appSettings.animationPresets) : null;
            const packForPreset = action.effectId || "";
            if (!presetBridge || packForPreset.length === 0)
                return "";
            const rows = presetBridge.presetsFor(packForPreset) || [];
            for (let pr = 0; pr < rows.length; ++pr) {
                if (rows[pr].id === rawStr)
                    return rows[pr].name;
            }
            return PlacementI18n.i18nc("@info:status preset that no longer exists", "Missing preset");
        }
        if (kind === "curveEditor") {
            return CurvePresets.curveLabel(rawStr);
        }
        if (kind === "percent") {
            const f = parseFloat(raw);
            if (isFinite(f)) {
                const scale = param.scale || 1;
                const display = f / scale;
                if ((param.min !== undefined && display < param.min) || (param.max !== undefined && display > param.max))
                    return PlacementI18n.i18nc("@item an action value the rule runtime rejects", "(invalid)");
                return PlacementI18n.i18nc("a whole-number percentage", "%1%", Math.round(display));
            }
            return rawStr;
        }
        if (kind === "zoneOrdinals") {
            if (root._isListLike(raw))
                return root._validZoneTargets(param, action).join(", ");
            return rawStr;
        }
        if (kind === "zoneNames") {
            if (root._isListLike(raw))
                return root._validZoneTargets(param, action).map(function (n) {
                    return PlacementI18n.i18nc("a quoted zone name", "“%1”", n);
                }).join(", ");
            return rawStr;
        }
        if (kind === "screenId") {
            const screens = root.appSettings && root.appSettings.screens ? root.appSettings.screens : [];
            const screenId = rawStr.trim();
            for (let s = 0; s < screens.length; ++s) {
                if (screens[s].name === screenId)
                    return screens[s].displayLabel || screens[s].name || rawStr;
            }
            return rawStr;
        }
        if (kind === "workspaceName") {
            const fields = (root.appSettings && root.appSettings.namedEntryFields) || ({
                    "id": "id",
                    "name": "name"
                });
            const declared = (root.appSettings && root.appSettings.namedWorkspaces) || [];
            const normId = function (id) {
                return ("" + (id || "")).trim().replace(/^\{|\}$/g, "").toLowerCase();
            };
            const wantId = normId(action.targetWorkspaceId);
            const wsName = rawStr.trim();
            let live = "";
            if (wantId !== "") {
                for (let w = 0; w < declared.length; ++w) {
                    if (normId(declared[w][fields.id]) === wantId) {
                        live = declared[w][fields.name];
                        break;
                    }
                }
            }
            if (live === "" && wsName && wsName.length <= root._paramBound(param)) {
                for (let x = 0; x < declared.length; ++x) {
                    if (declared[x][fields.name] === wsName) {
                        live = wsName;
                        break;
                    }
                }
            }
            if (live !== "")
                return PlacementI18n.i18nc("a quoted workspace name", "“%1”", live);
            if (!wsName || wsName.length > root._paramBound(param))
                return "";
            return PlacementI18n.i18nc("a quoted workspace name that is no longer declared", "“%1” (not declared)", wsName);
        }
        if (kind === "virtualDesktop") {
            const names = root.appSettings && root.appSettings.virtualDesktopNames ? root.appSettings.virtualDesktopNames : [];
            const num = parseInt(raw, 10);
            if (!(num >= 1) || num > root._paramBound(param))
                return rawStr;
            if (names.length >= num && names[num - 1])
                return PlacementI18n.i18nc("virtual desktop number, then its name", "%1: %2", num, names[num - 1]);
            return String(num);
        }
        if (kind === "color") {
            return rawStr === "accent" ? PlacementI18n.i18n("Accent") : rawStr.toUpperCase();
        }
        if (kind === "bool") {
            const wireOn = raw === true || raw === "true";
            const displayOn = param.invertBool === true ? !wireOn : wireOn;
            return displayOn ? PlacementI18n.i18n("On") : PlacementI18n.i18n("Off");
        }
        return rawStr;
    }

    spacing: 0

    Repeater {
        model: root.actionsJson ? root.actionsJson.length : 0

        delegate: Item {
            id: actionDelegate

            required property int index

            readonly property var _action: root.actionsJson[actionDelegate.index]
            readonly property var _params: root._paramsFor(_action.type)
            readonly property int _firstVisibleParamIndex: {
                for (let i = 0; i < _params.length; ++i) {
                    if (root._paramVisible(_params[i], _action))
                        return i;
                }
                return -1;
            }
            readonly property bool isLastAction: actionDelegate.index === (root.actionsJson ? root.actionsJson.length - 1 : 0)

            Layout.fillWidth: true
            implicitHeight: contentRow.implicitHeight + Metrics.space16

            Canvas {
                id: treeCanvas

                anchors.fill: parent
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onPaint: {
                    const ctx = getContext("2d");
                    ctx.reset();
                    ctx.strokeStyle = root._guideColor;
                    ctx.lineWidth = root._guideThickness;
                    ctx.lineCap = "butt";
                    const x = Math.round(root._indentStep / 2) + 0.5;
                    const rowMid = Math.round(height / 2) + 0.5;
                    const contentLeft = root._indentStep + Metrics.space4;
                    ctx.beginPath();
                    ctx.moveTo(x, 0);
                    ctx.lineTo(x, actionDelegate.isLastAction ? rowMid : height);
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.moveTo(x, rowMid);
                    ctx.lineTo(contentLeft, rowMid);
                    ctx.stroke();
                }

                Connections {
                    function onIsLastActionChanged() {
                        treeCanvas.requestPaint();
                    }

                    target: actionDelegate
                }

                Connections {
                    function on_GuideColorChanged() {
                        treeCanvas.requestPaint();
                    }

                    target: root
                }
            }

            RowLayout {
                id: contentRow

                anchors.left: parent.left
                anchors.leftMargin: root._indentStep + Metrics.space4
                anchors.right: parent.right
                anchors.rightMargin: Metrics.space8
                anchors.verticalCenter: parent.verticalCenter
                spacing: Metrics.space12

                Rectangle {
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: 7
                    implicitHeight: 7
                    radius: width / 2
                    color: Theme.accent
                }

                Text {
                    Layout.alignment: Qt.AlignVCenter
                    Layout.minimumWidth: Math.max(72, 216 - root._indentStep)
                    text: root._typeLabel(actionDelegate._action.type)
                    textFormat: Text.PlainText
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textBody
                    font.weight: Metrics.weightStrong
                    color: Theme.text
                }

                Repeater {
                    model: actionDelegate._params

                    delegate: RowLayout {
                        id: paramRow

                        required property var modelData
                        required property int index

                        spacing: Metrics.space12
                        visible: root._paramVisible(paramRow.modelData, actionDelegate._action)

                        Text {
                            Layout.alignment: Qt.AlignVCenter
                            Layout.minimumWidth: paramRow.index === actionDelegate._firstVisibleParamIndex ? 132 : 0
                            Layout.maximumWidth: 260
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            text: paramRow.modelData.label
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textCaption
                            font.weight: Metrics.weightBody
                            font.capitalization: Font.AllUppercase
                            color: Theme.muted
                        }

                        Rectangle {
                            Layout.alignment: Qt.AlignVCenter
                            implicitWidth: Math.ceil(pillContent.implicitWidth) + Metrics.space16
                            implicitHeight: pillContent.implicitHeight + Metrics.space6
                            Layout.maximumWidth: 340
                            radius: Metrics.radiusInner
                            color: Theme.field
                            border.width: Metrics.lineWidth
                            border.color: Theme.line

                            RowLayout {
                                id: pillContent

                                anchors.centerIn: parent
                                width: Math.min(implicitWidth, Math.max(0, parent.width - Metrics.space16))
                                spacing: Metrics.space6

                                Rectangle {
                                    readonly property string _rawColor: String(actionDelegate._action[paramRow.modelData.key] || "")

                                    visible: paramRow.modelData.kind === "color"
                                    Layout.alignment: Qt.AlignVCenter
                                    implicitWidth: valueLabel.implicitHeight
                                    implicitHeight: valueLabel.implicitHeight
                                    radius: Metrics.space2
                                    color: paramRow.modelData.kind !== "color" ? "transparent" : (_rawColor === "accent" ? Theme.accent : (_rawColor === "" ? Theme.surface : _rawColor))
                                    border.width: Metrics.lineWidth
                                    border.color: Theme.line
                                }

                                Text {
                                    id: valueLabel

                                    Layout.alignment: Qt.AlignVCenter
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    text: root._resolveParamValue(paramRow.modelData, actionDelegate._action)
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textBody
                                    font.weight: Metrics.weightBody
                                    color: Theme.text

                                    HoverHandler {
                                        id: valueHover
                                    }

                                    Style.ToolTip {
                                        text: valueLabel.text
                                        visible: valueLabel.visible && valueHover.hovered && valueLabel.truncated
                                        delay: 500
                                    }
                                }
                            }
                        }
                    }
                }

                StockAnimationConflictChip {
                    action: actionDelegate._action
                    animationsController: root.appSettings ? root.appSettings.animationsController : null
                }

                InertAnimationEventChip {
                    action: actionDelegate._action
                    animationsController: root.appSettings ? root.appSettings.animationsController : null
                }

                Item {
                    Layout.fillWidth: true
                }
            }
        }
    }
}
