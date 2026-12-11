// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings
import org.phosphor.control

// A SettingsSlider for a fraction setting of a ConfigPageController, shown in
// whole percent. The range comes from the schema of the key. Percent units,
// not the stored fraction: a step of 1/100 lands on values like
// 0.35000000000000003, which never compare equal to a saved 0.35.
//
// For a per-monitor setting, give the PerScreenOverrideHelper of the card as
// scopeHelper and the key of the per-screen override as overrideKey, as for
// ConfigSpinBox.
SettingsSlider {
    id: root

    required property QtObject controller
    required property string anchor
    property QtObject scopeHelper: null
    property string overrideKey: ""
    readonly property var meta: root.controller.meta(root.anchor)

    from: Math.round(root.meta.minimum * 100)
    to: Math.round(root.meta.maximum * 100)
    stepSize: 1
    tickMarkStepSize: 10
    value: Math.round((root.scopeHelper ? root.scopeHelper.value(root.anchor, root.overrideKey) : root.controller.values[root.anchor]) * 100)
    formatValue: function (v) {
        return PlacementI18n.i18nc("a whole-number percentage", "%1%", Math.round(v));
    }
    onMoved: value => {
        const fraction = Math.round(value) / 100;
        if (root.scopeHelper)
            root.scopeHelper.write(root.anchor, root.overrideKey, fraction);
        else
            root.controller.values[root.anchor] = fraction;
    }
}
