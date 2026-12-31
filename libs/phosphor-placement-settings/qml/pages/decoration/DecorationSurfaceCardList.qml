// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Scrollable container that renders a list of DecorationSurfaceCards with
// viewport-gated lazy construction and symmetric SettingsFlickable centering.
SettingsFlickable {
    id: page

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    /// Ordered list of { surfacePath, cardLabel, alwaysEnabled, isParentNode }.
    property var surfaceModel: []
    /// Optional orientation banner rendered above the cards. Empty = none.
    property string headerText: ""

    // The visible name of each surface, for the cards that inherit from it.
    readonly property var _labels: surfaceModel.reduce((labels, entry) => {
        labels[entry.surfacePath] = entry.cardLabel;
        return labels;
    }, {})
    readonly property real buildBuffer: Metrics.lineBody * 20
    readonly property real placeholderHeight: Metrics.lineBody * 7

    contentWidth: width
    naturalContentHeight: col.implicitHeight + 2 * Metrics.pageMargin

    Column {
        id: col

        x: page.centeredContentX
        y: Metrics.space8
        width: page.centeredContentWidth
        spacing: Metrics.gapSection

        InlineMessage {
            objectName: "pageHeaderBanner"
            width: parent.width
            kind: "info"
            visible: page.headerText.length > 0
            text: page.headerText
        }

        Repeater {
            model: page.surfaceModel

            Loader {
                id: cardLoader

                required property var modelData

                property bool _everInView: false

                function _checkInView(): void {
                    if (cardLoader._everInView)
                        return;
                    const top = cardLoader.y;
                    if ((top + page.placeholderHeight) >= (page.contentY - page.buildBuffer) && top <= (page.contentY + page.height + page.buildBuffer))
                        cardLoader._everInView = true;
                }

                width: parent.width
                height: cardLoader.active && cardLoader.item ? cardLoader.item.implicitHeight : page.placeholderHeight
                active: _everInView
                asynchronous: true
                onYChanged: cardLoader._checkInView()
                Component.onCompleted: Qt.callLater(() => {
                    if (!cardLoader)
                        return;
                    cardLoader._checkInView();
                })

                Connections {
                    target: page

                    function onContentYChanged() {
                        cardLoader._checkInView();
                    }
                    function onHeightChanged() {
                        cardLoader._checkInView();
                    }
                }

                sourceComponent: DecorationSurfaceCard {
                    width: cardLoader.width
                    surfacePath: cardLoader.modelData.surfacePath
                    cardLabel: cardLoader.modelData.cardLabel
                    surfaceLabels: page._labels
                    alwaysEnabled: cardLoader.modelData.alwaysEnabled === true
                    isParentNode: cardLoader.modelData.isParentNode === true
                    bridge: page.controller.parts.shaders
                    presets: page.controller.parts.presets
                    pointerPresets: page.controller.parts.pointerPresets
                }
            }
        }
    }
}
