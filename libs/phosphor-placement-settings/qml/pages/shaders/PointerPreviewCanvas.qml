// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// The pointer preview's stage: a desktop, a simulated cursor, and the pack's
// screen-space pass over both. Composes at PreviewCanvas.size and leaves
// scaling to the host (PackPreview).
Item {
    id: root

    implicitWidth: PreviewCanvas.size.width
    implicitHeight: PreviewCanvas.size.height

    /// PointerPreviewController, handed down by the host.
    required property QtObject previewController
    /// The pack being previewed.
    required property string packId
    /// Friendly parameter map to render with.
    property var params: ({})
    /// Gates the shader item's existence. Visibility only, never focus.
    property bool active: false
    /// Dropped-focus freeze: the clock stops and the preview holds its frame.
    property bool animating: true
    /// Whether to draw the stand-in cursor at all.
    property bool showCursor: true

    /// A binding reads this to run its invokable call again after a change of the packs.
    readonly property int _rev: previewController ? previewController.previewRevision : 0

    readonly property var _info: {
        void root._rev;
        return (previewController && packId.length > 0) ? (previewController.packInfo(packId) || ({})) : ({});
    }
    readonly property bool previewable: _info.valid === true
    /// True when the pack replaces the cursor rather than painting under it.
    readonly property bool _paintsAboveCursor: _info.layer === "above"

    readonly property bool showable: shaderLoader.item !== null && shaderLoader.item.configured && shaderLoader.item.shaderItem.status === PointerShaderItem.Ready
    readonly property bool hasError: shaderLoader.item !== null && shaderLoader.item.configured && shaderLoader.item.shaderItem.status === PointerShaderItem.Error

    readonly property string _wallpaperUrl: {
        void root._rev;
        const p = previewController ? (previewController.wallpaperPath() || "") : "";
        return p.length > 0 ? "file://" + encodeURI(p).replace(/#/g, "%23").replace(/\?/g, "%3F") : "";
    }

    // Simulated pointer figure-eight trajectory and click pulse.
    property real _phase: 0
    readonly property real _lapSeconds: 4.0
    readonly property real _pressAt: 0.34
    readonly property real _pressTurns: 0.03
    readonly property bool _pressed: _phase >= _pressAt && _phase < _pressAt + _pressTurns

    readonly property real _inset: Math.min(PreviewCanvas.size.width, PreviewCanvas.size.height) * 0.22
    readonly property real cursorX: PreviewCanvas.size.width / 2 + (PreviewCanvas.size.width / 2 - _inset) * Math.sin(2 * Math.PI * _phase)
    readonly property real cursorY: PreviewCanvas.size.height / 2 + (PreviewCanvas.size.height / 2 - _inset) * Math.sin(4 * Math.PI * _phase)

    onParamsChanged: {
        if (previewController && shaderLoader.item && shaderLoader.item.configured)
            previewController.updatePreviewParams(shaderLoader.item.shaderItem, packId, params);
    }

    onPackIdChanged: {
        if (!previewController || !shaderLoader.item)
            return;
        previewController.resetPointer(shaderLoader.item.shaderItem);
        shaderLoader.item.configured = previewController.configurePreviewItem(shaderLoader.item.shaderItem, packId, params);
    }

    Item {
        id: canvasStage

        anchors.centerIn: parent
        width: PreviewCanvas.size.width
        height: PreviewCanvas.size.height

        layer.enabled: true
        layer.mipmap: true
        layer.smooth: true

        Image {
            anchors.fill: parent
            source: root._wallpaperUrl
            fillMode: Image.PreserveAspectCrop
            sourceSize.width: Math.max(1, Math.round(width))
            sourceSize.height: Math.max(1, Math.round(height))
            asynchronous: true
            visible: status === Image.Ready
        }

        Canvas {
            id: cursorArrow

            width: Metrics.lineBody
            height: Metrics.lineBody * 1.4
            x: Math.round(root.cursorX)
            y: Math.round(root.cursorY)
            z: root._paintsAboveCursor ? 0 : 2
            visible: root.showCursor
            antialiasing: true

            onPaint: {
                const ctx = getContext("2d");
                ctx.reset();
                const w = width;
                const h = height;
                ctx.beginPath();
                ctx.moveTo(0, 0);
                ctx.lineTo(0, h);
                ctx.lineTo(w * 0.28, h * 0.74);
                ctx.lineTo(w * 0.48, h * 1.06);
                ctx.lineTo(w * 0.72, h * 0.94);
                ctx.lineTo(w * 0.52, h * 0.63);
                ctx.lineTo(w, h * 0.6);
                ctx.closePath();
                ctx.fillStyle = "white";
                ctx.fill();
                ctx.lineWidth = 1;
                ctx.strokeStyle = "black";
                ctx.stroke();
            }
        }

        Loader {
            id: shaderLoader

            anchors.fill: parent
            z: root._paintsAboveCursor ? 2 : 1
            active: root.active && root.previewable
            visible: active

            sourceComponent: Item {
                id: stage

                property alias shaderItem: shaderItem
                property bool configured: false

                PointerShaderItem {
                    id: shaderItem

                    anchors.fill: parent
                    playing: root.animating

                    Component.onCompleted: {
                        root.previewController.resetPointer(shaderItem);
                        stage.configured = root.previewController.configurePreviewItem(shaderItem, root.packId, root.params);
                    }
                }

                Timer {
                    id: pointerClock

                    property real lastMs: 0

                    interval: 16
                    repeat: true
                    running: stage.configured && root.animating
                    onRunningChanged: {
                        lastMs = 0;
                        if (running)
                            root.previewController.resetPointer(shaderItem);
                    }
                    onTriggered: {
                        const now = Date.now();
                        const dt = pointerClock.lastMs > 0 ? now - pointerClock.lastMs : pointerClock.interval;
                        pointerClock.lastMs = now;
                        root._phase = (root._phase + dt / 1000 / root._lapSeconds) % 1;
                        root.previewController.drivePointer(shaderItem, root.cursorX, root.cursorY, cursorArrow.width, cursorArrow.height, dt, root._pressed);
                    }
                }
            }
        }
    }
}
