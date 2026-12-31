// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Live preview pane for a decoration (surface) pack, hosting PackPreview inside
// a framed slot with the Focused toggle and backdrop/audio notices.
Item {
    id: root

    /// DecorationPreviewController, handed down by the host.
    required property QtObject previewController
    /// The browsed pack's id.
    required property string packId
    /// Live (transient) friendly parameter map from the host's editor.
    property var liveParams: ({})
    /// Gated by the host: false while the pane is hidden.
    property bool active: false
    /// Dropped-focus freeze: keeps the composed frame and stops ticking.
    property bool animating: true

    readonly property int _rev: previewController ? previewController.previewRevision : 0

    readonly property var _info: {
        void root._rev;
        return (previewController && packId.length > 0) ? (previewController.packInfo(packId) || ({})) : ({});
    }
    readonly property bool _isAudioPack: _info.audio === true
    readonly property bool _needsBackdrop: _info.needsBackdrop === true

    Item {
        id: paneBody

        anchors.fill: parent
        anchors.margins: Metrics.space6

        Rectangle {
            id: previewFrame

            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: bottomControls.top
            anchors.bottomMargin: Metrics.space6
            radius: Metrics.radiusInner
            color: Theme.field
            border.width: Metrics.lineWidth
            border.color: Theme.line
            clip: true

            PackPreview {
                id: stage

                anchors.fill: parent
                anchors.margins: 1
                previewKind: "decoration"
                previewController: root.previewController
                packId: root.packId
                params: root.liveParams
                active: root.active
                animating: root.animating
                focused: focusToggle.checked
                cardTitle: PlacementI18n.i18nc("@title sample window in a shader preview", "Sample Window")
                showPlaceholder: false
            }

            PlacementPreviewPlaceholder {
                anchors.fill: parent
                anchors.margins: 1
                visible: !stage.showable || stage.hasError
                text: stage.hasError ? PlacementI18n.i18nc("@info:placeholder shader preview", "This pack's shader did not compile.") : PlacementI18n.i18nc("@info:placeholder shader preview", "Preview unavailable")
                backgroundColor: Theme.field
                radius: Metrics.radiusInner
            }
        }

        Column {
            id: bottomControls

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            spacing: Metrics.space6

            Row {
                width: parent.width
                spacing: Metrics.space16

                Style.CheckBox {
                    id: focusToggle

                    objectName: "decorationPreviewFocusToggle"
                    checked: true
                    text: PlacementI18n.i18nc("@option:check decoration preview", "Focused")
                }
            }

            InlineMessage {
                width: parent.width
                visible: root._needsBackdrop
                kind: "info"
                text: PlacementI18n.i18nc("@info decoration preview limitation", "This pack samples whatever sits behind the window. The preview stands your wallpaper in for the real windows.")
            }

            InlineMessage {
                width: parent.width
                visible: root._isAudioPack && root.previewController !== null && !root.previewController.audioVisualizerEnabled
                kind: "info"
                text: PlacementI18n.i18nc("@info shader preview limitation", "This pack reacts to audio. Turn on Audio spectrum in General settings to see it move.")
            }
        }
    }
}
