// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// Live preview pane for an animation (transition) pack across all event classes
// (appearance, desktop, geometry, move, tab, strip).
Item {
    id: root

    /// AnimationPreviewController, handed down by the host.
    required property QtObject previewController
    /// The browsed pack's id.
    required property string packId
    /// Live (transient) friendly parameter map from the host's editor.
    property var liveParams: ({})
    /// The timing of the event: the wire text of its curve, and its duration
    /// in milliseconds. With no curve, the pane plays a neutral ease. A drag
    /// and a scroll have no such timing, so these classes ignore both.
    property string curve: ""
    property int duration: 0
    /// How long the preview holds after the last change, in milliseconds.
    property int editHold: 400
    /// Gated by the host: false while the pane is hidden.
    property bool active: false
    /// Dropped-focus freeze: clocks stop, the preview holds its frame.
    property bool animating: true

    /// Show the picture alone: no frame, no caption and no notice.
    property bool bare: false

    readonly property bool hasError: previewLoader.item !== null && previewLoader.item.configured && previewLoader.item.shaderItem.status === AnimationShaderItem.Error

    readonly property real _frameLine: bare ? 0 : 1
    /// Frame margins + 1px border on each side.
    readonly property real chromeWidth: bare ? 0 : 2 * Metrics.space6 + 2

    implicitWidth: PreviewCanvas.size.width + root.chromeWidth
    implicitHeight: PreviewCanvas.size.height + 2 + 2 * Metrics.space6 + (bottomControls.implicitHeight > 0 ? bottomControls.implicitHeight + Metrics.space6 : 0)

    readonly property int _rev: previewController ? previewController.previewRevision : 0

    readonly property var _info: {
        void root._rev;
        return (previewController && packId.length > 0) ? (previewController.packInfo(packId) || ({})) : ({});
    }
    readonly property string _class: _info.eventClass || "appearance"
    readonly property bool _isAudioPack: _info.audio === true
    readonly property bool _previewable: _info.valid === true
    readonly property bool _cardCanvas: _class === "geometry" || _class === "move"
    readonly property bool _fillsField: !_cardCanvas && (_info.fboExtentSurface === true || _class === "desktop" || _class === "strip")
    readonly property bool _hasCard: _class === "appearance" || _class === "geometry" || _class === "move" || _class === "tab"

    readonly property string _wallpaperUrl: {
        void root._rev;
        const p = previewController ? (previewController.wallpaperPath() || "") : "";
        return p.length > 0 ? "file://" + encodeURI(p).replace(/#/g, "%23").replace(/\?/g, "%3F") : "";
    }

    readonly property bool _usesTiming: root.curve.length > 0 && root._class !== "move" && root._class !== "strip"
    // Only the timing that the pane plays: a spring has no duration, and a drag has no timing.
    readonly property string _timingKey: root._usesTiming && root.previewController ? root.curve + "|" + root.previewController.legDurationMs(root.curve, root.duration) : ""

    // After the first edit, each leg keeps the same random pattern, so the user can compare two values.
    property bool _edited: false

    /// The legs of the loop: the value at the start and the end, and the pause after it in milliseconds.
    readonly property var _legs: {
        switch (root._class) {
        case "desktop":
            return [
                {
                    "from": 0,
                    "to": 1,
                    "pause": 900,
                    "direction": 1
                },
                {
                    "from": 1,
                    "to": 0,
                    "pause": 900,
                    "direction": -1
                }
            ];
        case "geometry":
        case "tab":
            return [
                {
                    "from": 0,
                    "to": 1,
                    "pause": 1100
                }
            ];
        case "move":
            return [
                {
                    "from": -1,
                    "to": 1,
                    "pause": 650
                },
                {
                    "from": 1,
                    "to": -1,
                    "pause": 650
                }
            ];
        case "strip":
            return [
                {
                    "from": 0,
                    "to": 1.6,
                    "pause": 0,
                    "direction": 1
                },
                {
                    "from": 0,
                    "to": 1.6,
                    "pause": 0,
                    "direction": -1
                }
            ];
        default:
            // Open, minimize, restore, close.
            return [
                {
                    "from": 0,
                    "to": 1,
                    "pause": 800
                },
                {
                    "from": 1,
                    "to": 0,
                    "pause": 700,
                    "reversed": true,
                    "icon": true
                },
                {
                    "from": 0,
                    "to": 1,
                    "pause": 700,
                    "icon": true
                },
                {
                    "from": 1,
                    "to": 0,
                    "pause": 800,
                    "reversed": true
                }
            ];
        }
    }

    // A new shader item, because the item gets the sources of its pack only once. The hold also applies while no item
    // exists, so the item of a new pack starts with all the values that the host writes in this turn.
    function _rebuild(): void {
        previewLoader.refreshHold = true;
        Qt.callLater(function () {
            if (!previewLoader)
                return;
            previewLoader.refreshHold = false;
        });
    }

    function _showEdit(): void {
        if (!previewLoader.item || !previewLoader.item.configured)
            return;
        root._edited = true;
        previewLoader.item.showEdit();
    }

    onLiveParamsChanged: {
        if (previewLoader.item && previewLoader.item.configured && previewController.updatePreviewParams(previewLoader.item.shaderItem, packId, liveParams))
            root._showEdit();
    }
    on_TimingKeyChanged: root._showEdit()
    on_RevChanged: root._rebuild()
    onPackIdChanged: {
        root._edited = false;
        root._rebuild();
    }

    Item {
        id: paneBody

        anchors.fill: parent
        anchors.margins: root.bare ? 0 : Metrics.space6

        Rectangle {
            id: previewFrame

            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: root.bare ? parent.height : Math.max(PreviewCanvas.size.height + 2, parent.height - bottomControls.implicitHeight - (bottomControls.implicitHeight > 0 ? Metrics.space6 : 0))
            radius: root.bare ? 0 : Metrics.radiusInner
            color: Theme.field
            border.width: root.bare ? 0 : Metrics.lineWidth
            border.color: Theme.line
            clip: true

            Loader {
                id: previewLoader

                property bool refreshHold: false

                readonly property real _canvasScale: {
                    const w = parent.width - 2 * root._frameLine;
                    const h = parent.height - 2 * root._frameLine;
                    const cw = PreviewCanvas.size.width;
                    const ch = PreviewCanvas.size.height;
                    if (!isFinite(w) || !isFinite(h) || w <= 0 || h <= 0)
                        return 1.0;

                    return Math.min(1.0, w / cw, h / ch);
                }

                anchors.centerIn: parent
                width: PreviewCanvas.size.width
                height: PreviewCanvas.size.height
                scale: _canvasScale
                transformOrigin: Item.Center
                layer.enabled: _canvasScale < 1.0
                layer.mipmap: true
                active: root.active && root._previewable && !refreshHold
                visible: active

                sourceComponent: Item {
                    id: field

                    property alias shaderItem: shaderItem
                    property bool configured: false

                    readonly property rect cardRect: root._hasCard ? Qt.rect(cardHolder.x, cardHolder.y, cardHolder.width, cardHolder.height) : Qt.rect(0, 0, field.width, field.height)

                    property bool iconPhase: false
                    readonly property rect iconRect: iconPhase ? Qt.rect(field.width / 2 - Metrics.lineBody * 1.5, field.height - Metrics.lineBody * 1.2, Metrics.lineBody * 3, Metrics.lineBody * 0.9) : Qt.rect(0, 0, 0, 0)

                    readonly property real _ringFactor: root._cardCanvas ? 0.3 : 0
                    readonly property real _holderPerCardW: 14 / 22 + 2 * _ringFactor
                    readonly property real innerCardW: Math.min(field.width * (root._class === "move" ? 0.38 : (root._cardCanvas ? 0.5 : 0.6)), field.height / _holderPerCardW, Metrics.lineBody * (root._cardCanvas ? 16 : 22))
                    readonly property real canvasPad: Math.round(innerCardW * _ringFactor)
                    readonly property real innerW: cardHolder.width - 2 * canvasPad
                    readonly property real innerH: cardHolder.height - 2 * canvasPad

                    function syncGeometry(): void {
                        if (!configured)
                            return;
                        if (root._cardCanvas) {
                            root.previewController.syncPreviewGeometry(shaderItem, true, field.canvasPad, field.canvasPad, field.innerW, field.innerH, cardHolder.width, cardHolder.height, true);
                            root.previewController.driveTransitionState(shaderItem, {
                                "fromRect": Qt.rect(field.canvasPad * 0.1, field.canvasPad * 0.1, field.innerW * 0.75, field.innerH * 0.75),
                                "toRect": Qt.rect(field.canvasPad, field.canvasPad, field.innerW, field.innerH)
                            });
                            return;
                        }
                        root.previewController.syncPreviewGeometry(shaderItem, root._fillsField, cardRect.x, cardRect.y, cardRect.width, cardRect.height, field.width, field.height);
                        if (root._class === "appearance")
                            root.previewController.driveTransitionState(shaderItem, {
                                "iconRect": field.iconRect
                            });
                        else if (root._class === "strip")
                            root.previewController.driveTransitionState(shaderItem, {
                                "stripRect": Qt.rect(0, 0, field.width, field.height),
                                "stripAxis": Qt.vector2d(1, 0)
                            });
                    }
                    onIconRectChanged: syncGeometry()
                    onWidthChanged: syncGeometry()
                    onHeightChanged: syncGeometry()

                    function pushSceneTextures(): void {
                        root.previewController.setSceneColors(Theme.accent, Theme.ink, Theme.surface, Theme.text, Theme.success);
                        root.previewController.bindClassTextures(shaderItem, root._class);
                    }
                    readonly property string _themeKey: "" + Theme.accent + Theme.ink + Theme.surface + Theme.text + Theme.success
                    on_ThemeKeyChanged: {
                        if (configured)
                            pushSceneTextures();
                    }

                    Image {
                        anchors.fill: parent
                        source: root._wallpaperUrl
                        fillMode: Image.PreserveAspectCrop
                        sourceSize.width: Math.max(1, Math.round(width))
                        sourceSize.height: Math.max(1, Math.round(height))
                        asynchronous: true
                        visible: status === Image.Ready && root._hasCard
                    }

                    Item {
                        id: cardHolder

                        readonly property real _w: field.innerCardW
                        property real glide: 0

                        visible: root._hasCard
                        x: root._class === "move" ? Math.round((field.width - width) / 2 + glide * Math.max(0, (field.width - width) / 2) * 0.85) : Math.round((field.width - width) / 2)
                        y: Math.round((field.height - height) / 2)
                        width: Math.max(1, Math.round(_w + 2 * field.canvasPad))
                        height: Math.max(1, Math.round(_w * 14 / 22 + 2 * field.canvasPad))
                        onXChanged: field.syncGeometry()
                        onYChanged: field.syncGeometry()
                        onWidthChanged: field.syncGeometry()
                        onHeightChanged: field.syncGeometry()

                        PlacementPreviewCard {
                            anchors.fill: parent
                            anchors.margins: field.canvasPad
                            title: root._class === "tab" ? PlacementI18n.i18nc("@title arriving tab in the animation preview", "New Tab") : PlacementI18n.i18nc("@title sample window in a shader preview", "Sample Window")
                        }
                    }

                    ShaderEffectSource {
                        id: capture

                        x: -1000000
                        y: -1000000
                        width: cardHolder.width
                        height: cardHolder.height
                        sourceItem: root._hasCard ? cardHolder : null
                        live: true
                        hideSource: root._hasCard
                    }

                    AnimationShaderItem {
                        id: shaderItem

                        x: root._fillsField ? 0 : cardHolder.x
                        y: root._fillsField ? 0 : cardHolder.y
                        width: root._fillsField ? field.width : cardHolder.width
                        height: root._fillsField ? field.height : cardHolder.height
                        sourceItem: root._hasCard ? capture : null
                        audioSpectrum: root.previewController ? root.previewController.audioSpectrum : []
                        playing: root._class === "strip" && root.animating
                        onWidthChanged: field.syncGeometry()
                        onHeightChanged: field.syncGeometry()

                        Component.onCompleted: {
                            field.configured = root.previewController.configurePreviewItem(shaderItem, root.packId, root.liveParams);
                            if (!field.configured)
                                return;
                            field.pushSceneTextures();
                            if (root._class === "tab" || root._class === "geometry" || root._class === "move")
                                root.previewController.driveTransitionState(shaderItem, {
                                    "hasOldWindow": true,
                                    "oldWindowOpacity": 1.0
                                });
                            field.syncGeometry();
                        }
                    }

                    // ── The loop ─────────────────────────────────────────
                    property int leg: 0
                    property real clock: 0
                    /// True while the user changes a setting: the preview shows the part of the animation with the most effect.
                    property bool holding: false
                    readonly property bool looping: field.configured && root.animating && !field.holding

                    onLoopingChanged: {
                        legClock.stop();
                        legPause.stop();
                        if (field.looping)
                            field.playLeg(0);
                    }
                    onClockChanged: {
                        if (legClock.running)
                            field.showProgress(field.clock);
                    }

                    function beginLeg(index: int): void {
                        const next = root._legs[index];
                        field.leg = index;
                        field.iconPhase = next.icon === true;
                        if (root._class === "move") {
                            // A drag is one leg, so its frame counter continues from one movement to the next.
                            shaderItem.iTime = 1;
                            return;
                        }
                        root.previewController.startLeg(shaderItem, next.reversed === true, root._edited);
                        if (root._class === "desktop")
                            root.previewController.driveTransitionState(shaderItem, {
                                "switchDelta": Qt.vector4d(next.direction, 0, next.direction, 0)
                            });
                    }

                    function playLeg(index: int): void {
                        legPause.stop();
                        field.beginLeg(index);
                        field.showProgress(0);
                        legClock.restart();
                    }

                    function playNextLeg(): void {
                        field.playLeg((field.leg + 1) % root._legs.length);
                    }

                    function showProgress(time: real): void {
                        const current = root._legs[field.leg];
                        const progress = root._usesTiming ? root.previewController.legProgress(root.curve, time) : time;
                        const value = current.from + (current.to - current.from) * progress;
                        if (root._class === "move")
                            cardHolder.glide = value;
                        else if (root._class === "strip")
                            field.driveStrip(value, current.direction);
                        else
                            shaderItem.iTime = value;
                    }

                    // The scroll impulse of a strip: an offset that decays.
                    function driveStrip(phase: real, direction: int): void {
                        const k = 5.0;
                        const off = field.width * 0.35 * direction * Math.exp(-k * phase);
                        const vel = -k * off;
                        root.previewController.driveTransitionState(shaderItem, {
                            "stripMotion": Qt.vector4d(off, vel, off / Math.max(field.width, 1), vel / Math.max(field.width, 1))
                        });
                    }

                    // An edit must show at once, and the animation plays again after the last change. While the values
                    // change, a window moves slowly back and forth through the first part of its leg. A pack can be
                    // done before the middle. The other classes hold the middle. A drag and a scroll show only
                    // while the subject moves, so for these the next movement starts early.
                    function showEdit(): void {
                        if (root._class === "move" || root._class === "strip") {
                            if (field.looping && (legPause.running || (root._class === "strip" && field.clock > 0.4)))
                                field.playNextLeg();
                            return;
                        }
                        if (!field.holding) {
                            field.sweep = 0.3;
                            field.holding = true;
                            if (root._class === "appearance") {
                                field.beginLeg(field.leg);
                                field.showSweep();
                            } else {
                                field.beginLeg(0);
                                shaderItem.iTime = 0.5;
                            }
                        }
                        editSettled.restart();
                    }

                    /// How far the leg is while the user changes a setting, 0 to 1.
                    property real sweep: 0.3
                    onSweepChanged: {
                        if (field.holding)
                            field.showSweep();
                    }

                    function showSweep(): void {
                        const current = root._legs[field.leg];
                        shaderItem.iTime = current.from + (current.to - current.from) * field.sweep;
                    }

                    SequentialAnimation {
                        running: field.holding && root.animating && root._class === "appearance"
                        loops: Animation.Infinite

                        NumberAnimation {
                            target: field
                            property: "sweep"
                            from: 0.3
                            to: 0.02
                            duration: 500
                        }
                        NumberAnimation {
                            target: field
                            property: "sweep"
                            to: 0.65
                            duration: 1150
                        }
                        NumberAnimation {
                            target: field
                            property: "sweep"
                            to: 0.3
                            duration: 650
                        }
                    }

                    NumberAnimation {
                        id: legClock

                        target: field
                        property: "clock"
                        from: 0
                        to: 1
                        duration: {
                            if (root._usesTiming && root.previewController)
                                return root.previewController.legDurationMs(root.curve, root.duration);
                            switch (root._class) {
                            case "desktop":
                                return 1400;
                            case "move":
                                return 1100;
                            case "strip":
                                return 1600;
                            }
                            return 1200;
                        }
                        easing.type: {
                            if (root._usesTiming || root._class === "strip")
                                return Easing.Linear;
                            return root._class === "move" ? Easing.InOutBack : Easing.InOutQuad;
                        }
                        onFinished: {
                            field.showProgress(1);
                            legPause.start();
                        }
                    }

                    Timer {
                        id: legPause

                        interval: root._legs[field.leg]?.pause ?? 0
                        onTriggered: field.playNextLeg()
                    }

                    Timer {
                        id: editSettled

                        interval: root.editHold
                        onTriggered: field.holding = false
                    }

                    Timer {
                        property double lastTickMs: 0

                        running: field.configured && root.animating && root._class !== "strip"
                        interval: 16
                        repeat: true
                        onRunningChanged: lastTickMs = Date.now()
                        onTriggered: {
                            const now = Date.now();
                            const dt = Math.min(100, Math.max(1, now - lastTickMs));
                            lastTickMs = now;
                            root.previewController.driveFrameClock(shaderItem, dt);
                            if (root._class === "move")
                                root.previewController.driveMoveState(shaderItem, cardHolder.x + field.canvasPad, cardHolder.y + field.canvasPad, field.innerW, field.innerH, dt);
                        }
                    }
                }
            }

            PlacementPreviewPlaceholder {
                anchors.fill: parent
                anchors.margins: 1
                visible: !root._previewable || !previewLoader.item || !previewLoader.item.configured || previewLoader.item.shaderItem.status === AnimationShaderItem.Error || previewLoader.item.shaderItem.status === AnimationShaderItem.Loading
                text: (previewLoader.item && previewLoader.item.configured && previewLoader.item.shaderItem.status === AnimationShaderItem.Error) ? PlacementI18n.i18nc("@info:placeholder shader preview", "This pack's shader did not compile.") : PlacementI18n.i18nc("@info:placeholder shader preview", "Preview unavailable")
                backgroundColor: Theme.field
                radius: Metrics.radiusInner
            }
        }

        Column {
            id: bottomControls

            visible: !root.bare
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: previewFrame.bottom
            anchors.topMargin: Metrics.space6
            spacing: Metrics.space6

            Text {
                width: parent.width
                visible: root._previewable
                text: {
                    switch (root._class) {
                    case "desktop":
                        return PlacementI18n.i18nc("@info animation preview caption", "Previewing a desktop switch, there and back, on stand-in desktops.");
                    case "geometry":
                        return PlacementI18n.i18nc("@info animation preview caption", "Previewing a window move on a sample window.");
                    case "move":
                        return PlacementI18n.i18nc("@info animation preview caption", "Previewing a window being dragged back and forth.");
                    case "tab":
                        return PlacementI18n.i18nc("@info animation preview caption", "Previewing a tab switch between two sample windows.");
                    case "strip":
                        return PlacementI18n.i18nc("@info animation preview caption", "Previewing a scroll settling on a stand-in strip.");
                    default:
                        return PlacementI18n.i18nc("@info animation preview caption", "Previewing open, minimize, restore and close on a sample window.");
                    }
                }
                textFormat: Text.PlainText
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
                color: Theme.muted
                wrapMode: Text.Wrap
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
