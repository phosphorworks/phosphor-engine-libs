// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings
import org.phosphor.control

// A SettingsSpinBox bound to one integer setting of a ConfigPageController,
// by its anchor. The range comes from the schema of the key.
//
// For a per-monitor setting, give the PerScreenOverrideHelper of the card as
// scopeHelper and the key of the per-screen override as overrideKey. The spin
// box then shows and writes the override of the screen in scope.
SettingsSpinBox {
    id: root

    required property QtObject controller
    required property string anchor
    property QtObject scopeHelper: null
    property string overrideKey: ""
    readonly property var meta: root.controller.meta(root.anchor)

    from: root.meta.minimum
    to: root.meta.maximum
    onValueModified: value => {
        if (root.scopeHelper)
            root.scopeHelper.write(root.anchor, root.overrideKey, value);
        else
            root.controller.values[root.anchor] = value;
    }

    // A guarded Binding, not a plain `value:` binding: the control echoes
    // each edit back into its own value, which would destroy a plain binding
    // after the first edit and strand every later change from the config.
    Binding on value {
        value: root.scopeHelper ? root.scopeHelper.value(root.anchor, root.overrideKey) : root.controller.values[root.anchor]
        when: !root.editing
        restoreMode: Binding.RestoreNone
    }
}
