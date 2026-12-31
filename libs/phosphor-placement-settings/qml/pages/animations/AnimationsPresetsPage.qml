// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import QtQuick.Window
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

/**
 * @brief Animations -> Presets: built-in and user curve / spring presets.
 *
 * Built-ins live in the CurvePresets singleton; user presets are read
 * from `~/.local/share/phosphor-works/profiles/` via
 * `AnimationsPageController.userPresets()`.
 *
 * "Use as default" routes through `PlacementContext.settings.animationEasingCurve`,
 * and additionally through `animationDuration` when the preset carries one.
 */
Item {
    id: root

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    readonly property Item _overlay: T.Overlay.overlay
    readonly property QtObject shaders: root.controller.parts.shaders
    property var userPresetsList: root.shaders.userPresets()
    readonly property var _easingUserPresets: filterUserPresets(false)
    readonly property var _springUserPresets: filterUserPresets(true)
    property string _deletingPresetName: ""
    property Item _deleteReturnFocus: null
    property Item _deleteFallbackFocus: null

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function isSpringEntry(curveStr: var): bool {
        return typeof curveStr === "string" && curveStr.indexOf("spring:") === 0;
    }

    function filterUserPresets(wantSpring: bool): var {
        const result = [];
        for (let i = 0; i < userPresetsList.length; ++i) {
            const entry = userPresetsList[i];
            const isSpring = isSpringEntry(entry.curve);
            if (isSpring === wantSpring)
                result.push(entry);
        }
        return result;
    }

    function _usableDuration(d: var): int {
        return (typeof d === "number" && isFinite(d) && d > 0) ? Math.round(d) : -1;
    }

    function applyAsDefault(curveStr: string, duration: var): void {
        PlacementContext.settings.animationEasingCurve = curveStr;
        const ms = root._usableDuration(duration);
        if (ms > 0)
            PlacementContext.settings.animationDuration = ms;
    }

    function _openDeleteConfirm(presetName: string, triggerItem: Item, fallbackItem: Item): void {
        root._deleteReturnFocus = triggerItem ?? Window.activeFocusItem;
        root._deleteFallbackFocus = fallbackItem ?? easingSectionToggle;
        deletePresetConfirm.presetName = presetName;
        deletePresetConfirm.open();
    }

    function _confirmDelete(): void {
        if (!deletePresetConfirm.opened)
            return;
        const name = deletePresetConfirm.presetName;
        root._deletingPresetName = name;
        if (!root.shaders.removeUserPreset(name))
            root._deletingPresetName = "";
        deletePresetConfirm.close();
    }

    objectName: "animationsPresetsPage"

    Connections {
        target: root.shaders

        function onUserPresetsChanged() {
            scroller.holdContentHeight();
            root.userPresetsList = root.shaders.userPresets();
            root._deletingPresetName = "";
        }
    }

    T.Popup {
        id: deletePresetConfirm

        property string presetName: ""

        readonly property Item _host: root._overlay ?? root

        objectName: "deletePresetPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        margins: Metrics.space8
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const preferred = 440;
            const avail = deletePresetConfirm._host && deletePresetConfirm._host.width > 0 ? Math.max(0, deletePresetConfirm._host.width - 2 * deletePresetConfirm.margins) : preferred;
            return Math.min(preferred, avail);
        }
        height: {
            const avail = deletePresetConfirm._host && deletePresetConfirm._host.height > 0 ? Math.max(0, deletePresetConfirm._host.height - 2 * deletePresetConfirm.margins) : deletePresetCard.implicitHeight;
            return Math.min(deletePresetCard.implicitHeight, avail);
        }

        onVisibleChanged: PlacementWindow.holdHistoryInput(root, deletePresetConfirm, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, deletePresetConfirm, false)

        onOpened: deletePresetCard.forceActiveFocus()
        onClosed: {
            const restoreTarget = root._deleteReturnFocus;
            const fallbackTarget = root._deleteFallbackFocus ?? easingSectionToggle;
            root._deleteReturnFocus = null;
            root._deleteFallbackFocus = null;
            if (restoreTarget && restoreTarget.parent && restoreTarget.Window.window !== null && restoreTarget.visible && restoreTarget.enabled)
                restoreTarget.forceActiveFocus(Qt.OtherFocusReason);
            else if (fallbackTarget && fallbackTarget.Window.window !== null && fallbackTarget.visible && fallbackTarget.enabled)
                fallbackTarget.forceActiveFocus(Qt.OtherFocusReason);
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: deletePresetCard

            objectName: "deletePresetCard"
            width: deletePresetConfirm.width
            title: PlacementI18n.i18n("Delete preset?")
            text: PlacementI18n.i18n("“%1” will be permanently removed.", deletePresetConfirm.presetName)
            acceptText: PlacementI18n.i18n("Delete")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"
            onAccepted: root._confirmDelete()
            onRejected: deletePresetConfirm.close()
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: content.implicitHeight + 2 * Metrics.pageMargin
        clip: true

        Column {
            id: content

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            // ════════════════ EASING PRESETS ════════════════
            SettingSection {
                id: easingPresetsSection

                readonly property string searchAnchor: "easingPresets"
                property bool expanded: true

                objectName: "sectionEasingPresets"
                width: parent.width
                text: PlacementI18n.i18n("Easing presets")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, easingPresetsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, easingPresetsSection)

                trailing: IconButton {
                    id: easingSectionToggle

                    objectName: "easingPresetsToggleButton"
                    iconName: easingPresetsSection.expanded ? "chevronDown" : "chevronRight"
                    text: easingPresetsSection.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
                    onClicked: easingPresetsSection.expanded = !easingPresetsSection.expanded
                }

                SettingGroup {
                    width: parent.width
                    visible: easingPresetsSection.expanded

                    // Built-in easing presets
                    Repeater {
                        model: CurvePresets.quickPresets

                        delegate: Item {
                            id: builtInEasingRow

                            required property var modelData
                            required property int index

                            readonly property int usableDuration: root._usableDuration(modelData.duration)

                            width: parent ? parent.width : 0
                            implicitHeight: Math.max(Metrics.rowHeight, builtInEasingThumb.implicitHeight + Metrics.space16)

                            Rectangle {
                                width: parent.width
                                height: Metrics.lineWidth
                                color: Theme.line
                                visible: builtInEasingRow.index > 0
                            }

                            CurveThumbnail {
                                id: builtInEasingThumb

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                curve: builtInEasingRow.modelData.curve
                                timingMode: CurvePresets.timingModeEasing
                                Accessible.name: PlacementI18n.i18n("Curve preview for %1", builtInEasingRow.modelData.label)
                            }

                            PushButton {
                                id: builtInEasingApplyBtn

                                objectName: "useEasingPreset_" + builtInEasingRow.index
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                Accessible.name: PlacementI18n.i18n("Use %1 as default", builtInEasingRow.modelData.label)
                                text: PlacementI18n.i18n("Use as default")
                                onClicked: root.applyAsDefault(builtInEasingRow.modelData.curve, builtInEasingRow.modelData.duration)
                            }

                            Column {
                                anchors.left: builtInEasingThumb.right
                                anchors.leftMargin: Metrics.space12
                                anchors.right: builtInEasingApplyBtn.left
                                anchors.rightMargin: Metrics.space12
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Metrics.space2

                                Text {
                                    width: parent.width
                                    text: builtInEasingRow.modelData.label
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.text
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textBody
                                    font.weight: Metrics.weightStrong
                                }

                                Text {
                                    width: parent.width
                                    text: builtInEasingRow.usableDuration > 0 ? PlacementI18n.i18nc("curve, then duration in milliseconds", "%1 · %2 ms", builtInEasingRow.modelData.curve, builtInEasingRow.usableDuration) : builtInEasingRow.modelData.curve
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.muted
                                    font.family: Metrics.fontMono
                                    font.pixelSize: Metrics.textLabel
                                    font.weight: Metrics.weightBody
                                }
                            }
                        }
                    }

                    // Divider before user presets
                    Rectangle {
                        width: parent.width
                        height: Metrics.lineWidth
                        color: Theme.line
                        visible: root._easingUserPresets.length > 0
                    }

                    // User easing presets
                    Repeater {
                        model: root._easingUserPresets

                        delegate: Item {
                            id: userEasingRow

                            required property var modelData
                            required property int index

                            readonly property int usableDuration: root._usableDuration(modelData.duration)

                            objectName: "userEasingPresetRow_" + userEasingRow.index
                            width: parent ? parent.width : 0
                            implicitHeight: Math.max(Metrics.rowHeight, userEasingThumb.implicitHeight + Metrics.space16)

                            Rectangle {
                                width: parent.width
                                height: Metrics.lineWidth
                                color: Theme.line
                                visible: userEasingRow.index > 0
                            }

                            CurveThumbnail {
                                id: userEasingThumb

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                curve: userEasingRow.modelData.curve || CurvePresets.defaultEasingCurve
                                timingMode: CurvePresets.timingModeEasing
                                Accessible.name: PlacementI18n.i18n("Curve preview for %1", userEasingRow.modelData.name)
                            }

                            Row {
                                id: userEasingActions

                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Metrics.space8

                                PushButton {
                                    objectName: "useUserEasingPreset_" + userEasingRow.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    Accessible.name: PlacementI18n.i18n("Use %1 as default", userEasingRow.modelData.name)
                                    text: PlacementI18n.i18n("Use as default")
                                    onClicked: root.applyAsDefault(userEasingRow.modelData.curve, userEasingRow.modelData.duration)
                                }

                                TipIconButton {
                                    id: deleteUserEasingBtn

                                    objectName: "deleteUserEasingPreset_" + userEasingRow.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    iconName: "trash"
                                    text: PlacementI18n.i18n("Delete preset %1", userEasingRow.modelData.name)
                                    enabled: root._deletingPresetName !== userEasingRow.modelData.name
                                    onClicked: root._openDeleteConfirm(userEasingRow.modelData.name, deleteUserEasingBtn, easingSectionToggle)
                                }
                            }

                            Column {
                                anchors.left: userEasingThumb.right
                                anchors.leftMargin: Metrics.space12
                                anchors.right: userEasingActions.left
                                anchors.rightMargin: Metrics.space12
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Metrics.space2

                                Text {
                                    width: parent.width
                                    text: PlacementI18n.i18nc("marks a user-created preset", "★ %1", userEasingRow.modelData.name)
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    Accessible.name: PlacementI18n.i18n("User preset %1", userEasingRow.modelData.name)
                                    color: Theme.text
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textBody
                                    font.weight: Metrics.weightStrong
                                }

                                Text {
                                    width: parent.width
                                    text: userEasingRow.usableDuration > 0 ? PlacementI18n.i18nc("curve, then duration in milliseconds", "%1 · %2 ms", userEasingRow.modelData.curve || "", userEasingRow.usableDuration) : (userEasingRow.modelData.curve || "")
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.muted
                                    font.family: Metrics.fontMono
                                    font.pixelSize: Metrics.textLabel
                                    font.weight: Metrics.weightBody
                                }
                            }
                        }
                    }

                    Item {
                        width: parent.width
                        visible: root._easingUserPresets.length === 0
                        height: visible ? emptyEasingText.implicitHeight + Metrics.space16 : 0

                        Rectangle {
                            width: parent.width
                            height: Metrics.lineWidth
                            color: Theme.line
                        }

                        Text {
                            id: emptyEasingText

                            objectName: "emptyEasingUserPresetsLabel"
                            y: Metrics.space8
                            width: parent.width
                            text: PlacementI18n.i18n("No custom easing presets yet. Use “Save as preset…” in the curve editor to create one.")
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textLabel
                            font.weight: Metrics.weightBody
                            font.italic: true
                        }
                    }
                }
            }

            // ════════════════ SPRING PRESETS ════════════════
            SettingSection {
                id: springPresetsSection

                readonly property string searchAnchor: "springPresets"
                property bool expanded: true

                objectName: "sectionSpringPresets"
                width: parent.width
                text: PlacementI18n.i18n("Spring presets")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, springPresetsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, springPresetsSection)

                trailing: IconButton {
                    id: springSectionToggle

                    objectName: "springPresetsToggleButton"
                    iconName: springPresetsSection.expanded ? "chevronDown" : "chevronRight"
                    text: springPresetsSection.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
                    onClicked: springPresetsSection.expanded = !springPresetsSection.expanded
                }

                SettingGroup {
                    width: parent.width
                    visible: springPresetsSection.expanded

                    // Built-in spring presets
                    Repeater {
                        model: CurvePresets.springPresets

                        delegate: Item {
                            id: builtInSpringRow

                            required property var modelData
                            required property int index

                            width: parent ? parent.width : 0
                            implicitHeight: Math.max(Metrics.rowHeight, builtInSpringThumb.implicitHeight + Metrics.space16)

                            Rectangle {
                                width: parent.width
                                height: Metrics.lineWidth
                                color: Theme.line
                                visible: builtInSpringRow.index > 0
                            }

                            CurveThumbnail {
                                id: builtInSpringThumb

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                timingMode: CurvePresets.timingModeSpring
                                curve: ""
                                omega: builtInSpringRow.modelData.omega
                                zeta: builtInSpringRow.modelData.zeta
                                Accessible.name: PlacementI18n.i18n("Spring preview for %1", builtInSpringRow.modelData.label)
                            }

                            PushButton {
                                id: builtInSpringApplyBtn

                                objectName: "useSpringPreset_" + builtInSpringRow.index
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                Accessible.name: PlacementI18n.i18n("Use %1 as default", builtInSpringRow.modelData.label)
                                text: PlacementI18n.i18n("Use as default")
                                onClicked: root.applyAsDefault("spring:" + builtInSpringRow.modelData.omega.toFixed(2) + "," + builtInSpringRow.modelData.zeta.toFixed(2), undefined)
                            }

                            Column {
                                anchors.left: builtInSpringThumb.right
                                anchors.leftMargin: Metrics.space12
                                anchors.right: builtInSpringApplyBtn.left
                                anchors.rightMargin: Metrics.space12
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Metrics.space2

                                Text {
                                    width: parent.width
                                    text: builtInSpringRow.modelData.label
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.text
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textBody
                                    font.weight: Metrics.weightStrong
                                }

                                Text {
                                    width: parent.width
                                    text: PlacementI18n.i18n("ω=%1 · ζ=%2", builtInSpringRow.modelData.omega.toFixed(1), builtInSpringRow.modelData.zeta.toFixed(2))
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.muted
                                    font.family: Metrics.fontMono
                                    font.pixelSize: Metrics.textLabel
                                    font.weight: Metrics.weightBody
                                }
                            }
                        }
                    }

                    // Divider before user spring presets
                    Rectangle {
                        width: parent.width
                        height: Metrics.lineWidth
                        color: Theme.line
                        visible: root._springUserPresets.length > 0
                    }

                    // User spring presets
                    Repeater {
                        model: root._springUserPresets

                        delegate: Item {
                            id: userSpringRow

                            required property var modelData
                            required property int index

                            readonly property var _spring: CurvePresets.parseSpring(modelData.curve)

                            objectName: "userSpringPresetRow_" + userSpringRow.index
                            width: parent ? parent.width : 0
                            implicitHeight: Math.max(Metrics.rowHeight, userSpringThumb.implicitHeight + Metrics.space16)

                            Rectangle {
                                width: parent.width
                                height: Metrics.lineWidth
                                color: Theme.line
                                visible: userSpringRow.index > 0
                            }

                            CurveThumbnail {
                                id: userSpringThumb

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                timingMode: CurvePresets.timingModeSpring
                                curve: ""
                                omega: userSpringRow._spring.omega
                                zeta: userSpringRow._spring.zeta
                                Accessible.name: PlacementI18n.i18n("Spring preview for %1", userSpringRow.modelData.name)
                            }

                            Row {
                                id: userSpringActions

                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Metrics.space8

                                PushButton {
                                    objectName: "useUserSpringPreset_" + userSpringRow.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    Accessible.name: PlacementI18n.i18n("Use %1 as default", userSpringRow.modelData.name)
                                    text: PlacementI18n.i18n("Use as default")
                                    onClicked: root.applyAsDefault(userSpringRow.modelData.curve, undefined)
                                }

                                TipIconButton {
                                    id: deleteUserSpringBtn

                                    objectName: "deleteUserSpringPreset_" + userSpringRow.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    iconName: "trash"
                                    text: PlacementI18n.i18n("Delete preset %1", userSpringRow.modelData.name)
                                    enabled: root._deletingPresetName !== userSpringRow.modelData.name
                                    onClicked: root._openDeleteConfirm(userSpringRow.modelData.name, deleteUserSpringBtn, springSectionToggle)
                                }
                            }

                            Column {
                                anchors.left: userSpringThumb.right
                                anchors.leftMargin: Metrics.space12
                                anchors.right: userSpringActions.left
                                anchors.rightMargin: Metrics.space12
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Metrics.space2

                                Text {
                                    width: parent.width
                                    text: PlacementI18n.i18nc("marks a user-created preset", "★ %1", userSpringRow.modelData.name)
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    Accessible.name: PlacementI18n.i18n("User preset %1", userSpringRow.modelData.name)
                                    color: Theme.text
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textBody
                                    font.weight: Metrics.weightStrong
                                }

                                Text {
                                    width: parent.width
                                    text: PlacementI18n.i18n("ω=%1 · ζ=%2", userSpringRow._spring.omega.toFixed(1), userSpringRow._spring.zeta.toFixed(2))
                                    textFormat: Text.PlainText
                                    elide: Text.ElideRight
                                    color: Theme.muted
                                    font.family: Metrics.fontMono
                                    font.pixelSize: Metrics.textLabel
                                    font.weight: Metrics.weightBody
                                }
                            }
                        }
                    }

                    Item {
                        width: parent.width
                        visible: root._springUserPresets.length === 0
                        height: visible ? emptySpringText.implicitHeight + Metrics.space16 : 0

                        Rectangle {
                            width: parent.width
                            height: Metrics.lineWidth
                            color: Theme.line
                        }

                        Text {
                            id: emptySpringText

                            objectName: "emptySpringUserPresetsLabel"
                            y: Metrics.space8
                            width: parent.width
                            text: PlacementI18n.i18n("No custom spring presets yet. Use “Save as preset…” in the curve editor to create one.")
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textLabel
                            font.weight: Metrics.weightBody
                            font.italic: true
                        }
                    }
                }
            }
        }
    }
}
