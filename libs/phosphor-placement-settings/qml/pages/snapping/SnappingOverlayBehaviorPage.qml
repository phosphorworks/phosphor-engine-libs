// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Snapping > Overlay > Behavior: drag-time zone overlay triggers, shared Zone
// Span section, and multi-monitor display filtering.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject _triggersPart: root.controller && root.controller.parts ? root.controller.parts.triggers : null
    readonly property bool _hasStandaloneSnappingModule: Boolean(root.controller && root.controller.hasStandaloneSnappingModule)
    property int _rev: 0
    property bool _syncingSpinBoxes: false

    readonly property bool _alwaysActive: root._triggersPart ? Boolean(root._triggersPart.alwaysActivateOnDrag) : false
    readonly property bool _triggersToggleMode: root._boolValue("triggersToggleMode")
    readonly property bool _showZonesOnAllMonitors: root._boolValue("showZonesOnAllMonitors")
    readonly property bool _filterByAspectRatio: root._boolValue("filterByAspectRatio")

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _meta(anchor: string): var {
        return root.controller ? root.controller.meta(anchor) : ({});
    }

    function _boolValue(anchor: string): bool {
        void root._rev;
        return root._values ? Boolean(root._values[anchor]) : false;
    }

    function _intValue(anchor: string, fallback: int): int {
        void root._rev;
        if (!root._values || root._values[anchor] === undefined)
            return fallback;
        const n = Number(root._values[anchor]);
        return isFinite(n) ? Math.round(n) : fallback;
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _setValue(anchor: string, value: var): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _parseUnitSpin(text: string, locale: var, fallback: int, minVal: int, maxVal: int, unitText: string): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        const lowerUnit = unitText.toLowerCase();
        const cleaned = lowerUnit.length > 0 && trimmed.toLowerCase().endsWith(lowerUnit) ? trimmed.slice(0, trimmed.length - lowerUnit.length).trim() : trimmed;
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

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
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

            // ── Triggers ─────────────────────────────────────────────────
            SettingSection {
                id: triggersSection

                readonly property string searchAnchor: "triggers"

                objectName: "sectionTriggers"
                text: PlacementI18n.i18n("Triggers")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, triggersSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, triggersSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: activateOnEveryDragRow

                        readonly property string searchAnchor: "activateOnEveryDrag"

                        objectName: "row_activateOnEveryDrag"
                        text: PlacementI18n.i18n("Activate on every drag")
                        modified: root._alwaysActive
                        onReset: {
                            if (root._triggersPart)
                                root._triggersPart.alwaysActivateOnDrag = false;
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, activateOnEveryDragRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, activateOnEveryDragRow)

                        Style.Switch {
                            id: alwaysActivateSwitch

                            objectName: "activateOnEveryDragSwitch"
                            Accessible.name: PlacementI18n.i18n("Activate on every window drag")
                            onToggled: {
                                if (root._triggersPart)
                                    root._triggersPart.alwaysActivateOnDrag = checked;
                            }

                            Binding {
                                target: alwaysActivateSwitch
                                property: "checked"
                                value: root._alwaysActive
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SnappingDragTriggerRow {
                        scroller: scroller
                        searchAnchor: "holdToActivate"
                        controller: root.controller
                        alwaysActive: root._alwaysActive
                    }

                    SettingRow {
                        id: triggersToggleModeRow

                        readonly property string searchAnchor: "triggersToggleMode"

                        objectName: "row_triggersToggleMode"
                        text: PlacementI18n.i18n("Toggle mode")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)
                        Accessible.description: root._alwaysActive ? PlacementI18n.i18n("Tap the trigger once to hide the overlay, tap again to show it") : PlacementI18n.i18n("Tap the activation trigger once to show the overlay, tap again to hide it")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, triggersToggleModeRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, triggersToggleModeRow)

                        Style.Switch {
                            id: toggleActivationSwitch

                            objectName: "triggersToggleModeSwitch"
                            Accessible.name: PlacementI18n.i18n("Toggle mode")
                            onToggled: root._setValue("triggersToggleMode", checked)

                            Binding {
                                target: toggleActivationSwitch
                                property: "checked"
                                value: root._triggersToggleMode
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: releaseGraceRow

                        readonly property string searchAnchor: "releaseGracePeriod"
                        readonly property var meta: root._meta(searchAnchor)
                        readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
                        readonly property int maxVal: Math.round(Number(meta.maximum ?? 1000))
                        readonly property string unitMs: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")

                        objectName: "row_releaseGracePeriod"
                        enabled: !root._alwaysActive && !root._triggersToggleMode
                        text: PlacementI18n.i18n("Release grace period")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            root._reset(searchAnchor);
                            root._syncSpinEditor(releaseGraceSpin, root._intValue(searchAnchor, releaseGraceRow.minVal));
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, releaseGraceRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, releaseGraceRow)

                        Style.SpinBox {
                            id: releaseGraceSpin

                            objectName: "releaseGracePeriodSpin"
                            width: 148
                            from: releaseGraceRow.minVal
                            to: releaseGraceRow.maxVal
                            stepSize: 10
                            editable: true
                            validator: null
                            suffix: releaseGraceRow.unitMs
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, releaseGraceSpin.value, releaseGraceRow.minVal, releaseGraceRow.maxVal, releaseGraceRow.unitMs)
                            Accessible.name: PlacementI18n.i18n("Release grace period for drag activation")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("releaseGracePeriod", value);
                            }

                            Binding {
                                target: releaseGraceSpin
                                property: "value"
                                value: root._intValue("releaseGracePeriod", releaseGraceRow.minVal)
                                when: !releaseGraceSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Zone span (shared) ───────────────────────────────────────
            SnappingZoneSpanCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            // ── Display ──────────────────────────────────────────────────
            SettingSection {
                id: displaySection

                readonly property string searchAnchor: "display"

                objectName: "sectionDisplay"
                visible: !root._hasStandaloneSnappingModule
                text: PlacementI18n.i18n("Display")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, displaySection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, displaySection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: showZonesOnAllMonitorsRow

                        readonly property string searchAnchor: "showZonesOnAllMonitors"

                        objectName: "row_showZonesOnAllMonitors"
                        text: PlacementI18n.i18n("Show zones on all monitors")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, showZonesOnAllMonitorsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, showZonesOnAllMonitorsRow)

                        Style.Switch {
                            id: showZonesOnAllMonitorsSwitch

                            objectName: "showZonesOnAllMonitorsSwitch"
                            Accessible.name: PlacementI18n.i18n("Show zones on all monitors")
                            onToggled: root._setValue("showZonesOnAllMonitors", checked)

                            Binding {
                                target: showZonesOnAllMonitorsSwitch
                                property: "checked"
                                value: root._showZonesOnAllMonitors
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: filterByAspectRatioRow

                        readonly property string searchAnchor: "filterByAspectRatio"

                        objectName: "row_filterByAspectRatio"
                        text: PlacementI18n.i18n("Filter by aspect ratio")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, filterByAspectRatioRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, filterByAspectRatioRow)

                        Style.Switch {
                            id: filterByAspectRatioSwitch

                            objectName: "filterByAspectRatioSwitch"
                            Accessible.name: PlacementI18n.i18n("Filter layouts by aspect ratio")
                            onToggled: root._setValue("filterByAspectRatio", checked)

                            Binding {
                                target: filterByAspectRatioSwitch
                                property: "checked"
                                value: root._filterByAspectRatio
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
