// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import org.phosphor.placementsettings

// Shared Gaps section: inner gap, outer gap, and per-side outer gaps.
// Reads and writes through `scopeHelper` (PerScreenOverrideHelper) and
// binds ranges from `controller.meta(anchor)`.
SettingSection {
    id: root

    required property QtObject controller
    required property QtObject scopeHelper
    property string primaryGapLabel: PlacementI18n.i18n("Inner gap")
    property string primaryGapDescription: PlacementI18n.i18n("Space between tiled windows")
    property string outerGapLabel: PlacementI18n.i18n("Outer gap")
    property string outerGapDescription: PlacementI18n.i18n("Space from screen edges to tiled windows")
    property alias headerText: root.text
    property bool collapsible: true
    property bool expanded: true
    property QtObject scope: null
    property QtObject scopeOverrides: null
    property string scopeSection: "gap"
    property QtObject scroller: null

    property int _rev: 0
    property bool _syncingSpinBoxes: false
    readonly property bool _perSideEnabled: {
        void root._rev;
        return Boolean(root.scopeHelper ? root.scopeHelper.value("perSideOuterGaps", "UsePerSideOuterGap") : false);
    }
    readonly property string _scopeScreenName: root.scope ? String(root.scope.scopeScreenName || "") : ""
    readonly property var _screenBarItems: {
        const screens = (root.scope && root.scope.screens) ? root.scope.screens : [];
        const seen = {};
        const out = [];
        for (let i = 0; i < screens.length; ++i) {
            const s = screens[i];
            if (!s)
                continue;
            const rawName = String(s.name || "");
            const physId = (root.scope && typeof root.scope.physicalScreenId === "function") ? String(root.scope.physicalScreenId(rawName) || rawName) : rawName;
            if (physId === "" || seen[physId])
                continue;
            seen[physId] = true;
            out.push({
                "id": physId,
                "label": String(s.displayLabel || s.connectorName || physId || rawName),
                "primary": Boolean(s.isPrimary)
            });
        }
        return out;
    }
    readonly property bool _hasScopeOverrides: {
        void root._rev;
        return Boolean(root._scopeScreenName !== "" && root.scopeOverrides && root.scopeOverrides.hasOverrides(root._scopeScreenName, root.scopeSection));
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

    function _resetGapRow(anchor: string, overrideKey: string, spin: var): void {
        try {
            root._syncingSpinBoxes = true;
            if (spin)
                spin.focus = false;
            if (root.controller)
                root.controller.resetAnchors([anchor]);
        } finally {
            root._syncingSpinBoxes = false;
        }
        const refreshed = Number(root.scopeHelper ? root.scopeHelper.value(anchor, overrideKey) : 0);
        root._syncSpinEditor(spin, isFinite(refreshed) ? Math.round(refreshed) : 0);
    }

    function _clearAllSpinFocus(): void {
        try {
            root._syncingSpinBoxes = true;
            primaryGapRow.spinControl.focus = false;
            outerGapRow.spinControl.focus = false;
            outerGapTopRow.spinControl.focus = false;
            outerGapBottomRow.spinControl.focus = false;
            outerGapLeftRow.spinControl.focus = false;
            outerGapRightRow.spinControl.focus = false;
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _syncAllSpinEditors(): void {
        root._syncSpinEditor(primaryGapRow.spinControl, primaryGapRow.currentValue);
        root._syncSpinEditor(outerGapRow.spinControl, outerGapRow.currentValue);
        root._syncSpinEditor(outerGapTopRow.spinControl, outerGapTopRow.currentValue);
        root._syncSpinEditor(outerGapBottomRow.spinControl, outerGapBottomRow.currentValue);
        root._syncSpinEditor(outerGapLeftRow.spinControl, outerGapLeftRow.currentValue);
        root._syncSpinEditor(outerGapRightRow.spinControl, outerGapRightRow.currentValue);
    }

    function _isGlobalModified(anchor: string): bool {
        void root._rev;
        if (root._scopeScreenName !== "" || !root.controller || !root.controller.values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const cur = root.controller.values[anchor];
        if (typeof meta.defaultValue === "boolean")
            return Boolean(cur) !== meta.defaultValue;
        return Math.abs(Number(cur) - Number(meta.defaultValue)) > 0.0001;
    }

    function _registerAnchor(anchor: string, item: Item): void {
        const pg = root.scroller ?? SearchAnchors.pageFor(root);
        if (pg)
            pg.registerSearchAnchor(anchor, item);
    }

    function _unregisterAnchor(anchor: string, item: Item): void {
        const pg = root.scroller ?? SearchAnchors.pageFor(root);
        if (pg)
            pg.unregisterSearchAnchor(anchor, item);
    }

    component GapSpinRow: SettingRow {
        id: gapRow

        required property string anchor
        required property string overrideKey
        required property string accessibleName
        property bool registerAnchor: true
        readonly property var meta: root.controller ? root.controller.meta(gapRow.anchor) : ({})
        readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
        readonly property int maxVal: Math.round(Number(meta.maximum ?? 100))
        readonly property int currentValue: {
            void root._rev;
            const raw = root.scopeHelper ? root.scopeHelper.value(gapRow.anchor, gapRow.overrideKey) : 0;
            const n = Number(raw ?? 0);
            return isFinite(n) ? Math.round(n) : 0;
        }
        readonly property alias spinControl: spin

        objectName: "row_" + gapRow.anchor
        modified: root._isGlobalModified(gapRow.anchor)
        onReset: root._resetGapRow(gapRow.anchor, gapRow.overrideKey, spin)

        Component.onCompleted: {
            if (gapRow.registerAnchor)
                root._registerAnchor(gapRow.anchor, gapRow);
        }
        Component.onDestruction: {
            if (gapRow.registerAnchor)
                root._unregisterAnchor(gapRow.anchor, gapRow);
        }

        Style.SpinBox {
            id: spin

            objectName: gapRow.anchor + "Spin"
            width: 140
            from: gapRow.minVal
            to: gapRow.maxVal
            editable: true
            validator: null
            suffix: PlacementI18n.i18nc("pixel unit", "px")
            valueFromText: (text, locale) => root._parsePxSpin(text, locale, spin.value, gapRow.minVal, gapRow.maxVal)
            Accessible.name: gapRow.accessibleName
            onValueModified: {
                if (root._syncingSpinBoxes || !root.scopeHelper)
                    return;
                root.scopeHelper.write(gapRow.anchor, gapRow.overrideKey, spin.value);
                root._rev = root._rev + 1;
            }

            Binding {
                target: spin
                property: "value"
                value: gapRow.currentValue
                when: !spin.activeFocus
                restoreMode: Binding.RestoreNone
            }
        }
    }

    objectName: "gapsSettingsCard"
    width: parent ? parent.width : 0
    text: PlacementI18n.i18n("Gaps")

    on_ScopeScreenNameChanged: {
        root._clearAllSpinFocus();
        root._rev = root._rev + 1;
        root._syncAllSpinEditors();
    }

    Connections {
        target: root.controller
        ignoreUnknownSignals: true

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root.scopeOverrides
        ignoreUnknownSignals: true

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root.scopeHelper
        ignoreUnknownSignals: true

        function onPerScreenOverridesChanged() {
            root._rev = root._rev + 1;
        }

        function onSelectedScreenNameChanged() {
            root._clearAllSpinFocus();
            root._rev = root._rev + 1;
            root._syncAllSpinEditors();
        }

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    trailing: Row {
        spacing: Metrics.space8

        ScreenBar {
            objectName: "gapsCardScreenBar"
            anchors.verticalCenter: parent.verticalCenter
            visible: root.scope !== null && root.scopeOverrides !== null
            screens: root._screenBarItems
            currentScreen: root._scopeScreenName
            currentScreenModified: root._hasScopeOverrides
            label: PlacementI18n.i18n("Monitor scope")
            onScreenPicked: screenId => {
                if (root.scope) {
                    root._clearAllSpinFocus();
                    root.scope.scopeScreenName = screenId;
                    root._rev = root._rev + 1;
                    root._syncAllSpinEditors();
                }
            }
            onResetScreenRequested: screenId => {
                if (root.scopeOverrides) {
                    root._clearAllSpinFocus();
                    root.scopeOverrides.clearOverrides(screenId, root.scopeSection);
                    root._rev = root._rev + 1;
                    root._syncAllSpinEditors();
                }
            }
        }

        IconButton {
            objectName: "gapsCardToggleButton"
            anchors.verticalCenter: parent.verticalCenter
            visible: root.collapsible
            iconName: root.expanded ? "chevronDown" : "chevronRight"
            text: root.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
            onClicked: root.expanded = !root.expanded
        }
    }

    SettingGroup {
        width: parent.width
        visible: !root.collapsible || root.expanded

        GapSpinRow {
            id: primaryGapRow

            anchor: "primaryGap"
            overrideKey: "InnerGap"
            text: root.primaryGapLabel
            accessibleName: root.primaryGapLabel
        }

        GapSpinRow {
            id: outerGapRow

            visible: !root._perSideEnabled
            anchor: "outerGap"
            overrideKey: "OuterGap"
            text: root.outerGapLabel
            accessibleName: root.outerGapLabel
        }

        SettingRow {
            id: perSideRow

            objectName: "row_perSideOuterGaps"
            text: PlacementI18n.i18n("Per-side outer gaps")
            modified: root._isGlobalModified("perSideOuterGaps")
            onReset: {
                if (root.controller)
                    root.controller.resetAnchors(["perSideOuterGaps"]);
            }

            Component.onCompleted: root._registerAnchor("perSideOuterGaps", perSideRow)
            Component.onDestruction: root._unregisterAnchor("perSideOuterGaps", perSideRow)

            Style.Switch {
                id: perSideSwitch

                objectName: "perSideOuterGapsSwitch"
                Accessible.name: PlacementI18n.i18n("Set gaps per side")
                onToggled: {
                    if (root.scopeHelper) {
                        root.scopeHelper.write("perSideOuterGaps", "UsePerSideOuterGap", checked);
                        root._rev = root._rev + 1;
                    }
                }

                Binding {
                    target: perSideSwitch
                    property: "checked"
                    value: root._perSideEnabled
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        GapSpinRow {
            id: outerGapTopRow

            visible: root._perSideEnabled
            registerAnchor: false
            anchor: "outerGapTop"
            overrideKey: "OuterGapTop"
            text: PlacementI18n.i18n("Top")
            accessibleName: PlacementI18n.i18nc("@label", "Top gap")
        }

        GapSpinRow {
            id: outerGapBottomRow

            visible: root._perSideEnabled
            registerAnchor: false
            anchor: "outerGapBottom"
            overrideKey: "OuterGapBottom"
            text: PlacementI18n.i18n("Bottom")
            accessibleName: PlacementI18n.i18nc("@label", "Bottom gap")
        }

        GapSpinRow {
            id: outerGapLeftRow

            visible: root._perSideEnabled
            registerAnchor: false
            anchor: "outerGapLeft"
            overrideKey: "OuterGapLeft"
            text: PlacementI18n.i18n("Left")
            accessibleName: PlacementI18n.i18nc("@label", "Left gap")
        }

        GapSpinRow {
            id: outerGapRightRow

            visible: root._perSideEnabled
            registerAnchor: false
            anchor: "outerGapRight"
            overrideKey: "OuterGapRight"
            text: PlacementI18n.i18n("Right")
            accessibleName: PlacementI18n.i18nc("@label", "Right gap")
        }
    }
}
