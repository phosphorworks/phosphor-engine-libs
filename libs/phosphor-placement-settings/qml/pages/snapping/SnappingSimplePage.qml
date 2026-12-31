// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Snapping > General (SimpleOnly): everyday snapping controls (drag activation,
// Snap Assist) followed by the shared Zone Span, Window Handling, and Focus
// sections.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject _triggersPart: root.controller && root.controller.parts ? root.controller.parts.triggers : null
    property int _rev: 0
    property bool _syncingSpinBoxes: false

    readonly property bool _alwaysActive: root._triggersPart ? Boolean(root._triggersPart.alwaysActivateOnDrag) : false
    readonly property bool _triggersToggleMode: root._boolValue("triggersToggleMode")
    readonly property bool _snapAssistOn: root._boolValue("simpleSnapAssist")
    readonly property bool _alwaysShowAfterSnapping: root._boolValue("simpleAlwaysShowAfterSnapping")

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

            // ── Snapping ─────────────────────────────────────────────────
            SettingSection {
                id: snappingSimpleSection

                readonly property string searchAnchor: "snappingSimple"

                objectName: "sectionSnappingSimple"
                text: PlacementI18n.i18n("Snapping")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, snappingSimpleSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, snappingSimpleSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: alwaysActivateRow

                        readonly property string searchAnchor: "simpleActivateOnEveryDrag"

                        objectName: "row_simpleActivateOnEveryDrag"
                        text: PlacementI18n.i18n("Show zones on every drag")
                        modified: root._alwaysActive
                        onReset: {
                            if (root._triggersPart)
                                root._triggersPart.alwaysActivateOnDrag = false;
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, alwaysActivateRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, alwaysActivateRow)

                        Style.Switch {
                            id: alwaysActivateSwitch

                            objectName: "simpleActivateOnEveryDragSwitch"
                            Accessible.name: PlacementI18n.i18n("Show zones on every window drag")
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
                        searchAnchor: "simpleHoldToActivate"
                        controller: root.controller
                        alwaysActive: root._alwaysActive
                        activeTitle: PlacementI18n.i18n("Hold to hide zones")
                        inactiveTitle: PlacementI18n.i18n("Hold to show zones")
                        activeDescription: PlacementI18n.i18n("Hold a modifier or mouse button while dragging to hide the zone overlay")
                    }

                    SettingRow {
                        id: releaseGraceRow

                        readonly property string searchAnchor: "simpleReleaseGracePeriod"
                        readonly property var meta: root._meta(searchAnchor)
                        readonly property int minVal: Math.round(Number(meta.minimum ?? 0))
                        readonly property int maxVal: Math.round(Number(meta.maximum ?? 1000))
                        readonly property string unitMs: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")

                        objectName: "row_simpleReleaseGracePeriod"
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

                            objectName: "simpleReleaseGracePeriodSpin"
                            width: 148
                            from: releaseGraceRow.minVal
                            to: releaseGraceRow.maxVal
                            stepSize: 10
                            editable: true
                            validator: null
                            suffix: releaseGraceRow.unitMs
                            valueFromText: (text, locale) => root._parseUnitSpin(text, locale, releaseGraceSpin.value, releaseGraceRow.minVal, releaseGraceRow.maxVal, releaseGraceRow.unitMs)
                            Accessible.name: PlacementI18n.i18n("Release grace period for showing zones")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                root._setValue("simpleReleaseGracePeriod", value);
                            }

                            Binding {
                                target: releaseGraceSpin
                                property: "value"
                                value: root._intValue("simpleReleaseGracePeriod", releaseGraceRow.minVal)
                                when: !releaseGraceSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: snapAssistRow

                        readonly property string searchAnchor: "simpleSnapAssist"

                        objectName: "row_simpleSnapAssist"
                        text: PlacementI18n.i18n("Snap Assist")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, snapAssistRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, snapAssistRow)

                        Style.Switch {
                            id: snapAssistFeatureSwitch

                            objectName: "simpleSnapAssistSwitch"
                            Accessible.name: PlacementI18n.i18n("Snap Assist")
                            onToggled: root._setValue("simpleSnapAssist", checked)

                            Binding {
                                target: snapAssistFeatureSwitch
                                property: "checked"
                                value: root._snapAssistOn
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: alwaysShowAfterSnappingRow

                        readonly property string searchAnchor: "simpleAlwaysShowAfterSnapping"

                        objectName: "row_simpleAlwaysShowAfterSnapping"
                        enabled: root._snapAssistOn
                        text: PlacementI18n.i18n("Always show after snapping")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, alwaysShowAfterSnappingRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, alwaysShowAfterSnappingRow)

                        Style.Switch {
                            id: alwaysShowAfterSnappingSwitch

                            objectName: "simpleAlwaysShowAfterSnappingSwitch"
                            Accessible.name: PlacementI18n.i18n("Always show after snapping")
                            onToggled: root._setValue("simpleAlwaysShowAfterSnapping", checked)

                            Binding {
                                target: alwaysShowAfterSnappingSwitch
                                property: "checked"
                                value: root._alwaysShowAfterSnapping
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Shared snapping sections ─────────────────────────────────
            SnappingZoneSpanCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            SnappingWindowHandlingCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            SnappingFocusCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }
        }
    }
}
