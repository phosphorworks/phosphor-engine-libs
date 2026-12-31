// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/EasingCurve.js" as Easing
import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Easing curve editor with draggable control points and named curve support.
 *
 * Supports cubic bezier (interactive drag handles), elastic, and bounce curves.
 * Bezier: "x1,y1,x2,y2", Named: "elastic-out:1.40,0.30" or "bounce-out".
 * Detection: if string contains a letter -> named curve; otherwise -> bezier.
 */
Item {
    id: root

    property string curve: root.defaultCurve
    property int animationDuration: CurvePresets.defaultDurationMs
    property bool previewEnabled: true

    readonly property int canvasHeight: 216
    readonly property int boxTrackHeight: Metrics.space32
    readonly property int boxSize: Metrics.space24
    readonly property int canvasPad: Metrics.space24
    readonly property int handleRadius: 9
    readonly property int handleHitRadius: 18
    // Y range: [-1, 2] mapped to canvas, allowing overshoot
    readonly property real yMin: -1
    readonly property real yMax: 2
    // Default curve string (Ease Out Cubic).
    readonly property string defaultCurve: CurvePresets.defaultEasingCurve
    // Parsed control point values (internal state, bezier only)
    property real cp1x: 0.33
    property real cp1y: 1
    property real cp2x: 0.68
    property real cp2y: 1
    // Named curve state set imperatively by parseCurve().
    property string curveType: "bezier"
    property real curveAmplitude: 1
    property real elasticPeriod: 0.3
    property int bouncesCount: 3
    // Known named curve types for validation
    readonly property var _knownCurveTypes: ["elastic-in", "elastic-out", "elastic-in-out", "bounce-in", "bounce-out", "bounce-in-out"]
    readonly property bool isBezier: curveType === "bezier"
    readonly property int _replayDelayMs: 80
    readonly property int _animTickMs: 16 // ~60fps

    signal curveEdited(string newCurve)

    // Detect whether a string contains curve-name letters (not just 'e'/'E'
    // from scientific notation like "1e-1,0.5,0.8,1.0").
    function _hasLetter(str: string): bool {
        for (let i = 0; i < str.length; ++i) {
            const c = str.charAt(i);
            if ((c >= "a" && c <= "z") || (c >= "A" && c <= "Z")) {
                if (c !== "e" && c !== "E")
                    return true;
            }
        }
        return false;
    }

    // Parse the curve string into control point properties or named curve state.
    function parseCurve(): void {
        const str = root.curve;
        if (!str || str === "") {
            _resetToDefault();
            return;
        }
        if (_hasLetter(str)) {
            const colonIdx = str.indexOf(":");
            const name = colonIdx >= 0 ? str.substring(0, colonIdx).trim() : str.trim();
            const params = colonIdx >= 0 ? str.substring(colonIdx + 1).trim() : "";
            if (_knownCurveTypes.indexOf(name) < 0) {
                _resetToDefault();
                return;
            }
            const isElastic = (name === "elastic-in" || name === "elastic-out" || name === "elastic-in-out");
            const isBounce = (name === "bounce-in" || name === "bounce-out" || name === "bounce-in-out");
            curveAmplitude = 1;
            elasticPeriod = 0.3;
            bouncesCount = 3;
            if (params) {
                const parts = params.split(",");
                let rawAmp = NaN;
                if (parts.length >= 1)
                    rawAmp = parseFloat(parts[0]);
                if (parts.length >= 2) {
                    if (isElastic) {
                        const p = parseFloat(parts[1]);
                        if (isFinite(p))
                            elasticPeriod = Math.max(0.1, Math.min(1, p));
                    } else if (isBounce) {
                        const b = Math.round(parseFloat(parts[1]));
                        if (isFinite(b))
                            bouncesCount = Math.max(1, Math.min(8, b));
                    }
                }
                if (isFinite(rawAmp))
                    curveAmplitude = Easing.clampAmplitude(isElastic, rawAmp, elasticPeriod);
            }
            curveType = name;
            return;
        }
        // Bezier: "x1,y1,x2,y2"
        curveType = "bezier";
        const bparts = str.split(",");
        if (bparts.length === 4) {
            const x1 = parseFloat(bparts[0]);
            const y1 = parseFloat(bparts[1]);
            const x2 = parseFloat(bparts[2]);
            const y2 = parseFloat(bparts[3]);
            if (isFinite(x1) && isFinite(y1) && isFinite(x2) && isFinite(y2)) {
                cp1x = Math.max(0, Math.min(1, x1));
                cp1y = Math.max(-1, Math.min(2, y1));
                cp2x = Math.max(0, Math.min(1, x2));
                cp2y = Math.max(-1, Math.min(2, y2));
                return;
            }
        }
        _resetToDefault();
    }

    function _resetToDefault(): void {
        curveType = "bezier";
        curveAmplitude = 1;
        elasticPeriod = 0.3;
        bouncesCount = 3;
        const def = root.defaultCurve.split(",");
        if (def.length === 4) {
            cp1x = parseFloat(def[0]);
            cp1y = parseFloat(def[1]);
            cp2x = parseFloat(def[2]);
            cp2y = parseFloat(def[3]);
        }
    }

    // Format control point values back into a curve string.
    function formatCurve(): string {
        return cp1x.toFixed(2) + "," + cp1y.toFixed(2) + "," + cp2x.toFixed(2) + "," + cp2y.toFixed(2);
    }

    // Cubic bezier Y at parameter t.
    function cubicBezier(y1: real, y2: real, t: real): real {
        const mt = 1 - t;
        return 3 * mt * mt * t * y1 + 3 * mt * t * t * y2 + t * t * t;
    }

    // Newton's method: find parameter t where Bx(t) = x.
    function solveBezierX(x1: real, x2: real, x: real): real {
        let t = x;
        for (let i = 0; i < 8; ++i) {
            const mt = 1 - t;
            const bx = 3 * mt * mt * t * x1 + 3 * mt * t * t * x2 + t * t * t - x;
            const dbx = 3 * mt * mt * x1 + 6 * mt * t * (x2 - x1) + 3 * t * t * (1 - x2);
            if (Math.abs(dbx) < 1e-12)
                break;
            t -= bx / dbx;
        }
        return Math.max(0, Math.min(1, t));
    }

    // Evaluate the easing for a given progress x in [0,1].
    function evaluateEasing(x: real): real {
        if (x <= 0)
            return 0;
        if (x >= 1)
            return 1;

        const ct = root.curveType;
        if (ct !== "bezier") {
            let curveStr = ct;
            const isElastic = (ct.indexOf("elastic") >= 0);
            if (isElastic)
                curveStr = ct + ":" + root.curveAmplitude.toFixed(2) + "," + root.elasticPeriod.toFixed(2);
            else if (ct.indexOf("bounce") >= 0)
                curveStr = ct + ":" + root.curveAmplitude.toFixed(2) + "," + root.bouncesCount;
            return Easing.evaluate(x, curveStr);
        }
        const t = solveBezierX(cp1x, cp2x, x);
        return cubicBezier(cp1y, cp2y, t);
    }

    function yToCanvas(v: real, gh: real): real {
        return canvasPad + (1 - (v - yMin) / (yMax - yMin)) * gh;
    }

    function canvasToY(py: real, gh: real): real {
        if (gh <= 0)
            return 0.5;
        return yMax - (py - canvasPad) / gh * (yMax - yMin);
    }

    function xToCanvas(v: real, gw: real): real {
        return canvasPad + v * gw;
    }

    function canvasToX(px: real, gw: real): real {
        if (gw <= 0)
            return 0.5;
        return (px - canvasPad) / gw;
    }

    function curveLabel(): string {
        const ct = root.curveType;
        if (ct === "bezier")
            return "cubic-bezier(" + cp1x.toFixed(2) + ", " + cp1y.toFixed(2) + ", " + cp2x.toFixed(2) + ", " + cp2y.toFixed(2) + ")";

        if (_knownCurveTypes.indexOf(ct) >= 0) {
            const isElastic = (ct === "elastic-in" || ct === "elastic-out" || ct === "elastic-in-out");
            if (isElastic)
                return ct + "(" + root.curveAmplitude.toFixed(2) + ", " + root.elasticPeriod.toFixed(2) + ")";
            return ct + "(" + root.curveAmplitude.toFixed(2) + ", " + root.bouncesCount + ")";
        }
        return ct;
    }

    function replay(): void {
        curveCanvas.requestPaint();
        if (!root.previewEnabled)
            return;

        animTimer.stop();
        boxTrack.animBox.x = 0;
        replayDelay.restart();
    }

    onVisibleChanged: {
        if (!visible) {
            animTimer.stop();
            replayDelay.stop();
        } else if (root.previewEnabled) {
            replay();
        }
    }
    onPreviewEnabledChanged: {
        if (!previewEnabled) {
            animTimer.stop();
            replayDelay.stop();
            boxTrack.animBox.x = 0;
        }
    }

    Accessible.name: PlacementI18n.i18n("Animation easing curve editor")
    Accessible.role: Accessible.Graphic
    Accessible.description: PlacementI18n.i18n("Drag the control points to customize the animation curve. Click to replay the preview.")
    implicitHeight: layout.implicitHeight
    implicitWidth: 400
    onCurveChanged: {
        if (!dragArea.activeHandle) {
            parseCurve();
            curveCanvas.requestPaint();
            replay();
        }
    }
    Component.onCompleted: {
        parseCurve();
        curveCanvas.requestPaint();
        Qt.callLater(replay);
    }

    Timer {
        id: replayDelay

        interval: root._replayDelayMs
        onTriggered: {
            animTimer.elapsed = 0;
            animTimer.lastTime = Date.now();
            animTimer.start();
        }
    }

    Timer {
        id: animTimer

        property real elapsed: 0
        property real lastTime: 0

        interval: root._animTickMs
        repeat: true
        onTriggered: {
            const now = Date.now();
            elapsed += (now - lastTime);
            lastTime = now;
            const totalDuration = Math.max(root.animationDuration, 50);
            const progress = Math.min(elapsed / totalDuration, 1);
            const easedProgress = root.evaluateEasing(progress);
            const trackWidth = Math.max(0, boxTrack.animBox.parent.width - root.boxSize);
            boxTrack.animBox.x = Math.max(0, Math.min(trackWidth, easedProgress * trackWidth));
            if (progress >= 1) {
                boxTrack.animBox.x = trackWidth;
                animTimer.stop();
            }
        }
    }

    Column {
        id: layout

        width: parent.width
        spacing: Metrics.space6

        // Interactive curve canvas
        Rectangle {
            width: parent.width
            height: root.canvasHeight
            radius: Metrics.radiusControl
            color: Theme.field
            border.width: Metrics.lineWidth
            border.color: Theme.line

            Canvas {
                id: curveCanvas

                function drawHandle(ctx: var, cx: real, cy: real, active: bool): void {
                    ctx.beginPath();
                    ctx.arc(cx, cy, root.handleRadius, 0, 2 * Math.PI);
                    ctx.fillStyle = active ? Theme.accent.toString() : Theme.tint(Theme.accent, 0.65).toString();
                    ctx.fill();
                    ctx.strokeStyle = Theme.tint(Theme.ink, 0.85).toString();
                    ctx.lineWidth = active ? 2.5 : 1.5;
                    ctx.stroke();
                }

                anchors.fill: parent
                onPaint: {
                    const ctx = getContext("2d");
                    const w = width;
                    const h = height;
                    const pad = root.canvasPad;
                    const gw = w - pad * 2;
                    const gh = h - pad * 2;
                    ctx.clearRect(0, 0, w, h);
                    if (gw <= 0 || gh <= 0)
                        return;

                    const accentStr = Theme.accent.toString();
                    const gridStr = Theme.line.toString();
                    const yZero = root.yToCanvas(0, gh);
                    const yOne = root.yToCanvas(1, gh);

                    // Horizontal grid lines at 0.25 increments
                    ctx.strokeStyle = gridStr;
                    ctx.lineWidth = 0.75;
                    ctx.setLineDash([]);
                    for (let gy = 0; gy <= 4; ++gy) {
                        const py = root.yToCanvas(gy * 0.25, gh);
                        ctx.beginPath();
                        ctx.moveTo(pad, py);
                        ctx.lineTo(pad + gw, py);
                        ctx.stroke();
                    }
                    // Vertical grid lines at 0.2 increments
                    for (let gi = 0; gi <= 5; ++gi) {
                        const px = pad + (gi / 5) * gw;
                        ctx.beginPath();
                        ctx.moveTo(px, pad);
                        ctx.lineTo(px, pad + gh);
                        ctx.stroke();
                    }

                    // Reference lines at y=0 and y=1 (dashed)
                    ctx.strokeStyle = Theme.tint(Theme.text, 0.45).toString();
                    ctx.lineWidth = 1;
                    ctx.setLineDash([6, 4]);
                    ctx.beginPath();
                    ctx.moveTo(pad, yOne);
                    ctx.lineTo(pad + gw, yOne);
                    ctx.stroke();
                    ctx.beginPath();
                    ctx.moveTo(pad, yZero);
                    ctx.lineTo(pad + gw, yZero);
                    ctx.stroke();
                    ctx.setLineDash([]);

                    // Linear diagonal reference (P0 to P3)
                    ctx.strokeStyle = Theme.tint(Theme.muted, 0.25).toString();
                    ctx.lineWidth = 1;
                    ctx.beginPath();
                    ctx.moveTo(pad, yZero);
                    ctx.lineTo(pad + gw, yOne);
                    ctx.stroke();

                    if (root.isBezier) {
                        const p0x = pad;
                        const p0y = yZero;
                        const p3x = pad + gw;
                        const p3y = yOne;
                        const h1x = root.xToCanvas(root.cp1x, gw);
                        const h1y = root.yToCanvas(root.cp1y, gh);
                        const h2x = root.xToCanvas(root.cp2x, gw);
                        const h2y = root.yToCanvas(root.cp2y, gh);

                        // Handle connection lines (dashed): P0->P1 and P3->P2
                        ctx.strokeStyle = Theme.tint(Theme.accent, 0.5).toString();
                        ctx.lineWidth = 1.5;
                        ctx.setLineDash([4, 3]);
                        ctx.beginPath();
                        ctx.moveTo(p0x, p0y);
                        ctx.lineTo(h1x, h1y);
                        ctx.stroke();
                        ctx.beginPath();
                        ctx.moveTo(p3x, p3y);
                        ctx.lineTo(h2x, h2y);
                        ctx.stroke();
                        ctx.setLineDash([]);

                        // Cubic bezier curve
                        ctx.strokeStyle = accentStr;
                        ctx.lineWidth = 2;
                        ctx.beginPath();
                        ctx.moveTo(p0x, p0y);
                        ctx.bezierCurveTo(h1x, h1y, h2x, h2y, p3x, p3y);
                        ctx.stroke();

                        drawHandle(ctx, h1x, h1y, dragArea.activeHandle === 1);
                        drawHandle(ctx, h2x, h2y, dragArea.activeHandle === 2);

                        // Anchor dots at P0 and P3
                        ctx.fillStyle = Theme.muted.toString();
                        ctx.beginPath();
                        ctx.arc(p0x, p0y, 3, 0, 2 * Math.PI);
                        ctx.fill();
                        ctx.beginPath();
                        ctx.arc(p3x, p3y, 3, 0, 2 * Math.PI);
                        ctx.fill();
                    } else {
                        // Non-bezier: polyline sampled from evaluateEasing
                        const nSamples = 200;
                        ctx.strokeStyle = accentStr;
                        ctx.lineWidth = 2;
                        ctx.beginPath();
                        for (let si = 0; si <= nSamples; ++si) {
                            const sx = si / nSamples;
                            const sy = root.evaluateEasing(sx);
                            const px = root.xToCanvas(sx, gw);
                            const py = root.yToCanvas(sy, gh);
                            if (si === 0)
                                ctx.moveTo(px, py);
                            else
                                ctx.lineTo(px, py);
                        }
                        ctx.stroke();

                        // Anchor dots at endpoints
                        ctx.fillStyle = Theme.muted.toString();
                        ctx.beginPath();
                        ctx.arc(pad, yZero, 3, 0, 2 * Math.PI);
                        ctx.fill();
                        ctx.beginPath();
                        ctx.arc(pad + gw, yOne, 3, 0, 2 * Math.PI);
                        ctx.fill();
                    }

                    // Axis labels
                    ctx.fillStyle = Theme.muted.toString();
                    ctx.font = Metrics.textCaption + "px \"" + Metrics.fontMono + "\"";
                    ctx.textAlign = "right";
                    ctx.fillText("1", pad - 4, yOne + 4);
                    ctx.fillText("0", pad - 4, yZero + 4);
                }
            }

            Connections {
                target: Theme

                function onAccentChanged() {
                    curveCanvas.requestPaint();
                }

                function onDarkChanged() {
                    curveCanvas.requestPaint();
                }

                function onLineChanged() {
                    curveCanvas.requestPaint();
                }

                function onMutedChanged() {
                    curveCanvas.requestPaint();
                }
            }

            MouseArea {
                id: dragArea

                // 0 = none, 1 = P1, 2 = P2
                property int activeHandle: 0
                property int hoveredHandle: 0
                property bool dragStarted: false
                property point pressPos: Qt.point(0, 0)

                function handleDist(mx: real, my: real, cpx: real, cpy: real): real {
                    const gw = curveCanvas.width - root.canvasPad * 2;
                    const gh = curveCanvas.height - root.canvasPad * 2;
                    if (gw <= 0 || gh <= 0)
                        return Infinity;
                    const hx = root.xToCanvas(cpx, gw);
                    const hy = root.yToCanvas(cpy, gh);
                    return Math.sqrt((mx - hx) * (mx - hx) + (my - hy) * (my - hy));
                }

                function nearestHandle(mx: real, my: real): int {
                    if (!root.isBezier)
                        return 0;
                    const d1 = handleDist(mx, my, root.cp1x, root.cp1y);
                    const d2 = handleDist(mx, my, root.cp2x, root.cp2y);
                    const hitRadius = root.handleHitRadius;
                    if (d1 <= hitRadius && d1 <= d2)
                        return 1;
                    if (d2 <= hitRadius)
                        return 2;
                    return 0;
                }

                objectName: "easingDragArea"
                Accessible.name: PlacementI18n.i18n("Drag to adjust easing curve control points")
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                cursorShape: root.isBezier ? (activeHandle ? Qt.ClosedHandCursor : (hoveredHandle ? Qt.OpenHandCursor : Qt.ArrowCursor)) : Qt.PointingHandCursor
                onPositionChanged: mouse => {
                    if (activeHandle) {
                        if (!dragStarted) {
                            const dist = Math.sqrt(Math.pow(mouse.x - pressPos.x, 2) + Math.pow(mouse.y - pressPos.y, 2));
                            if (dist > 2)
                                dragStarted = true;
                        }
                        if (dragStarted) {
                            const gw = curveCanvas.width - root.canvasPad * 2;
                            const gh = curveCanvas.height - root.canvasPad * 2;
                            if (gw <= 0 || gh <= 0)
                                return;

                            const nx = Math.max(0, Math.min(1, root.canvasToX(mouse.x, gw)));
                            const ny = Math.max(root.yMin, Math.min(root.yMax, root.canvasToY(mouse.y, gh)));
                            if (activeHandle === 1) {
                                root.cp1x = nx;
                                root.cp1y = ny;
                            } else {
                                root.cp2x = nx;
                                root.cp2y = ny;
                            }
                            curveCanvas.requestPaint();
                        }
                    } else {
                        hoveredHandle = nearestHandle(mouse.x, mouse.y);
                    }
                }
                onPressed: mouse => {
                    pressPos = Qt.point(mouse.x, mouse.y);
                    dragStarted = false;
                    activeHandle = nearestHandle(mouse.x, mouse.y);
                }
                onReleased: {
                    if (activeHandle) {
                        activeHandle = 0;
                        root.replay();
                        if (dragStarted) {
                            root.cp1x = Math.round(root.cp1x * 100) / 100;
                            root.cp1y = Math.round(root.cp1y * 100) / 100;
                            root.cp2x = Math.round(root.cp2x * 100) / 100;
                            root.cp2y = Math.round(root.cp2y * 100) / 100;
                            const formatted = root.formatCurve();
                            if (formatted !== root.curve)
                                root.curveEdited(formatted);
                        }
                    }
                }
                onCanceled: {
                    activeHandle = 0;
                    dragStarted = false;
                }
                onClicked: {
                    if (!dragStarted)
                        root.replay();
                }

                HoverTip {
                    objectName: "easingPreviewTip"
                    text: root.isBezier ? PlacementI18n.i18n("Drag control points to customize the animation curve. Click to replay.") : PlacementI18n.i18n("Click to replay the animation preview.")
                    shown: dragArea.containsMouse && !dragArea.pressed
                }
            }
        }

        // Curve value display
        Text {
            width: parent.width
            text: root.curveLabel()
            textFormat: Text.PlainText
            font.family: Metrics.fontMono
            font.pixelSize: Metrics.textLabel
            font.weight: Metrics.weightBody
            color: Theme.muted
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
        }

        // Animated box track
        AnimatedBoxTrack {
            id: boxTrack

            width: parent.width
            height: root.boxTrackHeight
            boxSize: root.boxSize
        }
    }
}
