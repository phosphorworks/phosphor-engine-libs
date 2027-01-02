// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings

// A small picture of a curve as text, for a row.
CurveEditor {
    id: root

    required property string curve

    readonly property var _spring: Curves.isSpring(root.curve) ? Curves.parseSpring(root.curve) : null
    readonly property real _seconds: root._spring ? Curves.springSettleTime(root._spring.omega, root._spring.zeta) : 0

    width: 60
    height: 32
    plain: true
    Accessible.role: Accessible.Graphic
    low: -0.3
    high: 1.4
    // The function keeps the curve that it was made for. It can run while the curve of the row changes.
    samples: {
        const curve = root.curve;
        const spring = root._spring;
        const seconds = root._seconds;
        return spring ? time => Curves.springAt(spring.omega, spring.zeta, time * seconds) : time => Curves.easingAt(curve, time);
    }
}
