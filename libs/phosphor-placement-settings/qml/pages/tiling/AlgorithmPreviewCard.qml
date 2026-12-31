// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Framed live algorithm preview, optional caption, algorithm description, and
// algorithm picker shared by TilingAlgorithmPage and TilingSimplePage.
Column {
    id: card

    required property QtObject algorithms
    required property QtObject catalog
    required property string algorithmId
    property string description: ""
    required property string currentAlgorithmId
    readonly property string noAlgorithmToken: "none"
    property int windowCount: 4
    property real splitRatio: 0.6
    property int masterCount: 1
    property bool supportsMasterCount: false
    property var customParams: ({})
    property string zoneNumberDisplay: "all"
    property string captionText: ""
    property int previewWidth: 288
    property int previewHeight: 160
    property string searchAnchor: ""
    property Item scroller: null

    readonly property var _algorithmOptions: {
        const raw = card.catalog && card.catalog.layouts ? card.catalog.layouts : [];
        const items = [];
        for (let i = 0; i < raw.length; ++i) {
            const layout = raw[i];
            if (!layout)
                continue;
            const cat = card._layoutCategory(layout);
            if (cat !== 1)
                continue;
            const rawId = String(layout.id || "");
            const bareId = rawId.startsWith("autotile:") ? rawId.substring(9) : rawId;
            if (bareId === "")
                continue;
            items.push({
                "id": bareId,
                "text": String(layout.displayName || layout.name || bareId)
            });
        }
        items.sort(function (a, b) {
            return a.text.localeCompare(b.text, undefined, {
                "sensitivity": "base"
            });
        });
        return items;
    }

    signal algorithmActivated(string algorithmId)

    width: parent ? parent.width : 0
    spacing: Metrics.space10

    Component.onCompleted: {
        if (card.scroller && card.searchAnchor.length > 0)
            card.scroller.registerSearchAnchor(card.searchAnchor, card);
    }
    Component.onDestruction: {
        if (card.scroller && card.searchAnchor.length > 0)
            card.scroller.unregisterSearchAnchor(card.searchAnchor, card);
    }

    function _layoutCategory(layout: var): int {
        if (!layout)
            return -1;
        if (layout.isScrollingTemplate === true)
            return 2;
        if (layout.category !== undefined)
            return Number(layout.category);
        if (layout.isAutotile === true)
            return 1;
        if (layout.isAutotile === false)
            return 0;
        const id = String(layout.id || "");
        return id.startsWith("autotile:") ? 1 : 0;
    }

    function _optionIndexForId(algoId: string): int {
        if (!algoId || algoId === "" || algoId === card.noAlgorithmToken)
            return -1;
        const bare = algoId.startsWith("autotile:") ? algoId.substring(9) : algoId;
        for (let i = 0; i < card._algorithmOptions.length; ++i) {
            if (card._algorithmOptions[i].id === bare)
                return i;
        }
        return -1;
    }

    // Framed live preview
    Rectangle {
        id: previewWell

        objectName: "algorithmPreviewWell"
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.max(0, Math.min(parent.width, card.previewWidth))
        height: card.previewHeight
        radius: Metrics.radiusInner
        color: Theme.desktop
        border.width: Metrics.lineWidth
        border.color: Theme.line

        AlgorithmPreview {
            id: preview

            objectName: "algorithmPreview"
            anchors.fill: parent
            anchors.margins: Metrics.space6
            appSettings: card.algorithms
            algorithmId: card.algorithmId
            windowCount: card.windowCount
            splitRatio: card.splitRatio
            masterCount: card.supportsMasterCount ? card.masterCount : 0
            customParams: card.customParams
            zoneNumberDisplay: card.zoneNumberDisplay
        }
    }

    // Optional caption under the preview frame
    Text {
        objectName: "algorithmPreviewCaption"
        anchors.horizontalCenter: parent.horizontalCenter
        visible: card.captionText !== ""
        text: card.captionText
        textFormat: Text.PlainText
        color: Theme.muted
        font.family: Metrics.fontMono
        font.pixelSize: Metrics.textCaption
        font.weight: Metrics.weightBody
    }

    // Algorithm description from script metadata
    Text {
        objectName: "algorithmDescriptionLabel"
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.max(0, Math.min(parent.width, Math.max(card.previewWidth, 360)))
        visible: card.description !== ""
        text: card.description
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        color: Theme.muted
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textLabel
        font.weight: Metrics.weightBody
    }

    // Algorithm picker
    Style.ComboBox {
        id: algorithmCombo

        objectName: "algorithmCombo"
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.max(0, Math.min(parent.width, 280))
        model: card._algorithmOptions.map(o => o.text)
        Accessible.name: PlacementI18n.i18n("Tiling algorithm")
        displayText: card.currentAlgorithmId === card.noAlgorithmToken ? PlacementI18n.i18nc("no tiling algorithm is set", "None") : (currentIndex >= 0 ? currentText : "")
        onModelChanged: {
            if (!popup.visible && count > 0)
                currentIndex = card._optionIndexForId(card.currentAlgorithmId);
        }
        onActivated: idx => {
            const entry = idx >= 0 && idx < card._algorithmOptions.length ? card._algorithmOptions[idx] : null;
            card.algorithmActivated(entry ? String(entry.id || "") : "");
        }

        Binding {
            target: algorithmCombo
            property: "currentIndex"
            value: card._optionIndexForId(card.currentAlgorithmId)
            when: !algorithmCombo.popup.visible
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: algorithmCombo.popup
            property: "width"
            value: Math.max(algorithmCombo.width, 300)
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: algorithmCombo.popup
            property: "x"
            value: Math.round((algorithmCombo.width - algorithmCombo.popup.width) / 2)
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: algorithmCombo.popup
            property: "leftMargin"
            value: Metrics.space8
            restoreMode: Binding.RestoreNone
        }

        Binding {
            target: algorithmCombo.popup
            property: "rightMargin"
            value: Metrics.space8
            restoreMode: Binding.RestoreNone
        }
    }
}
