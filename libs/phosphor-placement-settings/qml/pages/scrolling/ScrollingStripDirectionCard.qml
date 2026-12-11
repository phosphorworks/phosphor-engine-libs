// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The Strip direction card, hosting the one row of the axis
 * sub-domain of the per-screen scrolling map. It sits above the Focus and
 * view card, which used to carry the row app-wide; the row moved out so it
 * could take a per-monitor scope chip without the chip appearing to govern
 * the app-wide rows around it.
 *
 * The chip scopes to the "axis" section of the scrolling overrides, the
 * complement of the New columns card's "sizing" chip on the Columns page —
 * the two share one per-screen entry, and the split keeps either card's
 * reset off the other's override.
 * The SetScrollStripAxis context rule layers over whatever this card
 * resolves, per screen, desktop, or activity.
 */
ScopedSettingsCard {
    id: stripDirectionCard

    /// The ConfigPage of the host page (Scrolling > Window or the simple
    /// Scrolling page), with the anchor `stripAxis` and the parts `scope`
    /// and `overrides` (the scrolling overrides).
    required property QtObject controller

    headerText: PlacementI18n.i18n("Strip direction")
    searchAnchor: "stripDirection"
    collapsible: true
    scope: stripDirectionCard.controller.parts.scope
    scopeOverrides: stripDirectionCard.controller.parts.overrides
    scopeSection: "axis"

    PerScreenOverrideHelper {
        id: psHelper

        controller: stripDirectionCard.controller
        // Shared app-wide scope — a monitor picked on any per-monitor page
        // stays picked here.
        scope: stripDirectionCard.controller.parts.scope
        overrides: stripDirectionCard.controller.parts.overrides
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18nc("row inside the Strip direction card", "Direction")
            searchAnchor: "stripAxis"
            description: PlacementI18n.i18nc("the words Match the screen shape, Side to side, and Top to bottom must match the option labels shown in the picker beside this text", "Which way the strip runs. Match the screen shape runs it top to bottom when the usable area is taller than it is wide, and side to side otherwise. Columns still divide across the strip whichever way it runs.")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Strip direction")
                controller: stripDirectionCard.controller
                anchor: "stripAxis"
                scopeHelper: psHelper
                overrideKey: "StripAxis"
            }
        }
    }
}
