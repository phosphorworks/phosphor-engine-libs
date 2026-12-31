// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design

// An IconButton that shows its name in a tooltip, because the button draws only an icon.
//
// Set `tip` when the name does not tell the full effect of the action, for example that other
// places also change. A screen reader then reads it after the name.
IconButton {
    id: control

    property string tip: text

    Accessible.description: tip === text ? "" : tip

    HoverTip {
        text: control.tip
        shown: control.hovered || control.visualFocus
    }
}
