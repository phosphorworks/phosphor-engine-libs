// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// OSD animation events: the `osd.*` resolver subtree (both LayoutOsd and
// NavigationOsd modes). "All OSDs" is the parent-node cascade whose override
// applies to `osd.show` and `osd.hide` via ShaderProfileTree walk-up. Those two
// carry the appearance shader contract, so their rows show the (filtered) shader
// picker. `osd.pop` is the scale-pop leg the SurfaceAnimator plays as the OSD
// appears; it has its own curve, tuned independently of the show fade, and is
// timing-only (not shader-driven), so its row shows just the timing controls.
//
// Card list is viewport-virtualized by AnimationEventCardList.
AnimationEventCardList {
    Accessible.name: PlacementI18n.i18n("OSD animation events")
    headerText: PlacementI18n.i18n("Animations for on-screen displays. “All OSDs” is the default. Each event can override it.")
    eventModel: [
        {
            "eventPath": "osd",
            "eventLabel": PlacementI18n.i18n("All OSDs"),
            "isParentNode": true
        },
        {
            "eventPath": "osd.show",
            "eventLabel": PlacementI18n.i18n("Shown"),
            "isParentNode": false
        },
        {
            "eventPath": "osd.pop",
            "eventLabel": PlacementI18n.i18n("Emphasized"),
            "isParentNode": false
        },
        {
            "eventPath": "osd.hide",
            "eventLabel": PlacementI18n.i18n("Hidden"),
            "isParentNode": false
        }
    ]
}
