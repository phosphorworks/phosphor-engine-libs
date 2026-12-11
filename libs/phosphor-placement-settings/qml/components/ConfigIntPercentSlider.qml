// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings
import org.phosphor.control

// A SettingsSlider bound to one integer setting of a ConfigPageController that
// holds whole percent, by its anchor. The range comes from the schema of the
// key. ConfigPercentSlider is the twin for a setting that holds a fraction.
SettingsSlider {
    id: root

    required property QtObject controller
    required property string anchor
    readonly property var meta: root.controller.meta(root.anchor)

    from: root.meta.minimum
    to: root.meta.maximum
    stepSize: 1
    value: root.controller.values[root.anchor]
    formatValue: function (v) {
        return PlacementI18n.i18nc("a whole-number percentage", "%1%", Math.round(v));
    }
    onMoved: value => {
        root.controller.values[root.anchor] = Math.round(value);
    }
}
