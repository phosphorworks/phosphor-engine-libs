// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/EasingCurve.js" as Easing
import "../../js/SpringPhysics.js" as Spring
import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Small read-only curve preview (~80x48px) for inline display in event cards.
 *
 * Renders a bezier curve or spring oscillation waveform. Clickable to open the
 * full CurveEditorDialog.
 *
 * Spring inputs are (omega, zeta) per `PhosphorAnimation::Spring`. The shared
 * SpringPhysics.js takes (stiffness, dampingRatio) where stiffness == ω², so
 * the call sites pass `omega * omega` for stiffness. A small fixed
 * `_settleEpsilon` is used internally for settle-time estimation. The
 * thumbnail doesn't expose epsilon as a knob.
 */
Rectangle {
    id: root

    required property string curve
    required property int timingMode
    property real omega: 12 ///< Snappy default (rad/s)
    property real zeta: 1 ///< Critically damped default
    // Settle threshold for visual settle-time estimation. Not user-tunable
    // here, because the surrounding UI sets duration explicitly when it matters.
    readonly property real _settleEpsilon: 0.005

    signal clicked

    implicitWidth: 80
    implicitHeight: 48
    radius: Metrics.radiusInner
    color: hoverArea.containsMouse ? Theme.track : Theme.field
    border.color: root.activeFocus ? Theme.focus : (hoverArea.containsMouse ? Theme.accent : Theme.line)
    border.width: root.activeFocus ? Metrics.focusWidth : Metrics.lineWidth
    Accessible.name: PlacementI18n.i18n("Curve preview")
    Accessible.role: Accessible.Button
    Accessible.focusable: true
    activeFocusOnTab: true
    Keys.onReturnPressed: event => {
        event.accepted = true;
        if (!event.isAutoRepeat)
            root.clicked();
    }
    Keys.onEnterPressed: event => {
        event.accepted = true;
        if (!event.isAutoRepeat)
            root.clicked();
    }
    Keys.onSpacePressed: event => {
        event.accepted = true;
        if (!event.isAutoRepeat)
            root.clicked();
    }
    Component.onCompleted: canvas.repaintCurve()
    onCurveChanged: canvas.repaintCurve()
    onTimingModeChanged: canvas.repaintCurve()
    onOmegaChanged: canvas.repaintCurve()
    onZetaChanged: canvas.repaintCurve()

    Canvas {
        id: canvas

        property string _strokeColor: ""

        function repaintCurve(): void {
            _strokeColor = Theme.accent.toString();
            requestPaint();
        }

        function evaluateEasing(t: real, curveStr: string): real {
            return Easing.evaluate(t, curveStr);
        }

        anchors.fill: parent
        anchors.margins: Metrics.space4
        onPaint: {
            const ctx = getContext("2d");
            ctx.clearRect(0, 0, width, height);
            if (!_strokeColor)
                return;

            const w = width;
            const h = height;
            const pad = Metrics.space2;
            const drawW = w - 2 * pad;
            const drawH = h - 2 * pad;
            if (drawW <= 0 || drawH <= 0)
                return;

            if (root.timingMode === CurvePresets.timingModeEasing) {
                const steps = 60;
                let yMin = 0;
                let yMax = 1;
                const samples = [];
                for (let s = 0; s <= steps; ++s) {
                    const sv = evaluateEasing(s / steps, root.curve);
                    samples.push(sv);
                    if (sv < yMin)
                        yMin = sv;
                    if (sv > yMax)
                        yMax = sv;
                }
                let yRange = Math.max(yMax - yMin, 0.01);
                yMin -= yRange * 0.08;
                yMax += yRange * 0.08;
                yRange = yMax - yMin;
                ctx.strokeStyle = _strokeColor;
                ctx.lineWidth = 1.5;
                ctx.beginPath();
                for (let i = 0; i <= steps; ++i) {
                    const px = pad + (i / steps) * drawW;
                    const py = pad + drawH - ((samples[i] - yMin) / yRange) * drawH;
                    if (i === 0)
                        ctx.moveTo(px, py);
                    else
                        ctx.lineTo(px, py);
                }
                ctx.stroke();
            } else {
                const spSteps = 60;
                let spMin = 0;
                let spMax = 1;
                const spSamples = [];
                const stiffness = root.omega * root.omega;
                const settleTime = Spring.estimateSettleTime(stiffness, root.zeta, root._settleEpsilon);
                const maxTime = Math.max(settleTime * 1.3, 0.3);
                for (let si = 0; si <= spSteps; ++si) {
                    const t = (si / spSteps) * maxTime;
                    const sy = Spring.evaluate(t, stiffness, root.zeta, 0);
                    spSamples.push(sy);
                    if (sy < spMin)
                        spMin = sy;
                    if (sy > spMax)
                        spMax = sy;
                }
                let spRange = Math.max(spMax - spMin, 0.01);
                spMin -= spRange * 0.08;
                spMax += spRange * 0.08;
                spRange = spMax - spMin;
                ctx.strokeStyle = _strokeColor;
                ctx.lineWidth = 1.5;
                ctx.beginPath();
                for (let sj = 0; sj <= spSteps; ++sj) {
                    const spx = pad + (sj / spSteps) * drawW;
                    const spy = pad + drawH - ((spSamples[sj] - spMin) / spRange) * drawH;
                    if (sj === 0)
                        ctx.moveTo(spx, spy);
                    else
                        ctx.lineTo(spx, spy);
                }
                ctx.stroke();
            }
        }

        Connections {
            target: Theme

            function onAccentChanged() {
                canvas.repaintCurve();
            }

            function onDarkChanged() {
                canvas.repaintCurve();
            }
        }
    }

    MouseArea {
        id: hoverArea

        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            root.forceActiveFocus();
            root.clicked();
        }
    }
}
