// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import "../../js/AlgorithmCapabilities.js" as AlgoCaps
import org.phosphor.placementsettings

// Tiling > General (SimpleOnly): everyday tiling decisions (algorithm picker
// with live preview, master ratio, max windows), followed by the shared Window
// Handling and Focus sections. Global scope only.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject scope: root.controller && root.controller.parts ? root.controller.parts.scope : null
    readonly property QtObject overrides: root.controller && root.controller.parts ? root.controller.parts.overrides : null
    readonly property QtObject tuning: root.controller && root.controller.parts ? root.controller.parts.tuning : null
    readonly property QtObject catalog: root.controller && root.controller.parts ? root.controller.parts.catalog : null
    readonly property QtObject algorithms: root.controller && root.controller.parts ? root.controller.parts.algorithms : null

    readonly property int algorithmPreviewWidth: 288
    readonly property int algorithmPreviewHeight: 160
    readonly property string _noAlgorithmToken: "none"

    property int _rev: 0
    property int _perScreenRevision: 0
    property bool _syncingSpinBoxes: false
    property bool _committingSlot: false

    property var _cachedAlgos: root.tuning ? (root.tuning.algorithms || []) : []
    readonly property var _masterRatioMeta: root._meta("masterRatio")
    readonly property var _maxWindowsMeta: root._meta("maxWindows")

    readonly property string savedAlgorithm: {
        void root._rev;
        return root._values ? String(root._values["defaultAlgorithm"] ?? "") : "";
    }
    property string selectedAlgorithm: root.savedAlgorithm

    readonly property var algoCapabilities: AlgoCaps.capabilitiesFor(root._cachedAlgos, root.selectedAlgorithm)
    readonly property bool algoSupportsSplitRatio: AlgoCaps.supportsSplitRatio(root.algoCapabilities)
    readonly property bool algoCenterLayout: AlgoCaps.centerLayout(root.algoCapabilities)

    property var algoSettings: ({})
    property var previewCustomParams: ({})

    readonly property bool hasPerMonitorAlgorithmOverride: {
        const revision = root._perScreenRevision;
        const list = revision >= 0 && root.scope && root.scope.screens ? root.scope.screens : [];
        if (!root.overrides)
            return false;
        for (let i = 0; i < list.length; ++i) {
            if (root.overrides.hasOverrides(list[i].name, "algorithm") === true)
                return true;
        }
        return false;
    }

    readonly property int _effectiveMasterRatioPercent: {
        void root._rev;
        const raw = root.algoSettings && root.algoSettings.splitRatio !== undefined ? root.algoSettings.splitRatio : (root._values ? root._values.masterRatio : root._masterRatioMeta.defaultValue);
        return Math.round(Number(raw ?? 0.5) * 100);
    }

    readonly property int _effectiveMaxWindows: {
        void root._rev;
        const raw = root.algoSettings && root.algoSettings.maxWindows !== undefined ? root.algoSettings.maxWindows : (root._values ? root._values.maxWindows : root._maxWindowsMeta.defaultValue);
        return Math.round(Number(raw ?? 5));
    }

    readonly property int _effectiveMasterCount: {
        void root._rev;
        const raw = root.algoSettings && root.algoSettings.masterCount !== undefined ? root.algoSettings.masterCount : (root._values ? root._values["masterCount"] : 1);
        return Math.round(Number(raw ?? 1));
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _meta(anchor: string): var {
        return root.controller ? root.controller.meta(anchor) : ({});
    }

    function _seedFromAlgorithm(): void {
        if (!root.tuning) {
            root.algoSettings = ({});
            root.previewCustomParams = ({});
            return;
        }
        root.algoSettings = root.tuning.algorithmSettingsFor(root.selectedAlgorithm) || ({});
        const defs = root.tuning.customParamsForAlgorithm(root.selectedAlgorithm) || [];
        const m = {};
        for (let i = 0; i < defs.length; ++i) {
            const d = defs[i];
            m[d.name] = (d.value !== undefined ? d.value : d.defaultValue);
        }
        root.previewCustomParams = m;
    }

    function _writeSplitRatio(ratio: real): void {
        const m = Object.assign({}, root.algoSettings);
        m.splitRatio = ratio;
        root.algoSettings = m;
        if (!root.tuning)
            return;
        root._committingSlot = true;
        try {
            root.tuning.setAlgorithmSplitRatio(root.selectedAlgorithm, ratio);
        } finally {
            root._committingSlot = false;
        }
    }

    function _writeMaxWindows(count: int): void {
        const m = Object.assign({}, root.algoSettings);
        m.maxWindows = count;
        root.algoSettings = m;
        if (!root.tuning)
            return;
        root._committingSlot = true;
        try {
            root.tuning.setAlgorithmMaxWindows(root.selectedAlgorithm, count);
        } finally {
            root._committingSlot = false;
        }
    }

    function _defaultAlgoSplitRatio(): real {
        const minVal = Number(root._masterRatioMeta.minimum ?? 0.1);
        const maxVal = Number(root._masterRatioMeta.maximum ?? 0.9);
        const capVal = AlgoCaps.defaultSplitRatio(root.algoCapabilities);
        const raw = (capVal !== undefined && isFinite(Number(capVal))) ? Number(capVal) : Number(root._masterRatioMeta.defaultValue ?? 0.5);
        return Math.max(minVal, Math.min(maxVal, raw));
    }

    function _defaultAlgoMaxWindows(): int {
        const minVal = Math.round(Number(root._maxWindowsMeta.minimum ?? 1));
        const maxVal = Math.round(Number(root._maxWindowsMeta.maximum ?? 12));
        const capVal = root.algoCapabilities && root.algoCapabilities.defaultMaxWindows !== undefined ? Number(root.algoCapabilities.defaultMaxWindows) : undefined;
        const raw = (capVal !== undefined && isFinite(capVal)) ? Math.round(capVal) : Math.round(Number(root._maxWindowsMeta.defaultValue ?? 5));
        return Math.max(minVal, Math.min(maxVal, raw));
    }

    function _parsePlainIntSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int): int {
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
            spin.focus = false;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined) {
                spin.contentItem.text = spin.textFromValue(targetValue, spin.locale);
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            }
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _clearSpinFocus(spin: var): void {
        if (!spin)
            return;
        try {
            root._syncingSpinBoxes = true;
            spin.focus = false;
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    onSavedAlgorithmChanged: root.selectedAlgorithm = root.savedAlgorithm
    onSelectedAlgorithmChanged: root._seedFromAlgorithm()
    on_CachedAlgosChanged: root._seedFromAlgorithm()
    Component.onCompleted: root._seedFromAlgorithm()

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root.overrides

        function onChanged() {
            root._perScreenRevision = root._perScreenRevision + 1;
        }
    }

    Connections {
        target: root.tuning

        function onPerAlgorithmSettingsChanged() {
            if (!root._committingSlot)
                root._seedFromAlgorithm();
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            // ── Tiling (Simple) ──────────────────────────────────────────
            SettingSection {
                id: tilingSimpleSection

                readonly property string searchAnchor: "tilingSimple"

                objectName: "sectionTilingSimple"
                text: PlacementI18n.i18n("Tiling")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, tilingSimpleSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, tilingSimpleSection)

                InlineMessage {
                    objectName: "perMonitorOverrideNotice"
                    width: parent.width
                    kind: "info"
                    visible: root.hasPerMonitorAlgorithmOverride
                    text: PlacementI18n.i18n("At least one monitor has its own tiling settings, which take priority over the values below. Switch to advanced mode to see or remove them.")
                }

                Rectangle {
                    id: previewCard

                    objectName: "simpleAlgorithmPreviewCardFrame"
                    width: parent.width
                    height: previewCardBody.implicitHeight + 2 * Metrics.space16
                    radius: Metrics.radiusCard
                    color: Theme.card
                    border.width: Metrics.lineWidth
                    border.color: Theme.line

                    AlgorithmPreviewCard {
                        id: previewCardBody

                        x: Metrics.padCard
                        y: Metrics.space16
                        width: Math.max(0, parent.width - 2 * Metrics.padCard)
                        scroller: scroller
                        searchAnchor: "simpleAlgorithm"
                        algorithms: root.algorithms
                        catalog: root.catalog
                        previewWidth: root.algorithmPreviewWidth
                        previewHeight: root.algorithmPreviewHeight
                        algorithmId: root.selectedAlgorithm
                        description: AlgoCaps.description(root.algoCapabilities)
                        currentAlgorithmId: root.savedAlgorithm
                        windowCount: maxWindowsSpin.value
                        splitRatio: {
                            if (root.algoSupportsSplitRatio)
                                return masterRatioSlider.value / 100;
                            const catalogRatio = AlgoCaps.defaultSplitRatio(root.algoCapabilities);
                            return catalogRatio !== undefined ? catalogRatio : Number(root._values ? root._values.masterRatio : 0.5);
                        }
                        supportsMasterCount: AlgoCaps.supportsMasterCount(root.algoCapabilities)
                        masterCount: root._effectiveMasterCount
                        customParams: root.previewCustomParams
                        zoneNumberDisplay: AlgoCaps.zoneNumberDisplay(root.algoCapabilities)
                        onAlgorithmActivated: selectedId => {
                            const algoId = selectedId === "" ? root.savedAlgorithm : selectedId;
                            if (algoId === root._noAlgorithmToken || algoId === "")
                                return;
                            root.selectedAlgorithm = algoId;
                            if (root._values)
                                root._values["defaultAlgorithm"] = algoId;
                        }
                    }
                }

                SettingGroup {
                    width: parent.width
                    visible: root.selectedAlgorithm !== root._noAlgorithmToken

                    SettingRow {
                        id: simpleMaxWindowsRow

                        readonly property string searchAnchor: "simpleMaxWindows"
                        readonly property int minVal: Math.round(Number(root._maxWindowsMeta.minimum ?? 1))
                        readonly property int maxVal: Math.round(Number(root._maxWindowsMeta.maximum ?? 12))

                        objectName: "row_simpleMaxWindows"
                        enabled: root.selectedAlgorithm !== root._noAlgorithmToken
                        text: PlacementI18n.i18n("Max windows")
                        modified: root._effectiveMaxWindows !== root._defaultAlgoMaxWindows()
                        onReset: {
                            root._clearSpinFocus(maxWindowsSpin);
                            root._writeMaxWindows(root._defaultAlgoMaxWindows());
                            root._syncSpinEditor(maxWindowsSpin, root._effectiveMaxWindows);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, simpleMaxWindowsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, simpleMaxWindowsRow)

                        Style.SpinBox {
                            id: maxWindowsSpin

                            objectName: "simpleMaxWindowsSpinBox"
                            from: simpleMaxWindowsRow.minVal
                            to: simpleMaxWindowsRow.maxVal
                            editable: true
                            validator: null
                            valueFromText: (text, locale) => root._parsePlainIntSpin(text, locale, maxWindowsSpin.value, simpleMaxWindowsRow.minVal, simpleMaxWindowsRow.maxVal)
                            Accessible.name: PlacementI18n.i18n("Maximum windows")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._writeMaxWindows(value);
                            }

                            Binding {
                                target: maxWindowsSpin
                                property: "value"
                                value: root._effectiveMaxWindows
                                when: !maxWindowsSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: simpleMasterRatioRow

                        readonly property string searchAnchor: "simpleMasterRatio"

                        objectName: "row_simpleMasterRatio"
                        enabled: root.algoSupportsSplitRatio
                        visible: enabled
                        text: root.algoCenterLayout ? PlacementI18n.i18n("Center ratio") : PlacementI18n.i18n("Master ratio")
                        modified: Math.abs(root._effectiveMasterRatioPercent - Math.round(root._defaultAlgoSplitRatio() * 100)) > 0
                        onReset: root._writeSplitRatio(root._defaultAlgoSplitRatio())

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, simpleMasterRatioRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, simpleMasterRatioRow)

                        Style.Slider {
                            id: masterRatioSlider

                            objectName: "simpleMasterRatioSlider"
                            from: Math.round(Number(root._masterRatioMeta.minimum ?? 0.1) * 100)
                            to: Math.round(Number(root._masterRatioMeta.maximum ?? 0.9) * 100)
                            stepSize: 5
                            decimals: 0
                            suffix: PlacementI18n.i18nc("percent sign suffix", "%")
                            Accessible.name: root.algoCenterLayout ? PlacementI18n.i18n("Center ratio") : PlacementI18n.i18n("Master ratio")
                            onMoved: root._writeSplitRatio(Math.round(value) / 100)

                            Binding {
                                target: masterRatioSlider
                                property: "value"
                                value: root._effectiveMasterRatioPercent
                                when: !masterRatioSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Shared Window Handling and Focus sections ────────────────
            TilingWindowHandlingCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            TilingFocusCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }
        }
    }
}
