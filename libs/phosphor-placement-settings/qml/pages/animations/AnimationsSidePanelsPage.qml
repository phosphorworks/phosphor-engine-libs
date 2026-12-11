// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Side panels animation page: the `panel.*` resolver subtree (the
// resolver path keeps the historical name). Covers in-app side surfaces
// that slide in from an edge (settings nav rail, editor property panel).
// Slide is size/translate motion; fade is opacity. Renamed from "Panels"
// to disambiguate from system panels (Plasma taskbar, etc.) which we do
// not animate. Transient overlays (zone selector, layout picker, snap
// assist) live under `popup.*` and have their own dedicated Overlays page.
//
// Card list is viewport-virtualized by AnimationEventCardList.
AnimationEventCardList {
    Accessible.name: PlacementI18n.i18n("Side panel animation events")
    headerText: PlacementI18n.i18n("Animations for side panels that slide in from an edge. “All Side Panels” is the default. Each event can override it.")
    eventModel: [
        {
            "eventPath": "panel",
            "eventLabel": PlacementI18n.i18n("All Side Panels"),
            "isParentNode": true
        },
        {
            "eventPath": "panel.slideIn",
            "eventLabel": PlacementI18n.i18n("Slide In"),
            "isParentNode": false
        },
        {
            "eventPath": "panel.slideOut",
            "eventLabel": PlacementI18n.i18n("Slide Out"),
            "isParentNode": false
        },
        {
            "eventPath": "panel.fadeIn",
            "eventLabel": PlacementI18n.i18n("Fade In"),
            "isParentNode": false
        },
        {
            "eventPath": "panel.fadeOut",
            "eventLabel": PlacementI18n.i18n("Fade Out"),
            "isParentNode": false
        }
    ]
}
