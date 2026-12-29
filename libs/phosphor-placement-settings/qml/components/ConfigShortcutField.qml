// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.control
import org.phosphor.placementsettings

// A SettingsShortcutField bound to one shortcut setting of a
// ConfigPageController, by its anchor. The placeholder is the default of the
// key, so the field cannot show a default that a reset does not apply.
SettingsShortcutField {
    id: root

    required property QtObject controller
    required property string anchor

    shortcuts: root.controller.parts.shortcuts

    keySequence: root.controller.values[root.anchor]
    placeholderText: root.controller.meta(root.anchor).defaultValue
    onKeySequenceModified: seq => {
        root.controller.values[root.anchor] = seq;
    }
}
