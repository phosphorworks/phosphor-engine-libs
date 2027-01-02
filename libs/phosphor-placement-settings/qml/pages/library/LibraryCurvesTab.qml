// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings
import "../../js/FocusReason.js" as FocusReason
import "../../js/EasingCurve.js" as EasingCurve
import "../../js/SpringPhysics.js" as SpringPhysics

// The curves that an animation can have: those of the app and those of the user.
Column {
    id: root

    /// The AnimationsPageController.
    required property QtObject animations
    property var userCurves: root.animations.userPresets()
    readonly property alias springs: springSection

    /// Before the list changes: the page keeps its scroll position.
    signal aboutToRebuild

    function _isSpring(curve: string): bool {
        return curve.startsWith("spring:");
    }

    function _valueText(curve: string): string {
        const numbers = curve.slice(curve.indexOf(":") + 1).split(",").map(part => part.trim()).join(", ");
        if (root._isSpring(curve))
            return PlacementI18n.i18nc("@info %1 is the numbers of the curve", "Spring, %1", numbers);
        if (curve.startsWith("elastic"))
            return PlacementI18n.i18nc("@info %1 is the numbers of the curve", "Elastic, %1", numbers);
        if (curve.startsWith("bounce"))
            return PlacementI18n.i18nc("@info %1 is the numbers of the curve", "Bounce, %1", numbers);
        return numbers;
    }

    spacing: Metrics.gapSection

    Connections {
        target: root.animations

        function onUserPresetsChanged() {
            // A change of the list makes all rows again. The button of the same row keeps the focus. After
            // the last curve, the control before the list gets it.
            let index = userRows.count - 1;
            while (index >= 0 && !(userRows.itemAt(index) as UserCurve)?.deleteButton.activeFocus)
                --index;
            const button = index >= 0 ? (userRows.itemAt(index) as UserCurve).deleteButton : null;
            const reason = FocusReason.handOn(button);
            const before = index === 0 ? button.nextItemInFocusChain(false) : null;
            root.aboutToRebuild();
            root.userCurves = root.animations.userPresets();
            if (!button)
                return;
            const row = userRows.itemAt(Math.min(index, userRows.count - 1)) as UserCurve;
            (row ? row.deleteButton : before)?.forceActiveFocus(reason);
        }
    }

    SettingSection {
        width: parent.width
        text: PlacementI18n.i18nc("@title:group the curves of the app", "Included")

        SettingGroup {
            width: parent.width

            Repeater {
                model: [
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Linear"),
                        "key": "linear"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Sine"),
                        "key": "sine"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Quad"),
                        "key": "quad"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Cubic"),
                        "key": "cubic"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Quart"),
                        "key": "quart"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Quint"),
                        "key": "quint"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Expo"),
                        "key": "expo"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Circular"),
                        "key": "circ"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Back"),
                        "key": "back"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Elastic"),
                        "key": "elastic"
                    },
                    {
                        "text": PlacementI18n.i18nc("@item easing curve", "Bounce"),
                        "key": "bounce"
                    }
                ]

                CurveFamily {}
            }
        }
    }

    SettingSection {
        id: springSection

        width: parent.width
        text: PlacementI18n.i18nc("@title:group the spring curves of the app", "Springs")

        SettingGroup {
            width: parent.width

            Repeater {
                model: CurvePresets.springPresets

                SettingRow {
                    id: spring

                    required property var modelData

                    text: modelData.label

                    CurvePicture {
                        curve: "spring:" + spring.modelData.omega + "," + spring.modelData.zeta
                        Accessible.name: spring.text
                    }
                }
            }
        }
    }

    SettingSection {
        objectName: "libraryUserCurves"
        width: parent.width
        visible: root.userCurves.length > 0
        text: PlacementI18n.i18nc("@title:group the curves of the user", "Mine")

        SettingGroup {
            width: parent.width

            Repeater {
                id: userRows

                model: root.userCurves

                UserCurve {}
            }
        }
    }

    LibraryQuestion {
        id: deleteQuestion

        property string name

        objectName: "libraryDeleteCurve"
        host: root
        title: PlacementI18n.i18n("Delete curve?")
        text: PlacementI18n.i18n("“%1” will be permanently removed.", deleteQuestion.name)
        acceptText: PlacementI18n.i18n("Delete")
        defaultAnswer: "reject"
        onConfirmed: root.animations.removeUserPreset(deleteQuestion.name)
    }

    component CurvePicture: CurveEditor {
        id: picture

        required property string curve

        readonly property var _spring: root._isSpring(picture.curve) ? CurvePresets.parseSpring(picture.curve) : null
        readonly property real _seconds: picture._spring ? SpringPhysics.estimateSettleTime(picture._spring.omega * picture._spring.omega, picture._spring.zeta) : 0

        width: 60
        height: 32
        plain: true
        Accessible.role: Accessible.Graphic
        low: -0.3
        high: 1.4
        samples: picture._spring ? time => SpringPhysics.evaluate(time * picture._seconds, picture._spring.omega * picture._spring.omega, picture._spring.zeta) : time => EasingCurve.evaluate(time, picture.curve)
    }

    // A family has a curve for the start, for the end and for the two.
    component CurveFamily: SettingRow {
        id: family

        required property var modelData
        readonly property var _curves: CurvePresets.easingCurves[family.modelData.key]

        text: modelData.text

        Row {
            spacing: Metrics.space20

            Repeater {
                model: family.modelData.key === "linear" ? [["", family._curves["in"]]] : [[PlacementI18n.i18nc("@label the slow part of a curve is at the start", "In"), family._curves["in"]], [PlacementI18n.i18nc("@label the slow part of a curve is at the end", "Out"), family._curves["out"]], [PlacementI18n.i18nc("@label a curve is slow at the start and at the end", "In and out"), family._curves["in-out"]]]

                Row {
                    id: kind

                    required property var modelData

                    spacing: Metrics.space8

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: text !== ""
                        text: kind.modelData[0]
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightBody
                    }

                    CurvePicture {
                        curve: kind.modelData[1]
                        Accessible.name: kind.modelData[0] !== "" ? family.text + ", " + kind.modelData[0] : family.text
                    }
                }
            }
        }
    }

    component UserCurve: SettingRow {
        id: userCurve

        required property var modelData
        readonly property alias deleteButton: remove
        readonly property string _curve: String(modelData.curve || "")

        objectName: "libraryUserCurve_" + userCurve.text
        text: String(modelData.name || "")

        Row {
            spacing: Metrics.space12

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root._valueText(userCurve._curve)
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontMono
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            CurvePicture {
                anchors.verticalCenter: parent.verticalCenter
                curve: userCurve._curve
                Accessible.name: userCurve.text
            }

            TipIconButton {
                id: remove

                anchors.verticalCenter: parent.verticalCenter
                iconName: "close"
                text: PlacementI18n.i18nc("@action:button %1 is the name of a curve or a set", "Delete %1", userCurve.text)
                onClicked: {
                    deleteQuestion.name = userCurve.text;
                    deleteQuestion.ask(remove);
                }
            }
        }
    }
}
