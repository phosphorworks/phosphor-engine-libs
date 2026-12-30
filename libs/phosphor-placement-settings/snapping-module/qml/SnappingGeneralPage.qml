// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Snapping > General: Zone spanning, Snap assist, and multi-screen layout options.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property int _rev: root.controller ? root.controller.revision : 0
    readonly property var _adjacentThresholdMeta: root.controller ? root.controller.meta("adjacentThreshold") : ({})

    readonly property bool _zoneSpanEnabled: {
        void root._rev;
        return root._values ? Boolean(root._values.zoneSpan) : false;
    }
    readonly property bool _zoneSpanToggleMode: {
        void root._rev;
        return root._values ? Boolean(root._values.zoneSpanToggleMode) : false;
    }
    readonly property int _adjacentThreshold: {
        void root._rev;
        const fallback = Number(root._adjacentThresholdMeta.defaultValue ?? 20);
        return root._values ? Number(root._values.adjacentThreshold) : fallback;
    }
    readonly property bool _snapAssistFeatureEnabled: {
        void root._rev;
        return root._values ? Boolean(root._values.snapAssist) : false;
    }
    readonly property bool _snapAssistAlwaysAfterSnap: {
        void root._rev;
        return root._values ? Boolean(root._values.snapAssistEnabled) : true;
    }
    readonly property bool _showZonesOnAllMonitors: {
        void root._rev;
        return root._values ? Boolean(root._values.showZonesOnAllMonitors) : false;
    }
    readonly property bool _filterByAspectRatio: {
        void root._rev;
        return root._values ? Boolean(root._values.filterByAspectRatio) : true;
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        return root.controller ? root.controller.isModifiedFromDefault(anchor) : false;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _setValue(anchor: string, value): void {
        if (root._values)
            root._values[anchor] = value;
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

            // ── Zone spanning ────────────────────────────────────────────
            SettingSection {
                id: zoneSpanSection

                objectName: "sectionZoneSpan"
                text: qsTr("Zone spanning")
                active: root._zoneSpanEnabled

                trailing: Style.Switch {
                    id: zoneSpanSwitch

                    objectName: "zoneSpanSwitch"
                    checked: root._zoneSpanEnabled
                    Accessible.name: qsTr("Enable zone spanning")
                    onToggled: root._setValue("zoneSpan", checked)
                }

                Component.onCompleted: scroller.registerSearchAnchor("zoneSpan", zoneSpanSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("zoneSpan", zoneSpanSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: spanTriggersRow

                        objectName: "rowSpanTriggers"
                        text: qsTr("Span key")
                        modified: root._isModified("spanTriggers")
                        onReset: root._reset("spanTriggers")

                        Component.onCompleted: scroller.registerSearchAnchor("spanTriggers", spanTriggersRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("spanTriggers", spanTriggersRow)

                        SnappingTriggerEditor {
                            controller: root.controller
                            anchor: "spanTriggers"
                            label: qsTr("Span key")
                        }
                    }

                    SettingRow {
                        id: zoneSpanToggleModeRow

                        objectName: "rowZoneSpanToggleMode"
                        text: qsTr("Key behavior")
                        modified: root._isModified("zoneSpanToggleMode")
                        onReset: root._reset("zoneSpanToggleMode")

                        Component.onCompleted: scroller.registerSearchAnchor("zoneSpanToggleMode", zoneSpanToggleModeRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("zoneSpanToggleMode", zoneSpanToggleModeRow)

                        Segmented {
                            id: zoneSpanToggleModeSegmented

                            objectName: "zoneSpanToggleModeSegmented"
                            label: qsTr("Key behavior")
                            options: [
                                {
                                    "value": false,
                                    "text": qsTr("Hold")
                                },
                                {
                                    "value": true,
                                    "text": qsTr("Toggle")
                                }
                            ]
                            onPicked: value => root._setValue("zoneSpanToggleMode", value)

                            Binding {
                                target: zoneSpanToggleModeSegmented
                                property: "value"
                                value: root._zoneSpanToggleMode
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: adjacentThresholdRow

                        objectName: "rowAdjacentThreshold"
                        text: qsTr("Distance to next zone")
                        modified: root._isModified("adjacentThreshold")
                        onReset: root._reset("adjacentThreshold")

                        Component.onCompleted: scroller.registerSearchAnchor("adjacentThreshold", adjacentThresholdRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("adjacentThreshold", adjacentThresholdRow)

                        Style.Slider {
                            id: adjacentThresholdSlider

                            objectName: "adjacentThresholdSlider"
                            from: Number(root._adjacentThresholdMeta.minimum ?? 5)
                            to: Number(root._adjacentThresholdMeta.maximum ?? 500)
                            stepSize: 5
                            decimals: 0
                            suffix: qsTr("px")
                            Accessible.name: qsTr("Distance to next zone")
                            onMoved: root._setValue("adjacentThreshold", Math.round(value))

                            Binding {
                                target: adjacentThresholdSlider
                                property: "value"
                                value: root._adjacentThreshold
                                when: !adjacentThresholdSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Snap assist ──────────────────────────────────────────────
            SettingSection {
                id: snapAssistSection

                objectName: "sectionSnapAssist"
                text: qsTr("Snap assist")
                active: root._snapAssistFeatureEnabled

                trailing: Style.Switch {
                    id: snapAssistSwitch

                    objectName: "snapAssistSwitch"
                    checked: root._snapAssistFeatureEnabled
                    Accessible.name: qsTr("Enable snap assist")
                    onToggled: root._setValue("snapAssist", checked)
                }

                Component.onCompleted: scroller.registerSearchAnchor("snapAssist", snapAssistSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("snapAssist", snapAssistSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: snapAssistEnabledRow

                        objectName: "rowSnapAssistEnabled"
                        text: qsTr("Window picker")
                        modified: root._isModified("snapAssistEnabled")
                        onReset: root._reset("snapAssistEnabled")

                        Component.onCompleted: scroller.registerSearchAnchor("snapAssistEnabled", snapAssistEnabledRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("snapAssistEnabled", snapAssistEnabledRow)

                        Segmented {
                            id: snapAssistEnabledSegmented

                            objectName: "snapAssistEnabledSegmented"
                            label: qsTr("Window picker")
                            options: [
                                {
                                    "value": true,
                                    "text": qsTr("After each snap")
                                },
                                {
                                    "value": false,
                                    "text": qsTr("With a key")
                                }
                            ]
                            onPicked: value => root._setValue("snapAssistEnabled", value)

                            Binding {
                                target: snapAssistEnabledSegmented
                                property: "value"
                                value: root._snapAssistAlwaysAfterSnap
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: snapAssistTriggersRow

                        objectName: "rowSnapAssistTriggers"
                        text: qsTr("Window picker key")
                        enabled: !root._snapAssistAlwaysAfterSnap
                        modified: root._isModified("snapAssistTriggers")
                        onReset: root._reset("snapAssistTriggers")

                        Component.onCompleted: scroller.registerSearchAnchor("snapAssistTriggers", snapAssistTriggersRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("snapAssistTriggers", snapAssistTriggersRow)

                        SnappingTriggerEditor {
                            controller: root.controller
                            anchor: "snapAssistTriggers"
                            label: qsTr("Window picker key")
                        }
                    }
                }
            }

            // ── Layouts ──────────────────────────────────────────────────
            SettingSection {
                id: layoutsSection

                objectName: "sectionLayouts"
                text: qsTr("Layouts")

                Component.onCompleted: scroller.registerSearchAnchor("layouts", layoutsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("layouts", layoutsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: showZonesOnAllMonitorsRow

                        objectName: "rowShowZonesOnAllMonitors"
                        text: qsTr("Zones on all screens while dragging")
                        modified: root._isModified("showZonesOnAllMonitors")
                        onReset: root._reset("showZonesOnAllMonitors")

                        Component.onCompleted: scroller.registerSearchAnchor("showZonesOnAllMonitors", showZonesOnAllMonitorsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("showZonesOnAllMonitors", showZonesOnAllMonitorsRow)

                        Style.Switch {
                            objectName: "showZonesOnAllMonitorsSwitch"
                            checked: root._showZonesOnAllMonitors
                            Accessible.name: qsTr("Zones on all screens while dragging")
                            onToggled: root._setValue("showZonesOnAllMonitors", checked)
                        }
                    }

                    SettingRow {
                        id: filterByAspectRatioRow

                        objectName: "rowFilterByAspectRatio"
                        text: qsTr("Filter layouts by screen shape")
                        modified: root._isModified("filterByAspectRatio")
                        onReset: root._reset("filterByAspectRatio")

                        Component.onCompleted: scroller.registerSearchAnchor("filterByAspectRatio", filterByAspectRatioRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("filterByAspectRatio", filterByAspectRatioRow)

                        Style.Switch {
                            objectName: "filterByAspectRatioSwitch"
                            checked: root._filterByAspectRatio
                            Accessible.name: qsTr("Filter layouts by screen shape")
                            onToggled: root._setValue("filterByAspectRatio", checked)
                        }
                    }
                }
            }
        }
    }
}
