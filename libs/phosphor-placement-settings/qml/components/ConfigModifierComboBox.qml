// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

// A ModifierComboBox bound to one modifier setting of a ConfigPageController,
// by its anchor.
ModifierComboBox {
    id: root

    required property QtObject controller
    required property string anchor

    modifierValue: root.controller.values[root.anchor]
    onModifierSelected: value => {
        root.controller.values[root.anchor] = value;
    }
}
