// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Settings
import org.phosphor.placementsettings

// The shared curve dialog with the curves that the user saved. `animations` is the
// AnimationsPageController, which has these curves and the limits of a spring.
CurveDialog {
    id: root

    function _readPresets(): void {
        root.userPresets = root.animations?.userPresets() ?? [];
    }

    // Each event card has such a dialog, and a read of the curves reads files.
    onVisibleChanged: {
        if (root.visible)
            root._readPresets();
    }

    Connections {
        target: root.visible ? root.animations : null

        function onUserPresetsChanged() {
            root._readPresets();
        }
    }
}
