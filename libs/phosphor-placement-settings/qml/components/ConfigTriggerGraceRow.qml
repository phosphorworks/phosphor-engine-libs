// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

// A TriggerGraceRow bound to one release grace setting of a
// ConfigPageController, by its anchor. The anchor is the searchAnchor of the
// row unless the host gives another one. The range comes from the schema of
// the key.
TriggerGraceRow {
    id: root

    required property QtObject controller
    property string anchor: root.searchAnchor
    readonly property var meta: root.controller.meta(root.anchor)

    minMs: root.meta.minimum
    maxMs: root.meta.maximum
    graceMs: root.controller.values[root.anchor]
    onGraceModified: value => {
        root.controller.values[root.anchor] = value;
    }
}
