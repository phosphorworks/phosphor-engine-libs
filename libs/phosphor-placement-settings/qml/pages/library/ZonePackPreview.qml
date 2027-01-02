// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.zonerendering as ZoneRendering
import org.phosphor.placementsettings

// The live preview of an overlay pack: its shader on sample zones. It draws at the size that all
// pack previews use (PreviewCanvas) and then fits the picture into the item.
Item {
    id: root

    /// The ShaderPreviewController of the overlays.
    required property QtObject previewController
    required property string packId
    /// The values of the parameters, by their names in the pack.
    property var params: ({})
    /// False while the dialog is closed: no renderer.
    property bool active: false
    /// False stops the clock and keeps the picture.
    property bool animating: true

    objectName: "libraryZonePreview"

    readonly property bool hasError: renderer.item !== null && renderer.item.status === ZoneRendering.ZoneShaderItem.Error

    readonly property var _info: root.packId.length > 0 ? (root.previewController.getShaderInfo(root.packId) || ({})) : ({})
    readonly property var _shaderParams: root.packId.length > 0 ? (root.previewController.translateShaderParams(root.packId, root.params, stage.width) || ({})) : ({})
    readonly property string _preamble: root.packId.length > 0 ? root.previewController.shaderParamPreamble(root.packId) : ""
    readonly property string _wallpaperUrl: {
        const path = root.previewController.wallpaperPath() || "";
        return path.length > 0 ? "file://" + encodeURI(path).replace(/#/g, "%23").replace(/\?/g, "%3F") : "";
    }

    property real _time: 0
    property real _timeDelta: 0
    property int _frame: 0

    onPackIdChanged: {
        root._time = 0;
        root._timeDelta = 0;
        root._frame = 0;
    }

    Item {
        id: stage

        readonly property var zones: root.previewController.zonesForShaderPreview(width, height)
        readonly property var labels: zones.length > 0 ? root.previewController.buildLabelsTexture(zones, stage, (PlacementContext.settings ? PlacementContext.settings.labelFontFamily : "") || Metrics.fontMono) : null
        readonly property var wallpaper: root._info.wallpaper === true ? root.previewController.loadWallpaperTexture() : null
        readonly property point mouse: hover.hovered ? hover.point.position : Qt.point(-1, -1)
        readonly property int hoveredZone: hover.hovered ? zones.findIndex(zone => mouse.x >= zone.x && mouse.x < zone.x + zone.width && mouse.y >= zone.y && mouse.y < zone.y + zone.height) : -1

        anchors.centerIn: parent
        width: PreviewCanvas.size.width
        height: PreviewCanvas.size.height
        scale: Math.min(1, root.width / width, root.height / height)
        layer.enabled: scale < 1
        layer.mipmap: true

        Image {
            anchors.fill: parent
            source: root._wallpaperUrl
            visible: status === Image.Ready
            fillMode: Image.PreserveAspectCrop
            sourceSize: PreviewCanvas.size
            asynchronous: true
        }

        HoverHandler {
            id: hover
        }

        FrameAnimation {
            running: root.active && root.animating && root.visible
            onTriggered: {
                const delta = Math.min(frameTime, 0.1);
                root._time += delta;
                root._timeDelta = delta;
                root._frame = (root._frame + 1) % 1000000000;
            }
        }

        Loader {
            id: renderer

            anchors.fill: parent
            active: root.active && root.packId.length > 0
            visible: item !== null && item.status === ZoneRendering.ZoneShaderItem.Ready

            sourceComponent: ZoneRendering.ZoneShaderRenderer {
                config: ({
                        "shaderSource": root._info.shaderUrl || "",
                        "paramPreamble": root._preamble,
                        "bufferShaderPaths": root._info.bufferShaderPaths || [],
                        "bufferFeedback": root._info.bufferFeedback || false,
                        "bufferScale": root._info.bufferScale !== undefined ? root._info.bufferScale : 1,
                        "halfFloatBuffers": root._info.halfFloatBuffers !== undefined ? root._info.halfFloatBuffers : true,
                        "bufferWrap": root._info.bufferWrap || "clamp",
                        "bufferWraps": root._info.bufferWraps || [],
                        "bufferFilter": root._info.bufferFilter || "linear",
                        "bufferFilters": root._info.bufferFilters || [],
                        "useDepthBuffer": root._info.depthBuffer || false,
                        "useWallpaper": root._info.wallpaper || false,
                        "zones": stage.zones,
                        "shaderParams": root._shaderParams,
                        "hoveredZoneIndex": stage.hoveredZone,
                        "iTime": root._time,
                        "iTimeDelta": root._timeDelta,
                        "iFrame": root._frame,
                        "iMouse": stage.mouse,
                        "audioSpectrum": root.previewController.audioSpectrum,
                        "labelsTexture": stage.labels,
                        "wallpaperTexture": stage.wallpaper
                    })
            }
        }
    }
}
