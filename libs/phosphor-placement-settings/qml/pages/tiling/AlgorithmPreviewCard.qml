// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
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

    // LayoutComboBox reads its layouts and defaults from this object, and it listens to `layoutsChanged`.
    readonly property QtObject _pickerSource: QtObject {
        readonly property var layouts: card.catalog ? card.catalog.layouts : []
        readonly property bool autoAssignAllLayouts: false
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

    // Algorithm picker, with a preview of each algorithm in its list
    LayoutComboBox {
        id: algorithmCombo

        objectName: "algorithmCombo"
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.max(0, Math.min(parent.width, 280))
        appSettings: card._pickerSource
        showPreview: true
        layoutFilter: 1
        showNoneOption: false
        resolvedDefaultId: ""
        currentLayoutId: "autotile:" + card.currentAlgorithmId
        Accessible.name: PlacementI18n.i18n("Tiling algorithm")
        displayText: card.currentAlgorithmId === card.noAlgorithmToken ? PlacementI18n.i18nc("no tiling algorithm is set", "None") : (currentIndex >= 0 ? currentText : "")
        onActivated: idx => {
            const entry = model[idx];
            card.algorithmActivated(entry ? String(entry.value || "").replace(/^autotile:/, "") : "");
        }
    }
}
