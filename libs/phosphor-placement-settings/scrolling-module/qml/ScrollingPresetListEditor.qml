// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style

// Editable list of percentage presets (column widths or window heights) built
// directly on Phosphor.Design Chips, IconButton, Style.SpinBox, and Style.Button.
Column {
    id: root

    required property QtObject controller
    required property string anchor
    required property string label
    property int maxEntries: 16

    property int _typedRevision: 0
    readonly property var _percents: {
        void (root.controller ? root.controller.revision : 0);
        return root.controller ? root.controller.presetPercents(root.anchor) : [];
    }
    readonly property bool _atCap: _percents.length >= root.maxEntries
    readonly property bool _inputValid: {
        void root._typedRevision;
        const input = addSpin.contentItem;
        if (!input || input.acceptableInput === undefined)
            return true;
        return Boolean(input.acceptableInput);
    }
    readonly property int _pendingPercent: {
        void root._typedRevision;
        const input = addSpin.contentItem;
        if (input && input.text !== undefined && input.acceptableInput) {
            const parsed = addSpin.valueFromText(String(input.text), addSpin.locale);
            if (!isNaN(parsed) && parsed >= addSpin.from && parsed <= addSpin.to)
                return Math.round(parsed);
        }
        return addSpin.value;
    }
    readonly property bool _wouldCollide: _percents.indexOf(root._pendingPercent) >= 0

    function _firstFreePercent(): int {
        for (let delta = 0; delta <= 50; delta += 5) {
            if (_percents.indexOf(50 + delta) < 0)
                return 50 + delta;
            if (delta > 0 && 50 - delta >= addSpin.from && _percents.indexOf(50 - delta) < 0)
                return 50 - delta;
        }
        return 50;
    }

    spacing: Metrics.space8

    Flow {
        id: chipsFlow

        width: parent.width
        spacing: Metrics.space6

        Repeater {
            model: root._percents

            Row {
                id: presetPill

                required property int index
                required property int modelData

                spacing: Metrics.space2

                Chip {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("%1%").arg(presetPill.modelData)
                }

                IconButton {
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "close"
                    enabled: root._percents.length > 1
                    text: qsTr("Remove %1% from %2").arg(presetPill.modelData).arg(root.label)
                    onClicked: {
                        if (root.controller)
                            root.controller.removePresetAt(root.anchor, presetPill.index);
                    }
                }
            }
        }
    }

    Row {
        spacing: Metrics.space8

        Style.SpinBox {
            id: addSpin

            objectName: "addPresetSpin_" + root.anchor
            anchors.verticalCenter: parent.verticalCenter
            from: 5
            to: 100
            stepSize: 5
            suffix: qsTr("%")
            Accessible.name: qsTr("New percentage for %1").arg(root.label)
            Component.onCompleted: value = root._firstFreePercent()

            Connections {
                target: addSpin.contentItem
                ignoreUnknownSignals: true

                function onTextChanged(): void {
                    ++root._typedRevision;
                }

                function onTextEdited(): void {
                    ++root._typedRevision;
                }
            }
        }

        Style.Button {
            objectName: "addPresetButton_" + root.anchor
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Add")
            enabled: !root._atCap && !root._wouldCollide && root._inputValid
            Accessible.name: qsTr("Add %1% to %2").arg(root._pendingPercent).arg(root.label)
            onClicked: {
                const pct = root._pendingPercent;
                addSpin.value = pct;
                if (root.controller && !root._atCap && !root._wouldCollide && root._inputValid)
                    root.controller.addPresetPercent(root.anchor, pct);
            }
        }
    }

    Text {
        width: parent.width
        visible: root._atCap || root._wouldCollide || root._percents.length === 1
        text: root._atCap ? qsTr("The list holds at most %1 presets.").arg(root.maxEntries) : root._wouldCollide ? qsTr("This percentage is already in the list.") : qsTr("Keep at least one preset.")
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.muted
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textCaption
        font.weight: Metrics.weightBody
    }
}
