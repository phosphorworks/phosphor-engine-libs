// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.zonerendering as ZoneRendering
import org.phosphor.placementsettings

/**
 * @brief Detail dialog for a single shader effect (pack-agnostic).
 *
 * Side-by-side layout inside a modal DialogCard: scrollable metadata,
 * PlacementShaderParamsEditor, and PresetRow on the left while a pinned live
 * preview fills the right (zone, decoration, animation, or pointer).
 */
T.Popup {
    id: root

    property var effect: null
    required property var bridge
    required property QtObject presets
    property QtObject pointerPresets: null
    property int usagesRev: 0
    property Item overlayParent: null
    property Item hostItem: null
    property Item focusReturnItem: null
    property var usageHeaderTextFn: function (count) {
        return count === 1 ? PlacementI18n.i18nc("@info shader usage section header", "Used in 1 event") : PlacementI18n.i18nc("@info shader usage section header", "Used in %1 events", count);
    }
    property var usageCountFn: function (effectId, usages) {
        return usages.length;
    }

    readonly property string _description: effect && typeof effect.description === "string" ? effect.description : ""
    readonly property string _author: effect && effect.author && effect.author.length > 0 ? effect.author : ""
    readonly property string _version: effect && effect.version && effect.version.length > 0 ? effect.version : ""
    readonly property var _usages: {
        void root.usagesRev;
        const id = effect ? effect.id : "";
        if (!id || id.length === 0 || !bridge)
            return [];
        return bridge.shaderEffectUsages(id) || [];
    }
    readonly property int _usageCount: _usages.length > 0 ? usageCountFn(effect.id, _usages) : 0
    readonly property bool _hasParameters: Boolean(effect && effect.parameters && effect.parameters.length > 0)
    readonly property int _paramCount: (effect && effect.parameters) ? effect.parameters.length : 0

    // Percent-encode a local file path for a file:// URL.
    function _encodeFilePath(path: string): string {
        return encodeURI(path).replace(/#/g, "%23").replace(/\?/g, "%3F");
    }

    readonly property string _effectId: effect ? (effect.id || "") : ""
    readonly property var previewController: {
        if (!bridge)
            return null;
        if (_effectId.length > 0 && typeof bridge.previewControllerFor === "function") {
            const scoped = bridge.previewControllerFor(_effectId);
            if (scoped)
                return scoped;
        }
        return bridge.previewController ? bridge.previewController : null;
    }
    readonly property bool _livePreview: previewController !== null && effect !== null
    readonly property string _previewKind: {
        if (!bridge)
            return "";
        if (_effectId.length > 0 && typeof bridge.previewKindFor === "function") {
            const scoped = bridge.previewKindFor(_effectId);
            if (scoped)
                return scoped;
        }
        return bridge.previewKind ? bridge.previewKind : (previewController ? "zone" : "");
    }
    readonly property bool _zonePreview: _livePreview && _previewKind === "zone"
    readonly property bool _decorationPreview: _livePreview && _previewKind === "decoration"
    readonly property bool _animationPreview: _livePreview && _previewKind === "animation"
    readonly property bool _pointerPreview: _livePreview && _previewKind === "pointer"

    readonly property string _zoneWallpaperUrl: {
        if (!_zonePreview || !previewController)
            return "";
        const p = previewController.wallpaperPath() || "";
        return p.length > 0 ? "file://" + _encodeFilePath(p) : "";
    }

    // Transient (non-persisted) state driving the preview.
    property var _liveParams: ({})
    property var _lockedParams: ({})
    property var _shaderInfo: ({})
    property var _translatedParams: ({})
    readonly property int _zonePreviewWidth: Math.max(1, Math.round(livePreviewPane.width))
    on_ZonePreviewWidthChanged: _recompute()

    property string _browsePresetId: ""
    property var _presetNamedKeys: []
    property var _appliedValues: ({})

    readonly property QtObject _presetBridge: {
        if (root._pointerPreview)
            return root.pointerPresets;
        if (root._animationPreview || root._decorationPreview || root._zonePreview)
            return root.presets;
        return null;
    }

    function _applyPresetToPreview(presetId: string): void {
        if (!root._presetBridge || !root.effect)
            return;
        const preset = presetId.length > 0 ? root._presetBridge.presetParams(root.effect.id, presetId) : ({});
        const next = {};
        const defs = (root.effect && root.effect.parameters) ? root.effect.parameters : [];
        for (let i = 0; i < defs.length; ++i) {
            const def = defs[i];
            if (!def || !def.id)
                continue;
            next[def.id] = (preset[def.id] !== undefined) ? preset[def.id] : def["default"];
        }
        root._liveParams = next;
        root._presetNamedKeys = Object.keys(preset);
        root._appliedValues = next;
        root._recompute();
    }

    function _sameValue(a: var, b: var): bool {
        if (typeof a === "number" && typeof b === "number")
            return Math.abs(a - b) < 0.0001;
        return String(a) === String(b);
    }

    readonly property var _presetSaveValues: {
        const live = root._liveParams || {};
        const applied = root._appliedValues || {};
        const named = root._presetNamedKeys || [];
        const out = {};
        for (let i = 0; i < named.length; ++i) {
            if (live[named[i]] !== undefined)
                out[named[i]] = live[named[i]];
        }
        for (const key in live) {
            if (applied[key] === undefined || !root._sameValue(live[key], applied[key]))
                out[key] = live[key];
        }
        return out;
    }

    readonly property var _presetOverrides: {
        if (root._browsePresetId.length === 0)
            return ({});
        const live = root._liveParams || {};
        const applied = root._appliedValues || {};
        const out = {};
        for (const key in live) {
            if (applied[key] !== undefined && !root._sameValue(live[key], applied[key]))
                out[key] = true;
        }
        return out;
    }

    // Shared preview lifecycle flags (written only by _teardownPanes / _armPanes).
    property bool _rendererActive: false
    property bool _decorationArmed: false
    property bool _animationArmed: false
    property bool _pointerArmed: false

    // Animated clock for the zone preview shader.
    property real _previewITime: 0
    property real _previewTimeDelta: 0
    property real _previewLastTime: 0
    property int _previewFrame: 0

    readonly property bool _appActive: Qt.application.state === Qt.ApplicationActive

    function _packWantsAudio(): bool {
        if (_previewKind === "pointer")
            return false;
        if (_previewKind !== "animation")
            return true;
        const info = previewController.packInfo(effect ? (effect.id || "") : "");
        return Boolean(info && info.audio === true);
    }

    function _canStopAudio(): bool {
        return Boolean(previewController && typeof previewController.stopAudioCapture === "function");
    }

    on_AppActiveChanged: {
        if (!opened || !_livePreview)
            return;
        if (_appActive) {
            _previewLastTime = Date.now() / 1000;
            if (_packWantsAudio())
                previewController.startAudioCapture();
        } else if (_canStopAudio()) {
            previewController.stopAudioCapture();
        }
    }

    function _resetPreview(): void {
        _browsePresetId = "";
        _presetNamedKeys = [];
        _appliedValues = ({});
        if (!_livePreview)
            return;
        _previewITime = 0;
        _previewTimeDelta = 0;
        _previewFrame = 0;
        _previewLastTime = Date.now() / 1000;
        _shaderInfo = _zonePreview ? (previewController.getShaderInfo(effect.id) || ({})) : ({});
        const p = {};
        const params = effect.parameters || [];
        for (let i = 0; i < params.length; ++i) {
            if (params[i] && params[i].id !== undefined && params[i].default !== undefined)
                p[params[i].id] = params[i].default;
        }
        _liveParams = p;
        _lockedParams = {};
        _recompute();
        _teardownPanes();
        _armPanes();
    }

    function _teardownPanes(): void {
        _rendererActive = false;
        _decorationArmed = false;
        _animationArmed = false;
        _pointerArmed = false;
    }

    function _armPanes(): void {
        Qt.callLater(() => {
            if (!root)
                return;
            root._decorationArmed = root.visible && root._decorationPreview;
            root._animationArmed = root.visible && root._animationPreview;
            root._pointerArmed = root.visible && root._pointerPreview;
        });
        if (opened) {
            Qt.callLater(() => {
                if (!root)
                    return;
                root._armZoneRenderer();
            });
        }
    }

    function _armZoneRenderer(): void {
        root._rendererActive = root.opened && root._zonePreview;
    }

    onEffectChanged: {
        if (visible && _livePreview)
            _resetPreview();
    }

    function _recompute(): void {
        if (!_zonePreview)
            return;
        _translatedParams = previewController.translateShaderParams(effect.id, _liveParams, _zonePreviewWidth) || ({});
    }

    function _setLiveParam(id: string, value: var): void {
        const next = Object.assign({}, _liveParams);
        next[id] = value;
        _liveParams = next;
        _recompute();
    }

    function _fmt(v: var): string {
        if (typeof v === "number")
            return Number.isInteger(v) ? String(v) : v.toFixed(2);
        if (typeof v === "boolean")
            return v ? PlacementI18n.i18nc("@info bool true", "Yes") : PlacementI18n.i18nc("@info bool false", "No");
        return String(v);
    }

    objectName: "shaderBrowserDetailDialog"
    modal: true
    dim: true
    focus: true
    padding: 0
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
    anchors.centerIn: parent
    width: {
        const host = root.overlayParent ?? root.parent;
        const desired = root._livePreview ? 940 : 620;
        return Math.min(desired, host && host.width > 0 ? Math.max(360, host.width - 2 * Metrics.pageMargin) : desired);
    }
    height: {
        const host = root.overlayParent ?? root.parent;
        const maxH = host && host.height > 0 ? Math.max(320, host.height - 2 * Metrics.pageMargin) : 640;
        return Math.min(detailCard.implicitHeight, maxH);
    }

    Binding {
        target: root
        property: "parent"
        value: root.overlayParent
        when: root.overlayParent !== null
        restoreMode: Binding.RestoreNone
    }

    onAboutToShow: {
        if (_livePreview)
            _resetPreview();
    }
    onOpened: {
        if (_livePreview)
            _armZoneRenderer();
        if (_livePreview && _appActive && _packWantsAudio())
            previewController.startAudioCapture();
        detailCard.forceActiveFocus();
    }
    onClosed: {
        _teardownPanes();
        if (_canStopAudio())
            previewController.stopAudioCapture();
        const target = root.focusReturnItem;
        if (target && target.visible && target.enabled)
            target.forceActiveFocus(Qt.OtherFocusReason);
    }
    onVisibleChanged: PlacementWindow.holdHistoryInput(root.hostItem ?? root.parent, root, visible)
    Component.onDestruction: PlacementWindow.holdHistoryInput(root.hostItem ?? root.parent, root, false)

    background: Item {}

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    contentItem: DialogCard {
        id: detailCard

        readonly property real _previewMinWidth: Math.max(Metrics.lineBody * 24, PreviewCanvas.size.width + Metrics.space16)
        readonly property real _bodyWidth: Math.max(0, width - 2 * Metrics.space20)
        readonly property bool _sideBySide: root._livePreview && _bodyWidth >= (_previewMinWidth + 320 + Metrics.space16)
        readonly property real _previewColumnWidth: _sideBySide ? _previewMinWidth : _bodyWidth
        readonly property real _leftColumnWidth: _sideBySide ? Math.max(0, _bodyWidth - _previewColumnWidth - Metrics.space16) : _bodyWidth
        readonly property real _scrollHeight: {
            const host = root.overlayParent ?? root.parent;
            const stackedExtra = (root._livePreview && !detailCard._sideBySide) ? (rightPane.implicitHeight + Metrics.space16) : 0;
            const avail = host && host.height > 0 ? Math.max(140, host.height - 2 * Metrics.pageMargin - 170 - stackedExtra) : 440;
            return Math.min(440, avail);
        }

        objectName: "shaderBrowserDetailCard"
        width: root.width
        title: root.effect ? String(root.effect.name || root.effect.id || "") : ""
        acceptText: PlacementI18n.i18n("Close")
        rejectText: ""
        onAccepted: root.close()
        onRejected: root.close()

        Item {
            id: bodyStage

            width: parent.width
            implicitHeight: detailCard._sideBySide ? Math.max(leftPane.implicitHeight, rightPane.implicitHeight) : (leftPane.implicitHeight + (rightPane.visible ? Metrics.space16 + rightPane.implicitHeight : 0))

            // ── LEFT: scrollable metadata + parameters + preset row ──────
            Column {
                id: leftPane

                x: 0
                y: 0
                width: detailCard._leftColumnWidth
                spacing: Metrics.space12

                Style.ScrollView {
                    id: detailsScroll

                    width: parent.width
                    height: detailCard._scrollHeight
                    contentWidth: availableWidth
                    clip: true

                    Column {
                        width: Math.max(0, detailsScroll.availableWidth - Metrics.space12)
                        spacing: Metrics.space12

                        // ── Header metadata row ──────────────────────────
                        Item {
                            width: parent.width
                            height: Math.max(headerChips.implicitHeight, paramCountLabel.implicitHeight)

                            Row {
                                id: headerChips

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Metrics.space6

                                Chip {
                                    objectName: "detailCategoryChip"
                                    visible: Boolean(root.effect && root.effect.category && root.effect.category.length > 0)
                                    text: root.effect ? String(root.effect.category || "") : ""
                                    tone: "accent"
                                }

                                Chip {
                                    objectName: "detailUserChip"
                                    visible: Boolean(root.effect && root.effect.isUserEffect)
                                    text: PlacementI18n.i18nc("@info shader source badge", "User")
                                    tone: "accent"
                                }
                            }

                            Text {
                                id: paramCountLabel

                                anchors.left: headerChips.right
                                anchors.leftMargin: Metrics.space8
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                visible: root._hasParameters
                                horizontalAlignment: Text.AlignRight
                                elide: Text.ElideRight
                                text: root._paramCount === 1 ? PlacementI18n.i18n("1 parameter") : PlacementI18n.i18n("%1 parameters", root._paramCount)
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textCaption
                                font.weight: Metrics.weightBody
                            }
                        }

                        // ── Description + author/version ─────────────────
                        Column {
                            width: parent.width
                            visible: root._description.length > 0 || root._author.length > 0 || root._version.length > 0
                            spacing: Metrics.space4

                            Text {
                                width: parent.width
                                visible: root._description.length > 0
                                text: root._description
                                textFormat: Text.PlainText
                                wrapMode: Text.WordWrap
                                color: Theme.text
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textBody
                                font.weight: Metrics.weightBody
                                lineHeight: Metrics.lineBody
                                lineHeightMode: Text.FixedHeight
                            }

                            Text {
                                width: parent.width
                                visible: root._author.length > 0 || root._version.length > 0
                                text: {
                                    const parts = [];
                                    if (root._author.length > 0)
                                        parts.push(PlacementI18n.i18nc("@info shader author", "by %1", root._author));
                                    if (root._version.length > 0)
                                        parts.push(PlacementI18n.i18nc("@info shader version", "v%1", root._version));
                                    return parts.join(" · ");
                                }
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: Theme.muted
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                                font.italic: true
                            }
                        }

                        // ── Used-in section ──────────────────────────────
                        Column {
                            width: parent.width
                            visible: root._usages.length > 0
                            spacing: Metrics.space6

                            Rectangle {
                                width: parent.width
                                height: Metrics.lineWidth
                                color: Theme.line
                            }

                            Row {
                                width: parent.width
                                visible: root._usageCount > 0
                                spacing: Metrics.space6

                                Icon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: "check"
                                    size: Metrics.iconSmall
                                    color: Theme.success
                                }

                                Text {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: Math.max(0, parent.width - Metrics.iconSmall - Metrics.space6)
                                    elide: Text.ElideRight
                                    text: root.usageHeaderTextFn(root._usageCount)
                                    textFormat: Text.PlainText
                                    color: Theme.text
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textBody
                                    font.weight: Metrics.weightStrong
                                }
                            }

                            Text {
                                width: parent.width
                                leftPadding: root._usageCount > 0 ? (Metrics.iconSmall + Metrics.space6) : 0
                                text: {
                                    const labels = [];
                                    for (let i = 0; i < root._usages.length; ++i)
                                        labels.push(root._usages[i].label || root._usages[i].path);
                                    return labels.join(", ");
                                }
                                textFormat: Text.PlainText
                                wrapMode: Text.WordWrap
                                color: Theme.muted
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                            }
                        }

                        Rectangle {
                            width: parent.width
                            height: Metrics.lineWidth
                            color: Theme.line
                            visible: root._hasParameters
                        }

                        // ── Editable parameter editor (live preview) ─────
                        SettingGroup {
                            width: parent.width
                            visible: paramEditorLoader.active

                            Loader {
                                id: paramEditorLoader

                                width: parent.width
                                active: root._livePreview && root._hasParameters

                                sourceComponent: PlacementShaderParamsEditor {
                                    id: paramEditor

                                    objectName: "detailParamsEditor"
                                    width: paramEditorLoader.width
                                    compact: true
                                    effectId: root._effectId
                                    enableLocking: true
                                    enableRandomize: true
                                    enableReset: true
                                    enableGroups: true
                                    enableImage: true
                                    parameters: root.effect && root.effect.parameters ? root.effect.parameters : []
                                    currentValues: root._liveParams
                                    hasPreset: root._browsePresetId.length > 0
                                    supportsSingleParamClear: true
                                    resetValues: root._appliedValues
                                    overriddenParams: root._presetOverrides
                                    onValueChanged: (effectId, paramId, value) => root._setLiveParam(paramId, value)
                                    onParamResetRequested: (effectId, paramId) => {
                                        if (root._appliedValues && root._appliedValues[paramId] !== undefined)
                                            root._setLiveParam(paramId, root._appliedValues[paramId]);
                                    }
                                    onLockToggled: (id, locked) => {
                                        root._lockedParams = paramEditor.lockedParams;
                                    }
                                    onLockAllRequested: locked => {
                                        root._lockedParams = paramEditor.lockedParams;
                                    }
                                    onRandomizeRequested: rolled => {
                                        root._liveParams = rolled;
                                        root._recompute();
                                    }
                                    onResetRequested: defaults => {
                                        root._liveParams = defaults;
                                        root._recompute();
                                    }
                                    onRequestImagePicker: paramId => {
                                        shaderImageDialog.paramId = paramId;
                                        shaderImageDialog.open();
                                    }

                                    Binding {
                                        target: paramEditor
                                        property: "lockedParams"
                                        value: root._lockedParams
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }
                        }

                        // ── Read-only fallback (no previewController) ────
                        Column {
                            width: parent.width
                            visible: !root._livePreview && root._hasParameters
                            spacing: Metrics.space8

                            Text {
                                width: parent.width
                                text: PlacementI18n.i18nc("@title:group shader parameters section", "Parameters")
                                textFormat: Text.PlainText
                                color: Theme.text
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textHeading
                                font.weight: Metrics.weightStrong
                            }

                            SettingGroup {
                                width: parent.width

                                Repeater {
                                    model: (!root._livePreview && root.effect && root.effect.parameters) ? root.effect.parameters : []

                                    delegate: SettingRow {
                                        id: readonlyParamRow

                                        required property var modelData
                                        required property int index

                                        text: readonlyParamRow.modelData ? String(readonlyParamRow.modelData.name || readonlyParamRow.modelData.id || "") : ""

                                        Text {
                                            width: Math.min(implicitWidth, 240)
                                            elide: Text.ElideRight
                                            text: {
                                                const p = readonlyParamRow.modelData;
                                                if (!p)
                                                    return "";
                                                const parts = [];
                                                if (p.type && p.type.length > 0)
                                                    parts.push(p.type);
                                                if (p.min !== undefined && p.max !== undefined)
                                                    parts.push(PlacementI18n.i18nc("@info parameter range", "[%1 .. %2]", root._fmt(p.min), root._fmt(p.max)));
                                                if (p.default !== undefined)
                                                    parts.push(PlacementI18n.i18nc("@info parameter default value", "default %1", root._fmt(p.default)));
                                                return parts.join(" · ");
                                            }
                                            textFormat: Text.PlainText
                                            color: Theme.muted
                                            font.family: Metrics.fontMono
                                            font.pixelSize: Metrics.textLabel
                                            font.weight: Metrics.weightBody
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // ── Presets row pinned below the scrolling parameter list ─
                SettingGroup {
                    width: parent.width
                    visible: root._hasParameters && root._presetBridge !== null

                    PresetRow {
                        id: browserPresetRow

                        objectName: "detailPresetRow"
                        width: parent.width
                        packId: root.effect ? String(root.effect.id || "") : ""
                        packDisplayName: root.effect ? String(root.effect.name || root.effect.id || "") : ""
                        presetBridge: root._presetBridge
                        presetId: root._browsePresetId
                        currentValues: root._presetSaveValues
                        deltas: null
                        onPresetSelected: id => {
                            if (paramEditorLoader.item)
                                paramEditorLoader.item.clearSpinFocus();
                            root._browsePresetId = id;
                            root._applyPresetToPreview(id);
                            if (paramEditorLoader.item)
                                paramEditorLoader.item.syncEditors();
                        }
                        onPresetDeleted: id => {
                            root._browsePresetId = "";
                        }
                        onRevertRequested: {
                            if (paramEditorLoader.item)
                                paramEditorLoader.item.clearSpinFocus();
                            root._applyPresetToPreview(root._browsePresetId);
                            if (paramEditorLoader.item)
                                paramEditorLoader.item.syncEditors();
                        }
                    }
                }
            }

            // ── RIGHT: pinned live preview pane ──────────────────────────
            Item {
                id: rightPane

                visible: root._livePreview
                x: detailCard._sideBySide ? (detailCard._leftColumnWidth + Metrics.space16) : 0
                y: detailCard._sideBySide ? 0 : (leftPane.implicitHeight + Metrics.space16)
                width: detailCard._previewColumnWidth
                height: detailCard._sideBySide ? leftPane.implicitHeight : Math.max(PreviewCanvas.size.height + Metrics.lineBody * 4, 300)
                implicitHeight: Math.max(PreviewCanvas.size.height + Metrics.lineBody * 4, 300)

                Loader {
                    anchors.fill: parent
                    active: root.visible && root._decorationPreview && root._decorationArmed
                    visible: active

                    sourceComponent: DecorationPreviewPane {
                        previewController: root.previewController
                        packId: root.effect ? (root.effect.id || "") : ""
                        liveParams: root._liveParams
                        active: root.visible
                        animating: root._appActive
                    }
                }

                Loader {
                    anchors.fill: parent
                    active: root.visible && root._animationPreview && root._animationArmed
                    visible: active

                    sourceComponent: AnimationPreviewPane {
                        previewController: root.previewController
                        packId: root.effect ? (root.effect.id || "") : ""
                        liveParams: root._liveParams
                        active: root.visible
                        animating: root._appActive
                    }
                }

                Loader {
                    anchors.fill: parent
                    active: root.visible && root._pointerPreview && root._pointerArmed
                    visible: active

                    sourceComponent: PointerPreviewPane {
                        previewController: root.previewController
                        packId: root.effect ? (root.effect.id || "") : ""
                        liveParams: root._liveParams
                        active: root.visible
                        animating: root._appActive
                    }
                }

                // Live ZoneShaderItem preview (zone/overlay browser).
                Rectangle {
                    id: livePreviewPane

                    anchors.fill: parent
                    visible: root._zonePreview
                    radius: Metrics.radiusCard
                    color: Theme.field
                    border.width: Metrics.lineWidth
                    border.color: Theme.line
                    clip: true

                    Image {
                        anchors.fill: parent
                        source: root._zoneWallpaperUrl
                        visible: source.toString().length > 0
                        fillMode: Image.PreserveAspectCrop
                        sourceSize.width: Math.max(1, Math.round(parent.width))
                        sourceSize.height: Math.max(1, Math.round(parent.height))
                        asynchronous: true
                        cache: true
                    }

                    readonly property var _zones: (root._zonePreview && root.previewController) ? root.previewController.zonesForShaderPreview(Math.max(1, Math.round(width)), Math.max(1, Math.round(height))) : []
                    property point _mouse: Qt.point(-1, -1)
                    readonly property int _hoveredZone: {
                        if (_mouse.x < 0 || _mouse.y < 0)
                            return -1;
                        for (let i = 0; i < _zones.length; ++i) {
                            const z = _zones[i];
                            const zx = (z.x !== undefined) ? z.x : 0;
                            const zy = (z.y !== undefined) ? z.y : 0;
                            const zw = (z.width !== undefined) ? z.width : 0;
                            const zh = (z.height !== undefined) ? z.height : 0;
                            if (_mouse.x >= zx && _mouse.x < zx + zw && _mouse.y >= zy && _mouse.y < zy + zh)
                                return i;
                        }
                        return -1;
                    }

                    HoverHandler {
                        id: previewHover

                        onPointChanged: {
                            if (previewHover.hovered)
                                livePreviewPane._mouse = Qt.point(previewHover.point.position.x, previewHover.point.position.y);
                        }
                        onHoveredChanged: {
                            if (!previewHover.hovered)
                                livePreviewPane._mouse = Qt.point(-1, -1);
                        }
                    }

                    Timer {
                        running: livePreviewPane.visible && root._appActive
                        interval: 16
                        repeat: true
                        onTriggered: {
                            const now = Date.now() / 1000;
                            const delta = Math.min(now - root._previewLastTime, 0.1);
                            root._previewLastTime = now;
                            root._previewITime += delta;
                            root._previewTimeDelta = delta;
                            root._previewFrame = (root._previewFrame + 1) % 1000000000;
                        }
                    }

                    readonly property string _preamble: (root._zonePreview && root.previewController) ? root.previewController.shaderParamPreamble(root.effect.id) : ""
                    readonly property var _labelsTex: (root._zonePreview && root.previewController && _zones.length > 0) ? root.previewController.buildLabelsTexture(_zones, livePreviewPane, (PlacementContext.settings ? PlacementContext.settings.labelFontFamily : "") || Metrics.fontMono) : null
                    readonly property var _wallpaperTex: (root._zonePreview && root.previewController && root._shaderInfo.wallpaper === true) ? root.previewController.loadWallpaperTexture() : null
                    readonly property var _audioSpectrum: root.previewController ? root.previewController.audioSpectrum : []
                    readonly property string _compileErrorLog: (rendererLoader.item && rendererLoader.item.status === ZoneRendering.ZoneShaderItem.Error) ? ((rendererLoader.item.errorLog && rendererLoader.item.errorLog.length > 0) ? rendererLoader.item.errorLog : PlacementI18n.i18nc("@info shader preview", "No error details available.")) : ""

                    Loader {
                        id: rendererLoader

                        anchors.fill: parent
                        active: root._rendererActive
                        visible: item !== null && item.status === ZoneRendering.ZoneShaderItem.Ready

                        sourceComponent: ZoneRendering.ZoneShaderRenderer {
                            config: ({
                                    "shaderSource": root._shaderInfo.shaderUrl || "",
                                    "paramPreamble": livePreviewPane._preamble,
                                    "bufferShaderPaths": root._shaderInfo.bufferShaderPaths || [],
                                    "bufferFeedback": root._shaderInfo.bufferFeedback || false,
                                    "bufferScale": root._shaderInfo.bufferScale !== undefined ? root._shaderInfo.bufferScale : 1,
                                    "halfFloatBuffers": root._shaderInfo.halfFloatBuffers !== undefined ? root._shaderInfo.halfFloatBuffers : true,
                                    "bufferWrap": root._shaderInfo.bufferWrap || "clamp",
                                    "bufferWraps": root._shaderInfo.bufferWraps || [],
                                    "bufferFilter": root._shaderInfo.bufferFilter || "linear",
                                    "bufferFilters": root._shaderInfo.bufferFilters || [],
                                    "useDepthBuffer": root._shaderInfo.depthBuffer || false,
                                    "useWallpaper": root._shaderInfo.wallpaper || false,
                                    "zones": livePreviewPane._zones,
                                    "shaderParams": root._translatedParams,
                                    "hoveredZoneIndex": livePreviewPane._hoveredZone,
                                    "iTime": root._previewITime,
                                    "iTimeDelta": root._previewTimeDelta,
                                    "iFrame": root._previewFrame,
                                    "iMouse": livePreviewPane._mouse,
                                    "audioSpectrum": livePreviewPane._audioSpectrum,
                                    "labelsTexture": livePreviewPane._labelsTex,
                                    "wallpaperTexture": livePreviewPane._wallpaperTex
                                })
                        }
                    }

                    PlacementPreviewPlaceholder {
                        anchors.fill: parent
                        visible: !rendererLoader.item || (rendererLoader.item.status !== ZoneRendering.ZoneShaderItem.Ready && rendererLoader.item.status !== ZoneRendering.ZoneShaderItem.Error)
                        backgroundColor: "transparent"
                        radius: Metrics.radiusCard
                    }

                    Rectangle {
                        anchors.centerIn: parent
                        width: Math.min(parent.width - 2 * Metrics.space16, 360)
                        height: Math.min(parent.height - 2 * Metrics.space16, 200)
                        visible: livePreviewPane._compileErrorLog.length > 0
                        radius: Metrics.radiusCard
                        color: Theme.surface
                        border.width: Metrics.lineWidth
                        border.color: Theme.danger

                        Column {
                            anchors.fill: parent
                            anchors.margins: Metrics.space12
                            spacing: Metrics.space8

                            InlineMessage {
                                width: parent.width
                                kind: "error"
                                text: PlacementI18n.i18nc("@info shader preview", "Shader compile error")
                            }

                            Style.ScrollView {
                                id: errorLogScroll

                                width: parent.width
                                height: Math.max(0, parent.height - y)
                                contentWidth: availableWidth
                                clip: true

                                Text {
                                    width: errorLogScroll.availableWidth
                                    text: livePreviewPane._compileErrorLog
                                    textFormat: Text.PlainText
                                    wrapMode: Text.WrapAnywhere
                                    color: Theme.text
                                    font.family: Metrics.fontMono
                                    font.pixelSize: Metrics.textCaption
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Image picker for image (texture) params.
    FileDialog {
        id: shaderImageDialog

        property string paramId: ""

        title: PlacementI18n.i18nc("@title:window", "Select Image")
        fileMode: FileDialog.OpenFile
        nameFilters: [PlacementI18n.i18nc("@item:inlistbox image file filter", "Images (*.png *.jpg *.jpeg *.bmp *.webp)")]

        onAccepted: {
            if (paramId.length > 0)
                root._setLiveParam(paramId, FileUrl.toLocalFile(selectedFile));
        }
    }
}
