// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/PresetList.js" as PresetList
import org.phosphor.placementsettings

// Editor for one scrolling preset list (column widths or window heights): a
// uniform 4-column card grid where each preset draws its share as a highlight
// band inside a 16:9 screen-shaped thumbnail well, with a per-card remove
// button and an add row beneath the grid.
Column {
    id: editor

    required property string presets
    required property var commit
    required property string cardName
    required property string removeName
    required property string addValueName
    required property string addName
    property bool vertical: false
    required property int maxEntries

    property int _typedRevision: 0

    readonly property var _values: PresetList.values(editor.presets)
    readonly property var _shownPercents: {
        const out = [];
        for (let i = 0; i < editor._values.length; ++i)
            out.push(PresetList.percent(editor._values[i]));
        return out;
    }
    readonly property bool _atCap: editor._values.length >= editor.maxEntries
    readonly property bool _inputValid: {
        void editor._typedRevision;
        const input = addSpin.contentItem;
        if (!input || input.text === undefined)
            return true;
        return editor._isValidPercentInput(String(input.text), addSpin.locale);
    }
    readonly property int _pendingPercent: {
        void editor._typedRevision;
        const input = addSpin.contentItem;
        if (input && input.text !== undefined) {
            const parsed = editor._tryParsePercent(String(input.text), addSpin.locale);
            if (!isNaN(parsed))
                return parsed;
        }
        return addSpin.value;
    }
    readonly property bool _wouldCollide: editor._inputValid && editor._shownPercents.indexOf(editor._pendingPercent) >= 0

    spacing: Metrics.space8

    function _commitList(list: var): void {
        editor.commit(list.join(","));
    }

    function _tryParsePercent(text: string, locale: var): real {
        const trimmed = text.trim();
        if (trimmed === "")
            return NaN;
        const cleaned = trimmed.endsWith("%") ? trimmed.slice(0, trimmed.length - 1).trim() : trimmed;
        if (cleaned === "")
            return NaN;
        try {
            const parsed = Number.fromLocaleString(locale, cleaned);
            if (isFinite(parsed)) {
                const rounded = Math.round(parsed);
                if (rounded >= addSpin.from && rounded <= addSpin.to)
                    return rounded;
                return NaN;
            }
        } catch (e) {}
        return NaN;
    }

    function _isValidPercentInput(text: string, locale: var): bool {
        return !isNaN(editor._tryParsePercent(text, locale));
    }

    function _parsePercentSpin(text: string, locale: var, fallback: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        const cleaned = trimmed.endsWith("%") ? trimmed.slice(0, trimmed.length - 1).trim() : trimmed;
        if (cleaned === "")
            return fallback;
        try {
            const parsed = Number.fromLocaleString(locale, cleaned);
            if (isFinite(parsed))
                return Math.max(addSpin.from, Math.min(addSpin.to, Math.round(parsed)));
        } catch (e) {}
        return fallback;
    }

    function _firstFreePercent(): int {
        for (let delta = 0; delta <= 50; delta += 5) {
            if (editor._shownPercents.indexOf(50 + delta) < 0)
                return 50 + delta;
            if (delta > 0 && 50 - delta >= addSpin.from && editor._shownPercents.indexOf(50 - delta) < 0)
                return 50 - delta;
        }
        return 50;
    }

    InlineMessage {
        objectName: "presetStatusMessage"
        width: parent.width
        kind: "info"
        visible: editor._atCap || editor._wouldCollide || editor._values.length === 1
        text: {
            if (editor._atCap)
                return PlacementI18n.i18n("This list is full at %1 presets. Remove one to add another.", editor.maxEntries);
            if (editor._wouldCollide)
                return PlacementI18n.i18n("There is already a preset at this percentage.");
            return PlacementI18n.i18n("A list needs at least one preset, so this one cannot be removed.");
        }
    }

    Grid {
        id: presetGrid

        readonly property int colCount: 4
        readonly property real cellWidth: Math.max(0, (width - columnSpacing * (colCount - 1)) / colCount)

        width: parent.width
        columns: colCount
        columnSpacing: Metrics.space8
        rowSpacing: Metrics.space8

        Repeater {
            id: presetRepeater

            model: editor._values

            delegate: Rectangle {
                id: presetCard

                required property string modelData
                required property int index
                readonly property Item removeControl: removeButton

                readonly property real fraction: PresetList.fraction(presetCard.modelData)
                readonly property int percent: PresetList.percent(presetCard.modelData)

                objectName: "presetCard_" + presetCard.index
                width: presetGrid.cellWidth
                height: Math.max(thumbnail.height, removeButton.implicitHeight) + 2 * Metrics.space8
                radius: Metrics.radiusInner
                color: Theme.field
                border.width: Metrics.lineWidth
                border.color: Theme.line

                Accessible.role: Accessible.ListItem
                Accessible.name: editor.cardName.arg(presetCard.percent)

                Rectangle {
                    id: thumbnail

                    readonly property real innerPad: Metrics.space4

                    anchors.left: parent.left
                    anchors.leftMargin: Metrics.space8
                    anchors.verticalCenter: parent.verticalCenter
                    height: 28
                    width: Math.round(height * 16 / 9)
                    radius: Metrics.radiusInner - 2
                    color: Theme.desktop
                    border.width: Metrics.lineWidth
                    border.color: Theme.line

                    Rectangle {
                        anchors.centerIn: parent
                        width: editor.vertical ? parent.width - thumbnail.innerPad * 2 : Math.max(2, (parent.width - thumbnail.innerPad * 2) * presetCard.fraction)
                        height: editor.vertical ? Math.max(2, (parent.height - thumbnail.innerPad * 2) * presetCard.fraction) : parent.height - thumbnail.innerPad * 2
                        radius: 2
                        color: Theme.tint(Theme.accent, 0.25)
                        border.width: Metrics.lineWidth
                        border.color: Theme.accent
                    }
                }

                Text {
                    anchors.left: thumbnail.right
                    anchors.leftMargin: Metrics.space6
                    anchors.right: removeButton.left
                    anchors.rightMargin: Metrics.space2
                    anchors.verticalCenter: parent.verticalCenter
                    text: PlacementI18n.i18nc("a preset size as a percentage of the work area", "%1%", presetCard.percent)
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    font.family: Metrics.fontMono
                    font.pixelSize: Metrics.textBody
                    font.weight: Metrics.weightStrong
                }

                TipIconButton {
                    id: removeButton

                    objectName: "removePresetButton_" + presetCard.index
                    anchors.right: parent.right
                    anchors.rightMargin: Metrics.space4
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "close"
                    enabled: editor._values.length > 1
                    text: editor.removeName.arg(presetCard.percent)
                    onClicked: {
                        const removedIdx = presetCard.index;
                        const next = editor._values.slice();
                        next.splice(removedIdx, 1);
                        editor._commitList(next);
                        Qt.callLater(() => {
                            if (!editor || !editor.visible)
                                return;
                            if (presetRepeater.count > 1) {
                                const targetIdx = Math.min(removedIdx, presetRepeater.count - 1);
                                const card = presetRepeater.itemAt(targetIdx);
                                const btn = card ? card.removeControl : null;
                                if (btn && btn.visible && btn.enabled) {
                                    btn.forceActiveFocus(Qt.OtherFocusReason);
                                    return;
                                }
                            }
                            if (addSpin.visible && addSpin.enabled)
                                addSpin.forceActiveFocus(Qt.OtherFocusReason);
                        });
                    }
                }
            }
        }
    }

    Row {
        spacing: Metrics.space8

        Text {
            anchors.verticalCenter: parent.verticalCenter
            text: PlacementI18n.i18n("Add preset:")
            textFormat: Text.PlainText
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textBody
            font.weight: Metrics.weightBody
        }

        Style.SpinBox {
            id: addSpin

            objectName: "addPresetSpin"
            anchors.verticalCenter: parent.verticalCenter
            width: 136
            from: 1
            to: 100
            stepSize: 5
            editable: true
            // Keep the percent sign inside displayText rather than as a
            // separate suffix label so the sign sits flush with the digits.
            suffix: ""
            validator: null
            textFromValue: (value, locale) => PlacementI18n.i18nc("a preset size as a percentage of the work area", "%1%", value)
            valueFromText: (text, locale) => editor._parsePercentSpin(text, locale, addSpin.value)
            Accessible.name: editor.addValueName
            Component.onCompleted: addSpin.value = editor._firstFreePercent()

            Connections {
                target: addSpin.contentItem
                ignoreUnknownSignals: true

                function onTextChanged(): void {
                    ++editor._typedRevision;
                }

                function onTextEdited(): void {
                    ++editor._typedRevision;
                }
            }
        }

        Style.Button {
            id: addButton

            objectName: "addPresetButton"
            anchors.verticalCenter: parent.verticalCenter
            text: PlacementI18n.i18n("Add")
            icon.name: "plus"
            enabled: !editor._atCap && !editor._wouldCollide && editor._inputValid
            Accessible.name: editor.addName
            onClicked: {
                const pct = editor._pendingPercent;
                addSpin.value = pct;
                if (editor._atCap || editor._wouldCollide || !editor._inputValid)
                    return;
                const next = editor._values.slice();
                next.push((pct / 100).toFixed(3));
                editor._commitList(next);
                if (addSpin.visible && addSpin.enabled)
                    addSpin.forceActiveFocus(Qt.OtherFocusReason);
            }
        }
    }
}
