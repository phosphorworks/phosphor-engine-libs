// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/SpringPhysics.js" as Spring
import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Spring physics visualization with damped oscillation graph and animated preview box.
 *
 * Matches EasingPreview's dimensions and visual weight.
 *
 * Required properties:
 *   - omega: real (rad/s, [0.1, 200], matches PhosphorAnimation::Spring)
 *   - zeta:  real (damping ratio, [0.0, 10.0])
 *   - previewEnabled: bool
 *
 * SpringPhysics.js takes (stiffness, dampingRatio); stiffness == ω² with unit
 * mass, so call sites pass `omega * omega`. Settle-time epsilon is fixed for
 * visual purposes. Surrounding UIs set duration explicitly when it matters.
 */
Item {
    id: root

    required property real omega
    required property real zeta
    required property bool previewEnabled

    // Match EasingPreview dimensions exactly
    readonly property int canvasHeight: 216
    readonly property int boxTrackHeight: Metrics.space32
    readonly property int boxSize: Metrics.space24
    readonly property int canvasPad: Metrics.space24
    readonly property real _settleEpsilon: 0.005
    readonly property int _replayDelayMs: 80
    readonly property int _animTickMs: 16 // ~60fps
    readonly property real _yRange: 1.4
    readonly property real _yOffset: 0.1

    function evaluateSpring(t: real): real {
        return Spring.evaluate(t, root.omega * root.omega, root.zeta, 0);
    }

    function estimateSettleTime(): real {
        return Spring.estimateSettleTime(root.omega * root.omega, root.zeta, root._settleEpsilon);
    }

    function replay(): void {
        springCanvas.requestPaint();
        if (!root.previewEnabled)
            return;

        springAnimTimer.stop();
        boxTrack.animBox.x = 0;
        springReplayDelay.restart();
    }

    function springLabel(): string {
        const z = root.zeta;
        let label = "";
        if (z < 0.7)
            label = PlacementI18n.i18n("bouncy");
        else if (z < 0.95)
            label = PlacementI18n.i18n("snappy");
        else if (Math.abs(z - 1) < 0.05)
            label = PlacementI18n.i18n("critical");
        else
            label = PlacementI18n.i18n("overdamped");
        const settleMs = Math.round(estimateSettleTime() * 1000);
        return PlacementI18n.i18n("spring(%1, ~%2ms)", label, settleMs);
    }

    onVisibleChanged: {
        if (!visible) {
            springAnimTimer.stop();
            springReplayDelay.stop();
        }
    }
    onPreviewEnabledChanged: {
        if (!previewEnabled) {
            springAnimTimer.stop();
            springReplayDelay.stop();
            boxTrack.animBox.x = 0;
        }
    }

    implicitWidth: 400
    implicitHeight: layout.implicitHeight
    Accessible.name: PlacementI18n.i18n("Spring animation preview")
    Accessible.role: Accessible.Graphic
    onOmegaChanged: replay()
    onZetaChanged: replay()

    Column {
        id: layout

        width: parent.width
        spacing: Metrics.space6

        // Oscillation graph (same height as EasingPreview canvas)
        Rectangle {
            width: parent.width
            height: root.canvasHeight
            radius: Metrics.radiusControl
            color: Theme.field
            border.width: Metrics.lineWidth
            border.color: Theme.line

            Canvas {
                id: springCanvas

                function yToPixel(yVal: real, pad: real, gh: real, yOffset: real, yRange: real): real {
                    return pad + gh - ((yVal + yOffset) / yRange) * gh;
                }

                anchors.fill: parent
                Component.onCompleted: requestPaint()
                onPaint: {
                    const ctx = getContext("2d");
                    ctx.clearRect(0, 0, width, height);

                    const w = width;
                    const h = height;
                    const pad = root.canvasPad;
                    const gw = w - 2 * pad;
                    const gh = h - 2 * pad;
                    if (gw <= 0 || gh <= 0)
                        return;

                    const accentStr = Theme.accent.toString();
                    const accentDimStr = Theme.tint(Theme.accent, 0.25).toString();
                    const gridStr = Theme.line.toString();
                    const yRange = root._yRange;
                    const yOffset = root._yOffset;

                    // Horizontal grid lines
                    ctx.strokeStyle = gridStr;
                    ctx.lineWidth = 0.75;
                    ctx.setLineDash([]);
                    for (let gy = 0; gy <= 4; ++gy) {
                        const py = yToPixel(gy * 0.25, pad, gh, yOffset, yRange);
                        ctx.beginPath();
                        ctx.moveTo(pad, py);
                        ctx.lineTo(w - pad, py);
                        ctx.stroke();
                    }
                    // Vertical grid lines
                    for (let gi = 0; gi <= 5; ++gi) {
                        const px = pad + (gi / 5) * gw;
                        ctx.beginPath();
                        ctx.moveTo(px, pad);
                        ctx.lineTo(px, pad + gh);
                        ctx.stroke();
                    }

                    // Reference lines at y=0 and y=1 (dashed)
                    const targetPy = yToPixel(1, pad, gh, yOffset, yRange);
                    const zeroPy = yToPixel(0, pad, gh, yOffset, yRange);
                    ctx.strokeStyle = Theme.tint(Theme.accent, 0.55).toString();
                    ctx.lineWidth = 1;
                    ctx.setLineDash([6, 4]);
                    ctx.beginPath();
                    ctx.moveTo(pad, targetPy);
                    ctx.lineTo(w - pad, targetPy);
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.moveTo(pad, zeroPy);
                    ctx.lineTo(w - pad, zeroPy);
                    ctx.stroke();
                    ctx.setLineDash([]);

                    // Spring curve
                    const settleTime = root.estimateSettleTime();
                    const maxTime = Math.max(settleTime * 1.3, 0.3);
                    const steps = 300;
                    ctx.strokeStyle = accentStr;
                    ctx.lineWidth = 2;
                    ctx.beginPath();
                    for (let i = 0; i <= steps; ++i) {
                        const t = (i / steps) * maxTime;
                        const y = root.evaluateSpring(t);
                        const cpx = pad + (i / steps) * gw;
                        const cpy = yToPixel(y, pad, gh, yOffset, yRange);
                        if (i === 0)
                            ctx.moveTo(cpx, cpy);
                        else
                            ctx.lineTo(cpx, cpy);
                    }
                    ctx.stroke();

                    // Underdamped envelope
                    if (root.zeta < 1) {
                        ctx.strokeStyle = accentDimStr;
                        ctx.lineWidth = 0.75;
                        ctx.setLineDash([3, 3]);
                        const envScale = 1 / Math.sqrt(1 - root.zeta * root.zeta);

                        ctx.beginPath();
                        for (let j = 0; j <= steps; ++j) {
                            const te = (j / steps) * maxTime;
                            const env = Math.exp(-root.zeta * root.omega * te) * envScale;
                            const pxe = pad + (j / steps) * gw;
                            const pye = yToPixel(1 + env, pad, gh, yOffset, yRange);
                            if (j === 0)
                                ctx.moveTo(pxe, pye);
                            else
                                ctx.lineTo(pxe, pye);
                        }
                        ctx.stroke();

                        ctx.beginPath();
                        for (let k = 0; k <= steps; ++k) {
                            const te2 = (k / steps) * maxTime;
                            const env2 = Math.exp(-root.zeta * root.omega * te2) * envScale;
                            const pxe2 = pad + (k / steps) * gw;
                            const pye2 = yToPixel(1 - env2, pad, gh, yOffset, yRange);
                            if (k === 0)
                                ctx.moveTo(pxe2, pye2);
                            else
                                ctx.lineTo(pxe2, pye2);
                        }
                        ctx.stroke();
                        ctx.setLineDash([]);
                    }

                    // Axis labels
                    ctx.fillStyle = Theme.muted.toString();
                    ctx.font = Metrics.textCaption + "px \"" + Metrics.fontMono + "\"";
                    ctx.textAlign = "right";
                    ctx.fillText("1", pad - 4, targetPy + 4);
                    ctx.fillText("0", pad - 4, zeroPy + 4);
                }
            }

            Connections {
                target: Theme

                function onAccentChanged() {
                    springCanvas.requestPaint();
                }

                function onDarkChanged() {
                    springCanvas.requestPaint();
                }

                function onLineChanged() {
                    springCanvas.requestPaint();
                }

                function onMutedChanged() {
                    springCanvas.requestPaint();
                }
            }

            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                Accessible.name: PlacementI18n.i18n("Click to replay spring animation")
                Accessible.role: Accessible.Button
                onClicked: root.replay()
            }
        }

        // Spring description label
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: root.springLabel()
            textFormat: Text.PlainText
            color: Theme.muted
            font.family: Metrics.fontMono
            font.pixelSize: Metrics.textLabel
            font.weight: Metrics.weightBody
            elide: Text.ElideRight
        }

        // Animated box track (matches EasingPreview)
        AnimatedBoxTrack {
            id: boxTrack

            width: parent.width
            height: root.boxTrackHeight
            boxSize: root.boxSize
        }
    }

    Timer {
        id: springReplayDelay

        interval: root._replayDelayMs
        onTriggered: {
            springAnimTimer.elapsed = 0;
            springAnimTimer.lastTime = Date.now();
            springAnimTimer.settleMs = root.estimateSettleTime() * 1000;
            springAnimTimer.start();
        }
    }

    Timer {
        id: springAnimTimer

        property real elapsed: 0
        property real lastTime: 0
        property real settleMs: 2000

        interval: root._animTickMs
        repeat: true
        onTriggered: {
            const now = Date.now();
            elapsed += (now - lastTime);
            lastTime = now;
            const tSeconds = elapsed / 1000;
            const springPos = root.evaluateSpring(tSeconds);
            const trackWidth = Math.max(0, boxTrack.animBox.parent.width - root.boxSize);
            const maxOvershoot = trackWidth * 1.15;
            boxTrack.animBox.x = Math.max(-trackWidth * 0.05, Math.min(maxOvershoot, springPos * trackWidth));
            if (elapsed >= settleMs) {
                boxTrack.animBox.x = trackWidth;
                springAnimTimer.stop();
            }
        }
    }
}
