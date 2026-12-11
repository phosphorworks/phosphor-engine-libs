// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings
import org.phosphor.control

// A SettingsSwitch bound to one setting of a ConfigPageController, by its
// anchor. The controller's values map holds the value, and a toggle writes it
// back.
SettingsSwitch {
    id: root

    required property QtObject controller
    required property string anchor

    checked: root.controller.values[root.anchor]
    onToggled: newValue => {
        root.controller.values[root.anchor] = newValue;
    }
}
