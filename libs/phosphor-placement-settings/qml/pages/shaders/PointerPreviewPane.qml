// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Live preview pane for a pointer (cursor-decoration) pack, hosting PackPreview
// inside a framed slot with Pause and Show cursor toggles plus pack notices.
Item {
    id: root

    /// PointerPreviewController, handed down by the host.
    required property QtObject previewController
    /// The browsed pack's id.
    required property string packId
    /// Live (transient) friendly parameter map from the host's editor.
    property var liveParams: ({})
    /// Gated by the host: false while the pane is hidden.
    property bool active: false
    /// Dropped-focus freeze: the clock stops, the preview holds its frame.
    property bool animating: true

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
                previewKind: "pointer"
                previewController: root.previewController
                packId: root.packId
                params: root.liveParams
                active: root.active
                animating: root.animating && !pauseToggle.checked
                showCursor: cursorToggle.checked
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
                    id: pauseToggle

                    objectName: "pointerPreviewPauseToggle"
                    text: PlacementI18n.i18nc("@option:check pointer preview", "Pause")
                }

                Style.CheckBox {
                    id: cursorToggle

                    objectName: "pointerPreviewCursorToggle"
                    checked: true
                    text: PlacementI18n.i18nc("@option:check pointer preview", "Show cursor")
                }
            }

            PointerPackNotices {
                width: parent.width
                previewController: root.previewController
                packId: root.packId
            }
        }
    }
}
