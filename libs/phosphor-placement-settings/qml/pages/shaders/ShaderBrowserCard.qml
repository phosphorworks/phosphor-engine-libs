// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Compact shader card for a shader-browser grid.
 *
 * Renders one effect as a focusable card: name + badges row, two-line
 * description, and a footer showing parameter count and usage count.
 * Clicking or pressing Enter/Space emits `showDetails(effect)`.
 */
T.AbstractButton {
    id: root

    Keys.forwardTo: HeldKeys

    required property var effect
    required property var bridge
    property int usagesRev: 0
    property var usageChipTextFn: function (count) {
        return count === 1 ? PlacementI18n.i18nc("@info shader usage count", "1 use") : PlacementI18n.i18nc("@info shader usage count", "%1 uses", count);
    }
    /// Above 0 the chip shows usageChipTextFn(count); at 0 with usages
    /// present it shows the usage rows' own labels.
    property var usageCountFn: function (effectId, usages) {
        return usages.length;
    }
    /// Returns a short capability label for the card badge, or "" for universal.
    property var typeBadgeFn: function (e) {
        return "";
    }
    readonly property string _typeBadge: (root.effect && root.typeBadgeFn) ? String(root.typeBadgeFn(root.effect)) : ""
    readonly property int _paramCount: (root.effect && root.effect.parameters) ? root.effect.parameters.length : 0
    readonly property string _description: root.effect && typeof root.effect.description === "string" ? root.effect.description : ""
    readonly property bool _isUser: Boolean(root.effect && root.effect.isUserEffect)

    signal showDetails(var effect)

    objectName: root.effect && root.effect.id ? ("shaderBrowserCard_" + root.effect.id) : "shaderBrowserCard"
    width: 260
    implicitWidth: width
    implicitHeight: contentItem.implicitHeight
    padding: 0
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: root.effect ? String(root.effect.name || root.effect.id || "") : ""
    Accessible.description: root._description.length > 0 ? root._description : PlacementI18n.i18nc("@info:tooltip generic shader card", "Shader effect details")

    Keys.onReturnPressed: event => {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        event.accepted = true;
        root.clicked();
    }
    Keys.onEnterPressed: event => {
        if (event.isAutoRepeat) {
            event.accepted = true;
            return;
        }
        event.accepted = true;
        root.clicked();
    }

    onClicked: {
        if (root.effect)
            root.showDetails(root.effect);
    }

    background: Rectangle {
        radius: Metrics.radiusCard
        color: Theme.card
        border.width: Metrics.lineWidth
        border.color: root.hovered ? Theme.accent : Theme.line

        Behavior on border.color {
            Tint {}
        }

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: root.hovered ? Theme.hover : "transparent"

            Behavior on color {
                Tint {}
            }
        }

        FocusRing {
            target: root
            around: parent.radius
        }
    }

    contentItem: Item {
        implicitWidth: cardColumn.implicitWidth + 2 * Metrics.padCard
        implicitHeight: cardColumn.implicitHeight + 2 * Metrics.padCard

        Column {
            id: cardColumn

            x: Metrics.padCard
            y: Metrics.padCard
            width: Math.max(0, parent.width - 2 * Metrics.padCard)
            spacing: Metrics.space8

            Item {
                width: parent.width
                height: Math.max(titleText.implicitHeight, badgesRow.implicitHeight)

                Text {
                    id: titleText

                    anchors.left: parent.left
                    anchors.right: badgesRow.visible ? badgesRow.left : parent.right
                    anchors.rightMargin: badgesRow.visible ? Metrics.space8 : 0
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.effect ? String(root.effect.name || root.effect.id || "") : ""
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textBody
                    font.weight: Metrics.weightStrong
                }

                Row {
                    id: badgesRow

                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Metrics.space6
                    visible: typeBadgeChip.visible || userBadgeChip.visible

                    Chip {
                        id: typeBadgeChip

                        objectName: "typeBadgeChip"
                        visible: root._typeBadge.length > 0
                        text: root._typeBadge
                        tone: "accent"
                    }

                    Chip {
                        id: userBadgeChip

                        objectName: "userBadgeChip"
                        visible: root._isUser
                        text: PlacementI18n.i18nc("@info shader source badge", "User")
                        tone: "accent"
                    }
                }
            }

            Text {
                width: parent.width
                height: visible ? Metrics.lineLabel * 2 : 0
                visible: root._description.length > 0
                text: root._description
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
                lineHeight: Metrics.lineLabel
                lineHeightMode: Text.FixedHeight
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                verticalAlignment: Text.AlignTop
            }

            Item {
                width: parent.width
                height: Math.max(paramCountText.implicitHeight, usageLabel.visible ? usageLabel.implicitHeight : 0)

                Text {
                    id: paramCountText

                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    text: root._paramCount === 1 ? PlacementI18n.i18n("1 parameter") : PlacementI18n.i18n("%1 parameters", root._paramCount)
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textCaption
                    font.weight: Metrics.weightBody
                }

                Text {
                    id: usageLabel

                    readonly property var _usages: {
                        void root.usagesRev;
                        const id = root.effect ? root.effect.id : "";
                        if (!id || id.length === 0 || !root.bridge)
                            return [];
                        return root.bridge.shaderEffectUsages(id) || [];
                    }
                    readonly property int _count: _usages.length > 0 ? root.usageCountFn(root.effect.id, _usages) : 0
                    readonly property string _usageLabels: {
                        const names = [];
                        for (let i = 0; i < _usages.length; ++i)
                            names.push(_usages[i].label || _usages[i].path);
                        return names.join(", ");
                    }

                    objectName: "usageLabel"
                    anchors.right: parent.right
                    anchors.left: paramCountText.right
                    anchors.leftMargin: Metrics.space8
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignRight
                    visible: _usages.length > 0
                    text: _count > 0 ? root.usageChipTextFn(_count) : _usageLabels
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textCaption
                    font.weight: Metrics.weightBody

                    HoverHandler {
                        id: chipHover
                    }

                    Style.ToolTip {
                        visible: chipHover.hovered && usageLabel._usages.length > 0
                        text: usageLabel._usageLabels
                        delay: 500
                    }
                }
            }
        }
    }
}
