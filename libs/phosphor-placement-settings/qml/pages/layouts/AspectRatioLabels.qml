// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma Singleton

import QtQuick
import org.phosphor.placementsettings

// The localized label of each aspect-ratio class of a layout, by its
// canonical key. The labels are bindings, so they follow a change of the
// language.
QtObject {
    readonly property var labels: ({
            "any": PlacementI18n.i18n("All Monitors"),
            "standard": PlacementI18n.i18n("Standard (16:9)"),
            "ultrawide": PlacementI18n.i18n("Ultrawide (21:9)"),
            "super-ultrawide": PlacementI18n.i18n("Super-Ultrawide (32:9)"),
            "portrait": PlacementI18n.i18n("Portrait (9:16)")
        })

    /// The label of @p key, or the "All Monitors" label for an unknown key.
    function label(key: string): string {
        return labels[key] !== undefined ? labels[key] : labels["any"];
    }
}
