// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// Shared preview stage wrapper for decoration, pointer, and animation packs.
// Normalizes fixed-canvas reduce-only scaling, render-node layering, registry
// reload bounce, and loading/error placeholder coverage.
Item {
    id: root

    /// Which family's render core to run: "decoration", "animation" or "pointer".
    required property string previewKind
    /// The family's preview controller, handed down by the host's bridge.
    required property QtObject previewController
    /// The pack to show.
    required property string packId
    /// Friendly parameter map to render with. Empty means the pack's declared defaults.
    property var params: ({})
    /// Master gate. False instantiates no pane and no shader item.
    property bool active: false
    /// Freeze without tearing down. Clocks stop and the preview holds its frame.
    property bool animating: true

    // Core-specific passthroughs.
    property bool focused: true
    property string cardTitle: PlacementI18n.i18nc("@title sample window in a shader preview", "Sample Window")
    property bool showCursor: true
    /// The curve (wire text) and the duration in milliseconds of the event, for an animation pack.
    property string curve: ""
    property int duration: 0

    /// Whether to cover the stage with the shared placeholder while loading or errored.
    property bool showPlaceholder: true

    /// Show the picture alone, without the frame and the texts that the pane of an animation has.
    property bool bare: false

    readonly property bool showable: {
        if (!root._stageActive)
            return false;

        const item = paneLoader.item;
        if (!item)
            return false;

        if (root.previewKind === "decoration" || root.previewKind === "pointer")
            return item.showable === true;

        return root._packValid;
    }

    readonly property bool hasError: {
        const item = paneLoader.item;
        if (!item)
            return false;

        return item.hasError === true;
    }

    readonly property bool _selfScaling: previewKind === "decoration"
    readonly property bool _selfLayering: previewKind === "decoration" || previewKind === "pointer"
    readonly property bool _paneShaped: previewKind === "animation" && !bare
    readonly property real _paneChromeReserve: Metrics.lineBody * 4

    readonly property bool _wantsPreview: active && previewKind.length > 0 && packId.length > 0 && previewController !== null

    /// A binding reads this to run its invokable call again after a change of the packs.
    readonly property int _rev: previewController ? previewController.previewRevision : 0

    readonly property bool _packValid: {
        void root._rev;
        if (!previewController || packId.length === 0)
            return false;

        const info = previewController.packInfo(packId) || ({});
        return info.valid === true;
    }

    property bool _refreshHold: false
    on_RevChanged: {
        if (!paneLoader.active)
            return;

        root._refreshHold = true;
        refreshRelease.restart();
    }

    Timer {
        id: refreshRelease

        interval: 0
        onTriggered: root._refreshHold = false
    }

    readonly property bool _stageActive: _wantsPreview && !_refreshHold

    readonly property real _canvasScale: {
        const cw = PreviewCanvas.size.width;
        const ch = PreviewCanvas.size.height;
        if (!isFinite(root.width) || root.width <= 0 || cw <= 0 || ch <= 0)
            return 1.0;

        if (root._paneShaped) {
            const paneW = cw + ((paneLoader.item && paneLoader.item.chromeWidth !== undefined) ? paneLoader.item.chromeWidth : 0);
            return Math.min(1.0, root.width / paneW);
        }

        const byWidth = root.width / cw;

        if (!isFinite(root.height) || root.height <= 0)
            return 1.0;

        return Math.min(1.0, byWidth, root.height / ch);
    }

    implicitWidth: PreviewCanvas.size.width
    implicitHeight: {
        const cw = PreviewCanvas.size.width;
        const ch = PreviewCanvas.size.height;
        const chrome = root._paneShaped ? root._paneChromeReserve : 0;
        if (!isFinite(root.width) || root.width <= 0 || cw <= 0)
            return ch + chrome;

        return Math.round((ch + chrome) * Math.min(1.0, root.width / cw));
    }

    Item {
        id: stage

        anchors.centerIn: parent
        width: {
            if (root._selfScaling)
                return root.width;

            if (root._paneShaped && paneLoader.item && paneLoader.item.chromeWidth !== undefined)
                return PreviewCanvas.size.width + paneLoader.item.chromeWidth;

            return PreviewCanvas.size.width;
        }
        height: {
            if (root._selfScaling)
                return root.height;

            if (root._paneShaped)
                return Math.max(PreviewCanvas.size.height, root.height / Math.max(root._canvasScale, 0.01));

            return PreviewCanvas.size.height;
        }
        scale: root._selfScaling ? 1.0 : root._canvasScale
        transformOrigin: Item.Center
        // Never for the animation pane: its shader item can be smaller than the layer, and would then draw too
        // small and in the wrong place. See the loader of AnimationPreviewPane.
        layer.enabled: !root._selfLayering && root.previewKind !== "animation" && root._canvasScale < 1.0
        layer.mipmap: true

        Loader {
            id: paneLoader

            anchors.fill: parent
            active: root._stageActive
            visible: active
            sourceComponent: {
                switch (root.previewKind) {
                case "decoration":
                    return decorationComponent;
                case "pointer":
                    return pointerComponent;
                case "animation":
                    return animationComponent;
                }
                return null;
            }
        }
    }

    Component {
        id: decorationComponent

        DecorationChainPreview {
            previewController: root.previewController
            packId: root.packId
            params: root.params
            active: true
            animationsPaused: !root.animating
            focused: root.focused
            audioSpectrum: root.previewController ? (root.previewController.audioSpectrum || []) : []
            cardTitle: root.cardTitle
        }
    }

    Component {
        id: pointerComponent

        PointerPreviewCanvas {
            previewController: root.previewController
            packId: root.packId
            params: root.params
            active: true
            animating: root.animating
            showCursor: root.showCursor
        }
    }

    Component {
        id: animationComponent

        AnimationPreviewPane {
            previewController: root.previewController
            packId: root.packId
            liveParams: root.params
            bare: root.bare
            curve: root.curve
            duration: root.duration
            active: true
            animating: root.animating
        }
    }

    PlacementPreviewPlaceholder {
        anchors.fill: parent
        visible: root.showPlaceholder && (!root.showable || root.hasError)
        backgroundColor: Theme.field
        radius: Metrics.radiusInner
        text: {
            if (root.hasError)
                return PlacementI18n.i18nc("@info:placeholder shader preview", "This pack's shader did not compile.");
            if (root._stageActive && !root.showable)
                return PlacementI18n.i18nc("@info:placeholder shader preview", "Loading preview…");
            return PlacementI18n.i18nc("@info:placeholder shader preview", "Preview unavailable");
        }
    }
}
