// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Touchpad gestures: general gesture thresholds and per-mode swipe/pinch
// action bindings for Scrolling, Tiling, and Snapping modes.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject gestures: root.controller && root.controller.parts ? root.controller.parts.gestures : null
    readonly property QtObject _values: root.controller ? root.controller.values : null

    property int _rev: 0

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

    function _intValue(anchor: string): int {
        void root._rev;
        return root._values ? Math.round(Number(root._values[anchor] ?? 0)) : 0;
    }

    function _percentValue(anchor: string): int {
        void root._rev;
        if (!root._values)
            return 0;
        return Math.round(Number(root._values[anchor] ?? 0) * 100);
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

    function _setValue(anchor: string, value): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    component GestureActionRow: SettingRow {
        id: gestureRow

        required property string accessibleName
        required property string modeToken
        required property string typeToken
        required property int fingers
        required property string directionToken
        required property var optionsModel
        property string defaultAction: "none"
        property string comboObjectName: ""

        readonly property int revisionToken: root.gestures ? root.gestures.revision : 0
        readonly property string currentAction: {
            void gestureRow.revisionToken;
            if (!root.gestures)
                return "none";
            return root.gestures.actionFor(gestureRow.modeToken, gestureRow.typeToken, gestureRow.fingers, gestureRow.directionToken);
        }

        function _optionIndex(actionValue: string): int {
            if (!gestureRow.optionsModel || gestureRow.optionsModel.length === 0)
                return 0;
            for (let i = 0; i < gestureRow.optionsModel.length; ++i) {
                if (gestureRow.optionsModel[i].value === actionValue)
                    return i;
            }
            return 0;
        }

        modified: gestureRow.currentAction !== gestureRow.defaultAction
        onReset: {
            if (root.gestures)
                root.gestures.setActionFor(gestureRow.modeToken, gestureRow.typeToken, gestureRow.fingers, gestureRow.directionToken, gestureRow.defaultAction);
        }

        Style.ComboBox {
            id: gestureCombo

            objectName: gestureRow.comboObjectName
            width: 248
            model: gestureRow.optionsModel.map(o => o.text)
            Accessible.name: gestureRow.accessibleName
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = gestureRow._optionIndex(gestureRow.currentAction);
            }
            onActivated: idx => {
                if (root.gestures && idx >= 0 && idx < gestureRow.optionsModel.length)
                    root.gestures.setActionFor(gestureRow.modeToken, gestureRow.typeToken, gestureRow.fingers, gestureRow.directionToken, String(gestureRow.optionsModel[idx].value));
            }

            Binding {
                target: gestureCombo
                property: "currentIndex"
                value: gestureRow._optionIndex(gestureRow.currentAction)
                when: !gestureCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }
        }
    }

    component GesturePercentRow: SettingRow {
        id: percentRow

        required property string anchor
        readonly property string searchAnchor: percentRow.anchor
        readonly property var meta: root._meta(percentRow.anchor)

        objectName: "row_" + percentRow.anchor
        modified: root._isModified(percentRow.anchor)
        onReset: root._reset(percentRow.anchor)

        Component.onCompleted: scroller.registerSearchAnchor(percentRow.searchAnchor, percentRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(percentRow.searchAnchor, percentRow)

        Style.Slider {
            id: percentSlider

            objectName: "slider_" + percentRow.anchor
            from: Math.round(Number(percentRow.meta.minimum ?? 0) * 100)
            to: Math.round(Number(percentRow.meta.maximum ?? 1) * 100)
            stepSize: 1
            decimals: 0
            suffix: PlacementI18n.i18nc("percent unit", "%")
            Accessible.name: percentRow.text
            onMoved: root._setValue(percentRow.anchor, Math.round(value) / 100)

            Binding {
                target: percentSlider
                property: "value"
                value: root._percentValue(percentRow.anchor)
                when: !percentSlider.pressed
                restoreMode: Binding.RestoreNone
            }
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

            InlineMessage {
                objectName: "gesturesKwinConflictBanner"
                width: parent.width
                kind: "warning"
                visible: root.gestures !== null && root.gestures.hasKwinConflict && root._boolValue("gesturesEnabled")
                text: PlacementI18n.i18n("Some bound 3-finger or 4-finger swipes or 3-finger pinches overlap KWin defaults for virtual desktops, Overview, and Zoom. Bound gestures override KWin on active screens.")
            }

            // ── Touchpad Gestures General ────────────────────────────────
            SettingSection {
                id: generalSection

                readonly property string searchAnchor: "gesturesGeneral"

                objectName: "sectionGesturesGeneral"
                text: PlacementI18n.i18n("Touchpad gestures")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, generalSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, generalSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: gesturesEnabledRow

                        readonly property string searchAnchor: "gesturesEnabled"

                        objectName: "row_gesturesEnabled"
                        text: PlacementI18n.i18n("Enable touchpad gestures")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, gesturesEnabledRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, gesturesEnabledRow)

                        Style.Switch {
                            id: gesturesEnabledSwitch

                            objectName: "switch_gesturesEnabled"
                            Accessible.name: PlacementI18n.i18n("Enable touchpad gestures")
                            onToggled: root._setValue(gesturesEnabledRow.searchAnchor, checked)

                            Binding {
                                target: gesturesEnabledSwitch
                                property: "checked"
                                value: root._boolValue(gesturesEnabledRow.searchAnchor)
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: naturalScrollRow

                        readonly property string searchAnchor: "gesturesNaturalScroll"

                        objectName: "row_gesturesNaturalScroll"
                        text: PlacementI18n.i18n("Natural scroll panning")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, naturalScrollRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, naturalScrollRow)

                        Style.Switch {
                            id: naturalScrollSwitch

                            objectName: "switch_gesturesNaturalScroll"
                            Accessible.name: PlacementI18n.i18n("Natural scroll panning")
                            onToggled: root._setValue(naturalScrollRow.searchAnchor, checked)

                            Binding {
                                target: naturalScrollSwitch
                                property: "checked"
                                value: root._boolValue(naturalScrollRow.searchAnchor)
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: swipeThresholdRow

                        readonly property string searchAnchor: "gesturesSwipeThreshold"
                        readonly property var meta: root._meta(searchAnchor)

                        objectName: "row_gesturesSwipeThreshold"
                        text: PlacementI18n.i18n("Swipe distance threshold")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            swipeThresholdSpin.focus = false;
                            root._reset(searchAnchor);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, swipeThresholdRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, swipeThresholdRow)

                        Style.SpinBox {
                            id: swipeThresholdSpin

                            objectName: "spin_gesturesSwipeThreshold"
                            width: 148
                            from: Math.round(Number(swipeThresholdRow.meta.minimum ?? 20))
                            to: Math.round(Number(swipeThresholdRow.meta.maximum ?? 400))
                            stepSize: 5
                            suffix: PlacementI18n.i18nc("pixel unit", "px")
                            Accessible.name: PlacementI18n.i18n("Swipe distance threshold")
                            onValueModified: root._setValue(swipeThresholdRow.searchAnchor, value)

                            Binding {
                                target: swipeThresholdSpin
                                property: "value"
                                value: root._intValue(swipeThresholdRow.searchAnchor)
                                when: !swipeThresholdSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: axisLockDeadzoneRow

                        readonly property string searchAnchor: "gesturesAxisLockDeadzone"
                        readonly property var meta: root._meta(searchAnchor)

                        objectName: "row_gesturesAxisLockDeadzone"
                        text: PlacementI18n.i18n("Axis-lock deadzone")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            axisLockDeadzoneSpin.focus = false;
                            root._reset(searchAnchor);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, axisLockDeadzoneRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, axisLockDeadzoneRow)

                        Style.SpinBox {
                            id: axisLockDeadzoneSpin

                            objectName: "spin_gesturesAxisLockDeadzone"
                            width: 148
                            from: Math.round(Number(axisLockDeadzoneRow.meta.minimum ?? 0))
                            to: Math.round(Number(axisLockDeadzoneRow.meta.maximum ?? 100))
                            stepSize: 1
                            suffix: PlacementI18n.i18nc("pixel unit", "px")
                            Accessible.name: PlacementI18n.i18n("Axis-lock deadzone")
                            onValueModified: root._setValue(axisLockDeadzoneRow.searchAnchor, value)

                            Binding {
                                target: axisLockDeadzoneSpin
                                property: "value"
                                value: root._intValue(axisLockDeadzoneRow.searchAnchor)
                                when: !axisLockDeadzoneSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    GesturePercentRow {
                        anchor: "gesturesPinchThreshold"
                        text: PlacementI18n.i18n("Pinch scale threshold")
                    }

                    GesturePercentRow {
                        anchor: "gesturesPanSensitivity"
                        text: PlacementI18n.i18n("Pan sensitivity")
                    }
                }
            }

            // ── Scrolling Mode Gestures ──────────────────────────────────
            SettingSection {
                id: scrollingSection

                readonly property string searchAnchor: "gesturesScrolling"

                objectName: "sectionGesturesScrolling"
                text: PlacementI18n.i18n("Scrolling mode")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, scrollingSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, scrollingSection)

                SettingGroup {
                    width: parent.width

                    GestureActionRow {
                        objectName: "rowGestureScrollSwipe3Along"
                        comboObjectName: "comboGestureScrollSwipe3Along"
                        text: PlacementI18n.i18n("3-finger swipe along strip")
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger swipe along strip")
                        modeToken: "scroll"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "along_axis"
                        defaultAction: "scroll.pan_strip"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Pan scrolling strip (1:1)"),
                                "value": "scroll.pan_strip"
                            },
                            {
                                "text": PlacementI18n.i18n("Step column focus"),
                                "value": "scroll.focus_next"
                            },
                            {
                                "text": PlacementI18n.i18n("Move active column"),
                                "value": "scroll.move_column_next"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureScrollSwipe3Across"
                        comboObjectName: "comboGestureScrollSwipe3Across"
                        text: PlacementI18n.i18n("3-finger swipe across strip")
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger swipe across strip")
                        modeToken: "scroll"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "perpendicular_axis"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Focus window in column"),
                                "value": "scroll.focus_window_next"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle column tabs"),
                                "value": "scroll.cycle_tabs"
                            },
                            {
                                "text": PlacementI18n.i18n("Consume or expel window"),
                                "value": "scroll.consume_or_expel"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureScrollSwipe4Along"
                        comboObjectName: "comboGestureScrollSwipe4Along"
                        text: PlacementI18n.i18n("4-finger swipe along strip")
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 4-finger swipe along strip")
                        modeToken: "scroll"
                        typeToken: "swipe"
                        fingers: 4
                        directionToken: "along_axis"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Move active column"),
                                "value": "scroll.move_column_next"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap active column"),
                                "value": "scroll.swap_column"
                            },
                            {
                                "text": PlacementI18n.i18n("Jump to first column"),
                                "value": "scroll.focus_first"
                            },
                            {
                                "text": PlacementI18n.i18n("Jump to last column"),
                                "value": "scroll.focus_last"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureScrollPinchIn"
                        comboObjectName: "comboGestureScrollPinchIn"
                        text: PlacementI18n.i18n("3-finger pinch in")
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger pinch in")
                        modeToken: "scroll"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_in"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle narrower column width"),
                                "value": "scroll.cycle_width_narrower"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle full-width column"),
                                "value": "scroll.toggle_maximize_column"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "scroll.toggle_float"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureScrollPinchOut"
                        comboObjectName: "comboGestureScrollPinchOut"
                        text: PlacementI18n.i18n("3-finger pinch out")
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger pinch out")
                        modeToken: "scroll"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_out"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle wider column width"),
                                "value": "scroll.cycle_width_wider"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle full-width column"),
                                "value": "scroll.toggle_maximize_column"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "scroll.toggle_float"
                            }
                        ]
                    }
                }
            }

            // ── Tiling Mode Gestures ─────────────────────────────────────
            SettingSection {
                id: tilingSection

                readonly property string searchAnchor: "gesturesAutotiling"

                objectName: "sectionGesturesAutotiling"
                text: PlacementI18n.i18n("Tiling mode")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, tilingSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, tilingSection)

                SettingGroup {
                    width: parent.width

                    GestureActionRow {
                        objectName: "rowGestureTileSwipe3"
                        comboObjectName: "comboGestureTileSwipe3"
                        text: PlacementI18n.i18n("3-finger directional swipe")
                        accessibleName: PlacementI18n.i18n("Tiling mode: 3-finger directional swipe")
                        modeToken: "autotile"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "any"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Focus neighboring tile"),
                                "value": "tile.focus_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap with neighboring tile"),
                                "value": "tile.swap_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Rotate layout"),
                                "value": "tile.rotate_layout"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureTileSwipe4"
                        comboObjectName: "comboGestureTileSwipe4"
                        text: PlacementI18n.i18n("4-finger directional swipe")
                        accessibleName: PlacementI18n.i18n("Tiling mode: 4-finger directional swipe")
                        modeToken: "autotile"
                        typeToken: "swipe"
                        fingers: 4
                        directionToken: "any"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap with neighboring tile"),
                                "value": "tile.swap_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle tiling algorithm"),
                                "value": "tile.cycle_algorithm"
                            },
                            {
                                "text": PlacementI18n.i18n("Move window to master"),
                                "value": "tile.move_to_master"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureTilePinchIn"
                        comboObjectName: "comboGestureTilePinchIn"
                        text: PlacementI18n.i18n("3-finger pinch in")
                        accessibleName: PlacementI18n.i18n("Tiling mode: 3-finger pinch in")
                        modeToken: "autotile"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_in"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Decrease master split ratio"),
                                "value": "tile.decrease_master_ratio"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle monocle layout"),
                                "value": "tile.toggle_monocle"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "tile.toggle_float"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureTilePinchOut"
                        comboObjectName: "comboGestureTilePinchOut"
                        text: PlacementI18n.i18n("3-finger pinch out")
                        accessibleName: PlacementI18n.i18n("Tiling mode: 3-finger pinch out")
                        modeToken: "autotile"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_out"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Increase master split ratio"),
                                "value": "tile.increase_master_ratio"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle monocle layout"),
                                "value": "tile.toggle_monocle"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "tile.toggle_float"
                            }
                        ]
                    }
                }
            }

            // ── Snapping Mode Gestures ───────────────────────────────────
            SettingSection {
                id: snappingSection

                readonly property string searchAnchor: "gesturesSnapping"

                objectName: "sectionGesturesSnapping"
                text: PlacementI18n.i18n("Snapping mode")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, snappingSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, snappingSection)

                SettingGroup {
                    width: parent.width

                    GestureActionRow {
                        objectName: "rowGestureSnapSwipe3"
                        comboObjectName: "comboGestureSnapSwipe3"
                        text: PlacementI18n.i18n("3-finger directional swipe")
                        accessibleName: PlacementI18n.i18n("Snapping mode: 3-finger directional swipe")
                        modeToken: "snap"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "any"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Focus adjacent zone"),
                                "value": "snap.focus_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Move window to adjacent zone"),
                                "value": "snap.move_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap window with adjacent zone"),
                                "value": "snap.swap_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Expand across neighboring zones"),
                                "value": "snap.expand_across_zones"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureSnapSwipe4"
                        comboObjectName: "comboGestureSnapSwipe4"
                        text: PlacementI18n.i18n("4-finger horizontal swipe")
                        accessibleName: PlacementI18n.i18n("Snapping mode: 4-finger horizontal swipe")
                        modeToken: "snap"
                        typeToken: "swipe"
                        fingers: 4
                        directionToken: "along_axis"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle windows in active zone"),
                                "value": "snap.cycle_zone_windows"
                            },
                            {
                                "text": PlacementI18n.i18n("Switch zone layout"),
                                "value": "snap.switch_layout"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureSnapPinchIn"
                        comboObjectName: "comboGestureSnapPinchIn"
                        text: PlacementI18n.i18n("3-finger pinch in")
                        accessibleName: PlacementI18n.i18n("Snapping mode: 3-finger pinch in")
                        modeToken: "snap"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_in"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle zone overlay"),
                                "value": "snap.toggle_overlay"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "snap.toggle_float"
                            }
                        ]
                    }

                    GestureActionRow {
                        objectName: "rowGestureSnapPinchOut"
                        comboObjectName: "comboGestureSnapPinchOut"
                        text: PlacementI18n.i18n("3-finger pinch out")
                        accessibleName: PlacementI18n.i18n("Snapping mode: 3-finger pinch out")
                        modeToken: "snap"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_out"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle zone overlay"),
                                "value": "snap.toggle_overlay"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "snap.toggle_float"
                            }
                        ]
                    }
                }
            }
        }
    }
}
