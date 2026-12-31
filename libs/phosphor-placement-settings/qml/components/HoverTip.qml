// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style

// The tooltip of an item. A long text wraps. An empty text shows no tooltip.
//
//   HoverTip { text: control.tip; shown: control.hovered }
Style.ToolTip {
    id: tip

    property bool shown: false

    readonly property real _maximum: {
        const window = tip.parent?.Window.window ?? null;
        return window ? Math.min(Metrics.sidePanelWidth, window.width - 2 * Metrics.space16) : Metrics.sidePanelWidth;
    }

    objectName: "hoverTip"
    x: parent ? (parent.width - width) / 2 : 0
    width: Math.min(implicitWidth, _maximum)
    visible: shown && text !== ""
    delay: 500
}
