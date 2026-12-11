// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings
import org.phosphor.control

// A WideComboBox bound to one setting with choices of a ConfigPage, by its
// anchor. The options come from controller.options(anchor), which reads the
// choices of the key from the schema and the words from the label table.
//
// For a per-monitor setting, give the PerScreenOverrideHelper of the card as
// scopeHelper and the key of the per-screen override as overrideKey, as for
// ConfigSpinBox.
//
// For a key whose global setter is hand-written, because it clamps or writes
// more than one key, give that setter as `setter`. The control then writes
// the global value through it, not through controller.values.
WideComboBox {
    id: root

    required property QtObject controller
    required property string anchor
    property QtObject scopeHelper: null
    property string overrideKey: ""
    property var setter: null

    textRole: "text"
    valueRole: "value"
    model: root.controller.options(root.anchor)
    storedValue: root.scopeHelper ? root.scopeHelper.value(root.anchor, root.overrideKey) : root.controller.values[root.anchor]
    onActivated: {
        if (root.scopeHelper)
            root.scopeHelper.write(root.anchor, root.overrideKey, root.currentValue, root.setter);
        else if (root.setter)
            root.setter(root.currentValue);
        else
            root.controller.values[root.anchor] = root.currentValue;
    }
}
