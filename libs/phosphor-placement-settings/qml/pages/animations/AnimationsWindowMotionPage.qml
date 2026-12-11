// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Window MOVEMENT events (a window changing geometry, cross-faded from its old
// rect to its new one: placed, released, layout switch). The window
// APPEARANCE events (open/close/...) live on the Transitions → Windows page
// under their own window.appearance parent.
//
// "All Windows" is the real window.movement cascade parent: its shader + timing
// apply to the movement leaves by inheritance, an individual override shadows
// it, and clearing a child re-inherits. Independent of the appearance page's
// "All" (a sibling under `window`, not an ancestor).
// `window.movement.move` lives on its own Window Dragging page: the held
// interactive drag is its own opt-in shader class (`move`) and takes no
// inherited shader, so a row here under "All Windows" would misrepresent the
// cascade (see AnimationsWindowDraggingPage.qml). There are no resize rows:
// the interactive-resize and snapResize events were dropped from the taxonomy
// (held resizes have nothing to animate; discrete resizes are the placed /
// released / layout-switch events). There is no separate maximize row: a
// window maximizing is placed into the maximize area and restoring is
// released from it, on the same two events every placement mode uses.
//
// Card list is viewport-virtualized by AnimationEventCardList.
AnimationEventCardList {
    Accessible.name: PlacementI18n.i18n("Window movement animation events")
    headerText: PlacementI18n.i18n("Animations for windows being placed, released and rearranged, including maximizing. “All Windows” is the default. Each event can override it.")
    eventModel: [
        {
            "eventPath": "window.movement",
            "eventLabel": PlacementI18n.i18n("All Windows"),
            "isParentNode": true
        },
        {
            "eventPath": "window.movement.placeIn",
            "eventLabel": PlacementI18n.i18n("Placed"),
            "isParentNode": false
        },
        {
            "eventPath": "window.movement.placeOut",
            "eventLabel": PlacementI18n.i18n("Released"),
            "isParentNode": false
        },
        {
            "eventPath": "window.movement.layoutSwitch",
            "eventLabel": PlacementI18n.i18n("Layout Switched"),
            "isParentNode": false
        }
    ]
}
