// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.surface as PhosphorSurface
import org.phosphor.placementsettings

// The stand-in card run through the production SurfaceDecoration chain host.
// Composes at a fixed canvas size and scales reduce-only into the host slot.
Item {
    id: root

    clip: true

    /// DecorationPreviewController, handed down by the host.
    required property QtObject previewController
    /// The pack to render.
    required property string packId
    /// Friendly parameter map. Empty means the pack's declared defaults.
    property var params: ({})
    /// Drives uSurfaceFocused, and nothing else.
    property bool focused: true
    /// Master gate. False composes no chain and instantiates no shader item.
    property bool active: false
    /// Freeze animated packs without tearing the chain down.
    property bool animationsPaused: false
    /// Caption on the stand-in card, supplied translated by the host.
    property string cardTitle: ""

    readonly property bool ready: decoration.chainReady && _groundReady
    readonly property bool hasError: decoration.chainHasError
    readonly property bool showable: ready && _packSettled

    property bool _packSettled: true
    onPackIdChanged: {
        _packSettled = false;
        Qt.callLater(function () {
            if (!root)
                return;
            if (root.ready)
                root._packSettled = true;
        });
    }
    onReadyChanged: {
        if (ready)
            _packSettled = true;
    }

    readonly property bool _groundReady: root._wallpaper.length === 0 || groundImage.status === Image.Ready || groundImage.status === Image.Error
    readonly property color groundColor: "transparent"
    property var audioSpectrum: []

    readonly property int _rev: previewController ? previewController.previewRevision : 0

    readonly property var _chain: {
        void root._rev;
        return (active && previewController && packId.length > 0) ? (previewController.previewChain(packId, params) || []) : [];
    }
    readonly property real _outerPad: {
        void root._rev;
        const requested = (previewController && packId.length > 0) ? previewController.previewOuterPadding(packId, params) : 0;
        return isFinite(requested) ? Math.max(0, requested) : 0;
    }

    readonly property real _cardAspect: 22 / 14
    readonly property size _canvasSize: Qt.size(420, 236)

    readonly property real _canvasScale: {
        const w = root.width;
        const h = root.height;
        if (!isFinite(w) || !isFinite(h) || w <= 0 || h <= 0)
            return 1.0;
        return Math.min(1.0, w / root._canvasSize.width, h / root._canvasSize.height);
    }

    readonly property size _cardSize: {
        const minW = Metrics.lineBody * 5;
        const minH = minW / _cardAspect;
        const availW = Math.max(minW, root._canvasSize.width - root._outerPad * 2);
        const availH = Math.max(minH, root._canvasSize.height - root._outerPad * 2);
        return (availW / availH > _cardAspect) ? Qt.size(availH * _cardAspect, availH) : Qt.size(availW, availW / _cardAspect);
    }

    readonly property string _wallpaper: {
        void root._rev;
        return (active && previewController) ? (previewController.wallpaperPath() || "") : "";
    }

    readonly property bool _needsBackdrop: {
        void root._rev;
        return (previewController && packId.length > 0) ? (previewController.packInfo(packId) || ({})).needsBackdrop === true : false;
    }

    readonly property var _backdrop: {
        void root._rev;
        return (active && _needsBackdrop && previewController) ? previewController.wallpaperImage() : null;
    }

    Item {
        id: canvas

        width: root._canvasSize.width
        height: root._canvasSize.height
        anchors.centerIn: parent
        scale: root._canvasScale

        Rectangle {
            anchors.fill: parent
            color: root.groundColor

            Image {
                id: groundImage

                anchors.fill: parent
                source: root._wallpaper.length > 0 ? "file://" + encodeURI(root._wallpaper).replace(/#/g, "%23").replace(/\?/g, "%3F") : ""
                fillMode: Image.PreserveAspectCrop
                sourceSize.width: Math.max(1, Math.round(width * 2))
                sourceSize.height: Math.max(1, Math.round(height * 2))
                asynchronous: true
                cache: true
                visible: status === Image.Ready
            }
        }

        PlacementPreviewCard {
            id: card

            anchors.centerIn: parent
            width: root._cardSize.width
            height: root._cardSize.height
            title: root.cardTitle
        }

        PhosphorSurface.SurfaceDecoration {
            id: decoration

            anchors.fill: parent
            contentItem: card
            decorationChain: root._chain
            decorationReloadGeneration: previewController ? previewController.decorationReloadGeneration : 0
            decorationOuterPadding: root._outerPad
            audioSpectrum: root.audioSpectrum
            surfaceFocused: root.focused
            layeredStages: true
            minifiedStages: root._canvasScale < 1.0
            animationsPaused: root.animationsPaused
            backdropTexture: root._needsBackdrop ? root._backdrop : null
            backdropSourceArea: Qt.rect(0, 0, width, height)
        }
    }
}
