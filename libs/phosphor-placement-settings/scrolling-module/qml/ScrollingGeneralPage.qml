// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Scrolling > General: Strip direction (per-screen), View, Columns, Mouse wheel
// scrolling, and Edge scrolling while dragging.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property int _rev: root.controller ? root.controller.revision : 0

    readonly property var _viewScrollStepMeta: root.controller ? root.controller.meta("viewScrollStep") : ({})
    readonly property var _dragScrollTriggerWidthMeta: root.controller ? root.controller.meta("dragScrollTriggerWidth") : ({})
    readonly property var _dragScrollDelayMsMeta: root.controller ? root.controller.meta("dragScrollDelayMs") : ({})
    readonly property var _dragScrollMaxSpeedMeta: root.controller ? root.controller.meta("dragScrollMaxSpeed") : ({})

    readonly property var _stripAxisOptions: [
        {
            "value": 0,
            "text": qsTr("Match screen shape")
        },
        {
            "value": 1,
            "text": qsTr("Side to side")
        },
        {
            "value": 2,
            "text": qsTr("Top to bottom")
        }
    ]

    readonly property int _effectiveStripAxis: {
        void root._rev;
        return root.controller ? root.controller.effectiveStripAxis() : 0;
    }
    readonly property int _centerFocusedColumn: {
        void root._rev;
        return root._values ? Number(root._values.centerFocusedColumn) : 0;
    }
    readonly property bool _alwaysCenterSingleColumn: {
        void root._rev;
        return root._values ? Boolean(root._values.alwaysCenterSingleColumn) : false;
    }
    readonly property bool _centerShortColumns: {
        void root._rev;
        return root._values ? Boolean(root._values.centerShortColumns) : false;
    }
    readonly property bool _cropStraddlers: {
        void root._rev;
        return root._values ? Boolean(root._values.cropStraddlers) : true;
    }
    readonly property int _viewScrollStep: {
        void root._rev;
        return root._values ? Number(root._values.viewScrollStep) : Number(root._viewScrollStepMeta.defaultValue ?? 25);
    }
    readonly property bool _dropSideLinks: {
        void root._rev;
        return root._values ? Boolean(root._values.dropSideLinks) : true;
    }
    readonly property bool _groupSameAppAsTabs: {
        void root._rev;
        return root._values ? Boolean(root._values.groupSameAppAsTabs) : false;
    }
    readonly property bool _wheelScrollEnabled: {
        void root._rev;
        return root._values ? Boolean(root._values.wheelScroll) : true;
    }
    readonly property bool _wheelFocusInverted: {
        void root._rev;
        return root._values ? Boolean(root._values.wheelFocusInverted) : false;
    }
    readonly property bool _wheelTriggersCollide: {
        void root._rev;
        return root.controller ? Boolean(root.controller.wheelTriggersCollide) : false;
    }
    readonly property bool _dragScrollEnabled: {
        void root._rev;
        return root._values ? Boolean(root._values.dragScroll) : true;
    }
    readonly property int _dragScrollTriggerWidth: {
        void root._rev;
        return root._values ? Number(root._values.dragScrollTriggerWidth) : Number(root._dragScrollTriggerWidthMeta.defaultValue ?? 30);
    }
    readonly property int _dragScrollDelayMs: {
        void root._rev;
        return root._values ? Number(root._values.dragScrollDelayMs) : Number(root._dragScrollDelayMsMeta.defaultValue ?? 100);
    }
    readonly property int _dragScrollMaxSpeed: {
        void root._rev;
        return root._values ? Number(root._values.dragScrollMaxSpeed) : Number(root._dragScrollMaxSpeedMeta.defaultValue ?? 1500);
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        return root.controller ? root.controller.isModifiedFromDefault(anchor) : false;
    }

    function _reset(anchor: string): void {
        if (!root.controller)
            return;
        if (anchor === "stripAxis" && root.controller.selectedScreen !== "")
            root.controller.clearScreenAxisOverride(root.controller.selectedScreen);
        else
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

            // ── Strip ────────────────────────────────────────────────────
            SettingSection {
                id: stripSection

                objectName: "sectionStrip"
                text: qsTr("Strip")

                trailing: ScreenBar {
                    id: stripScreenBar

                    objectName: "stripScreenBar"
                    visible: root.controller !== null && root.controller.screenItems.length > 0
                    screens: root.controller ? root.controller.screenItems : []
                    currentScreen: root.controller ? root.controller.selectedScreen : ""
                    currentScreenModified: {
                        void root._rev;
                        return root.controller ? Boolean(root.controller.currentScreenModified) : false;
                    }
                    onScreenPicked: screenId => {
                        if (root.controller)
                            root.controller.selectedScreen = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        if (root.controller)
                            root.controller.clearScreenAxisOverride(screenId);
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor("strip", stripSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("strip", stripSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: stripAxisRow

                        objectName: "rowStripAxis"
                        text: qsTr("Strip direction")
                        modified: root._isModified("stripAxis")
                        onReset: root._reset("stripAxis")

                        Component.onCompleted: scroller.registerSearchAnchor("stripAxis", stripAxisRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("stripAxis", stripAxisRow)

                        Style.ComboBox {
                            id: stripAxisCombo

                            objectName: "stripAxisCombo"
                            implicitWidth: 200
                            model: root._stripAxisOptions.map(o => o.text)
                            Accessible.name: qsTr("Strip direction")
                            onActivated: index => {
                                if (root.controller && index >= 0 && index < root._stripAxisOptions.length)
                                    root.controller.setEffectiveStripAxis(root._stripAxisOptions[index].value);
                            }

                            Binding {
                                target: stripAxisCombo
                                property: "currentIndex"
                                value: Math.max(0, root._stripAxisOptions.findIndex(o => o.value === root._effectiveStripAxis))
                                when: !stripAxisCombo.popup.visible
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── View ─────────────────────────────────────────────────────
            SettingSection {
                id: viewSection

                objectName: "sectionView"
                text: qsTr("View")

                Component.onCompleted: scroller.registerSearchAnchor("view", viewSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("view", viewSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: centerFocusedColumnRow

                        objectName: "rowCenterFocusedColumn"
                        text: qsTr("Center focused column")
                        modified: root._isModified("centerFocusedColumn")
                        onReset: root._reset("centerFocusedColumn")

                        Component.onCompleted: scroller.registerSearchAnchor("centerFocusedColumn", centerFocusedColumnRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("centerFocusedColumn", centerFocusedColumnRow)

                        Segmented {
                            id: centerFocusedColumnSegmented

                            objectName: "centerFocusedColumnSegmented"
                            label: qsTr("Center focused column")
                            options: [
                                {
                                    "value": 0,
                                    "text": qsTr("Never")
                                },
                                {
                                    "value": 2,
                                    "text": qsTr("When it does not fit")
                                },
                                {
                                    "value": 1,
                                    "text": qsTr("Always")
                                }
                            ]
                            onPicked: value => root._setValue("centerFocusedColumn", value)

                            Binding {
                                target: centerFocusedColumnSegmented
                                property: "value"
                                value: root._centerFocusedColumn
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: alwaysCenterSingleColumnRow

                        objectName: "rowAlwaysCenterSingleColumn"
                        text: qsTr("Center single column")
                        modified: root._isModified("alwaysCenterSingleColumn")
                        onReset: root._reset("alwaysCenterSingleColumn")

                        Component.onCompleted: scroller.registerSearchAnchor("alwaysCenterSingleColumn", alwaysCenterSingleColumnRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("alwaysCenterSingleColumn", alwaysCenterSingleColumnRow)

                        Style.Switch {
                            objectName: "alwaysCenterSingleColumnSwitch"
                            checked: root._alwaysCenterSingleColumn
                            Accessible.name: qsTr("Center single column")
                            onToggled: root._setValue("alwaysCenterSingleColumn", checked)
                        }
                    }

                    SettingRow {
                        id: centerShortColumnsRow

                        objectName: "rowCenterShortColumns"
                        text: qsTr("Center short columns")
                        modified: root._isModified("centerShortColumns")
                        onReset: root._reset("centerShortColumns")

                        Component.onCompleted: scroller.registerSearchAnchor("centerShortColumns", centerShortColumnsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("centerShortColumns", centerShortColumnsRow)

                        Style.Switch {
                            objectName: "centerShortColumnsSwitch"
                            checked: root._centerShortColumns
                            Accessible.name: qsTr("Center short columns")
                            onToggled: root._setValue("centerShortColumns", checked)
                        }
                    }

                    SettingRow {
                        id: cropStraddlersRow

                        objectName: "rowCropStraddlers"
                        text: qsTr("Crop columns at screen edge")
                        modified: root._isModified("cropStraddlers")
                        onReset: root._reset("cropStraddlers")

                        Component.onCompleted: scroller.registerSearchAnchor("cropStraddlers", cropStraddlersRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("cropStraddlers", cropStraddlersRow)

                        Style.Switch {
                            objectName: "cropStraddlersSwitch"
                            checked: root._cropStraddlers
                            Accessible.name: qsTr("Crop columns at screen edge")
                            onToggled: root._setValue("cropStraddlers", checked)
                        }
                    }

                    SettingRow {
                        id: viewScrollStepRow

                        objectName: "rowViewScrollStep"
                        text: qsTr("View scroll step")
                        modified: root._isModified("viewScrollStep")
                        onReset: root._reset("viewScrollStep")

                        Component.onCompleted: scroller.registerSearchAnchor("viewScrollStep", viewScrollStepRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("viewScrollStep", viewScrollStepRow)

                        Style.Slider {
                            id: viewScrollStepSlider

                            objectName: "viewScrollStepSlider"
                            from: Number(root._viewScrollStepMeta.minimum ?? 1)
                            to: Number(root._viewScrollStepMeta.maximum ?? 50)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("%")
                            Accessible.name: qsTr("View scroll step")
                            onMoved: root._setValue("viewScrollStep", Math.round(value))

                            Binding {
                                target: viewScrollStepSlider
                                property: "value"
                                value: root._viewScrollStep
                                when: !viewScrollStepSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Columns ──────────────────────────────────────────────────
            SettingSection {
                id: columnsSection

                objectName: "sectionColumns"
                text: qsTr("Columns")

                Component.onCompleted: scroller.registerSearchAnchor("columns", columnsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("columns", columnsSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: dropSideLinksRow

                        objectName: "rowDropSideLinks"
                        text: qsTr("Link columns when dropped side by side")
                        modified: root._isModified("dropSideLinks")
                        onReset: root._reset("dropSideLinks")

                        Component.onCompleted: scroller.registerSearchAnchor("dropSideLinks", dropSideLinksRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("dropSideLinks", dropSideLinksRow)

                        Style.Switch {
                            objectName: "dropSideLinksSwitch"
                            checked: root._dropSideLinks
                            Accessible.name: qsTr("Link columns when dropped side by side")
                            onToggled: root._setValue("dropSideLinks", checked)
                        }
                    }

                    SettingRow {
                        id: groupSameAppAsTabsRow

                        objectName: "rowGroupSameAppAsTabs"
                        text: qsTr("Group app windows as tabs")
                        modified: root._isModified("groupSameAppAsTabs")
                        onReset: root._reset("groupSameAppAsTabs")

                        Component.onCompleted: scroller.registerSearchAnchor("groupSameAppAsTabs", groupSameAppAsTabsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("groupSameAppAsTabs", groupSameAppAsTabsRow)

                        Style.Switch {
                            objectName: "groupSameAppAsTabsSwitch"
                            checked: root._groupSameAppAsTabs
                            Accessible.name: qsTr("Group app windows as tabs")
                            onToggled: root._setValue("groupSameAppAsTabs", checked)
                        }
                    }
                }
            }

            // ── Scroll with mouse wheel ──────────────────────────────────
            SettingSection {
                id: wheelScrollSection

                objectName: "sectionWheelScroll"
                text: qsTr("Scroll with mouse wheel")
                active: root._wheelScrollEnabled

                trailing: Style.Switch {
                    id: wheelScrollSwitch

                    objectName: "wheelScrollSwitch"
                    checked: root._wheelScrollEnabled
                    Accessible.name: qsTr("Enable mouse wheel scrolling")
                    onToggled: root._setValue("wheelScroll", checked)
                }

                Component.onCompleted: scroller.registerSearchAnchor("wheelScroll", wheelScrollSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("wheelScroll", wheelScrollSection)

                InlineMessage {
                    width: parent.width
                    visible: root._wheelScrollEnabled && root._wheelTriggersCollide
                    kind: "warning"
                    text: qsTr("Column focus and view scroll share a key. Column focus takes priority.")
                }

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: wheelFocusTriggersRow

                        objectName: "rowWheelFocusTriggers"
                        text: qsTr("Column focus key")
                        modified: root._isModified("wheelFocusTriggers")
                        onReset: root._reset("wheelFocusTriggers")

                        Component.onCompleted: scroller.registerSearchAnchor("wheelFocusTriggers", wheelFocusTriggersRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("wheelFocusTriggers", wheelFocusTriggersRow)

                        ScrollingTriggerEditor {
                            controller: root.controller
                            anchor: "wheelFocusTriggers"
                            label: qsTr("Column focus key")
                        }
                    }

                    SettingRow {
                        id: wheelViewTriggersRow

                        objectName: "rowWheelViewTriggers"
                        text: qsTr("View scroll key")
                        modified: root._isModified("wheelViewTriggers")
                        onReset: root._reset("wheelViewTriggers")

                        Component.onCompleted: scroller.registerSearchAnchor("wheelViewTriggers", wheelViewTriggersRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("wheelViewTriggers", wheelViewTriggersRow)

                        ScrollingTriggerEditor {
                            controller: root.controller
                            anchor: "wheelViewTriggers"
                            label: qsTr("View scroll key")
                        }
                    }

                    SettingRow {
                        id: wheelFocusInvertedRow

                        objectName: "rowWheelFocusInverted"
                        text: qsTr("Invert wheel direction")
                        modified: root._isModified("wheelFocusInverted")
                        onReset: root._reset("wheelFocusInverted")

                        Component.onCompleted: scroller.registerSearchAnchor("wheelFocusInverted", wheelFocusInvertedRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("wheelFocusInverted", wheelFocusInvertedRow)

                        Style.Switch {
                            objectName: "wheelFocusInvertedSwitch"
                            checked: root._wheelFocusInverted
                            Accessible.name: qsTr("Invert wheel direction")
                            onToggled: root._setValue("wheelFocusInverted", checked)
                        }
                    }
                }
            }

            // ── Edge scrolling while dragging ────────────────────────────
            SettingSection {
                id: dragScrollSection

                objectName: "sectionDragScroll"
                text: qsTr("Edge scrolling while dragging")
                active: root._dragScrollEnabled

                trailing: Style.Switch {
                    id: dragScrollSwitch

                    objectName: "dragScrollSwitch"
                    checked: root._dragScrollEnabled
                    Accessible.name: qsTr("Enable edge scrolling while dragging")
                    onToggled: root._setValue("dragScroll", checked)
                }

                Component.onCompleted: scroller.registerSearchAnchor("dragScroll", dragScrollSection)
                Component.onDestruction: scroller.unregisterSearchAnchor("dragScroll", dragScrollSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: dragScrollTriggerWidthRow

                        objectName: "rowDragScrollTriggerWidth"
                        text: qsTr("Trigger distance")
                        modified: root._isModified("dragScrollTriggerWidth")
                        onReset: root._reset("dragScrollTriggerWidth")

                        Component.onCompleted: scroller.registerSearchAnchor("dragScrollTriggerWidth", dragScrollTriggerWidthRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("dragScrollTriggerWidth", dragScrollTriggerWidthRow)

                        Style.Slider {
                            id: dragScrollTriggerWidthSlider

                            objectName: "dragScrollTriggerWidthSlider"
                            from: Number(root._dragScrollTriggerWidthMeta.minimum ?? 1)
                            to: Number(root._dragScrollTriggerWidthMeta.maximum ?? 300)
                            stepSize: 1
                            decimals: 0
                            suffix: qsTr("px")
                            Accessible.name: qsTr("Trigger distance")
                            onMoved: root._setValue("dragScrollTriggerWidth", Math.round(value))

                            Binding {
                                target: dragScrollTriggerWidthSlider
                                property: "value"
                                value: root._dragScrollTriggerWidth
                                when: !dragScrollTriggerWidthSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: dragScrollDelayMsRow

                        objectName: "rowDragScrollDelayMs"
                        text: qsTr("Start delay")
                        modified: root._isModified("dragScrollDelayMs")
                        onReset: root._reset("dragScrollDelayMs")

                        Component.onCompleted: scroller.registerSearchAnchor("dragScrollDelayMs", dragScrollDelayMsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("dragScrollDelayMs", dragScrollDelayMsRow)

                        Style.Slider {
                            id: dragScrollDelayMsSlider

                            objectName: "dragScrollDelayMsSlider"
                            from: Number(root._dragScrollDelayMsMeta.minimum ?? 0)
                            to: Number(root._dragScrollDelayMsMeta.maximum ?? 2000)
                            stepSize: 10
                            decimals: 0
                            format: v => Math.round(v) === 0 ? qsTr("Off") : qsTr("%1 ms").arg(Math.round(v))
                            Accessible.name: qsTr("Start delay")
                            onMoved: root._setValue("dragScrollDelayMs", Math.round(value))

                            Binding {
                                target: dragScrollDelayMsSlider
                                property: "value"
                                value: root._dragScrollDelayMs
                                when: !dragScrollDelayMsSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: dragScrollMaxSpeedRow

                        objectName: "rowDragScrollMaxSpeed"
                        text: qsTr("Maximum speed")
                        modified: root._isModified("dragScrollMaxSpeed")
                        onReset: root._reset("dragScrollMaxSpeed")

                        Component.onCompleted: scroller.registerSearchAnchor("dragScrollMaxSpeed", dragScrollMaxSpeedRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor("dragScrollMaxSpeed", dragScrollMaxSpeedRow)

                        Style.Slider {
                            id: dragScrollMaxSpeedSlider

                            objectName: "dragScrollMaxSpeedSlider"
                            from: Number(root._dragScrollMaxSpeedMeta.minimum ?? 50)
                            to: Number(root._dragScrollMaxSpeedMeta.maximum ?? 10000)
                            stepSize: 50
                            decimals: 0
                            suffix: qsTr("px/s")
                            Accessible.name: qsTr("Maximum speed")
                            onMoved: root._setValue("dragScrollMaxSpeed", Math.round(value))

                            Binding {
                                target: dragScrollMaxSpeedSlider
                                property: "value"
                                value: root._dragScrollMaxSpeed
                                when: !dragScrollMaxSpeedSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }
        }
    }
}
