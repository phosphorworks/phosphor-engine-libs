// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// The help of a TriggerList that reads a trigger: what the user can press, and the error for a mouse
// button that a trigger cannot have. It is a child of the list. The page calls refuse() for such a button.
Item {
    id: hints

    required property bool capturing

    function refuse(): void {
        refusal.open();
        refusalTimer.restart();
    }

    anchors.fill: parent
    onCapturingChanged: if (!capturing)
        refusal.close()

    HoverTip {
        objectName: "triggerCaptureTip"
        delay: 0
        shown: hints.capturing && !refusal.visible
        text: PlacementI18n.i18n("Press modifier(s) or a mouse button. Escape to cancel.")
    }

    ListPopup {
        id: refusal

        objectName: "triggerCaptureRefusal"
        // The list is at the right edge of its row.
        x: hints.width - width
        y: hints.height + Metrics.space4
        // The capture keeps the keyboard.
        keys: false
        message: PlacementI18n.i18n("That mouse button is not supported. Buttons up to Extra 5 can be captured.")
    }

    Timer {
        id: refusalTimer

        interval: 4000
        onTriggered: refusal.close()
    }
}
