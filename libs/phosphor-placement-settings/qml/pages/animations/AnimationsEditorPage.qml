// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Layout-editor zone-manipulation animations. They play only inside the
// layout editor (fill-preview, snap-resize-preview). The snapping of windows
// at run time belongs to the compositor, and this page does not control it.
//
// Card list is viewport-virtualized by AnimationEventCardList.
AnimationEventCardList {
    Accessible.name: PlacementI18n.i18n("Layout editor animation events")
    headerText: PlacementI18n.i18n("Animations inside the layout editor. “All Editor Events” is the default. Each event can override it.")
    eventModel: [
        {
            "eventPath": "editor",
            "eventLabel": PlacementI18n.i18n("All Editor Events"),
            "isParentNode": true
        },
        {
            "eventPath": "editor.snapIn",
            "eventLabel": PlacementI18n.i18n("Snap Into Zone (Fill Preview)"),
            "isParentNode": false
        },
        {
            "eventPath": "editor.snapOut",
            "eventLabel": PlacementI18n.i18n("Snap Out of Zone"),
            "isParentNode": false
        },
        {
            "eventPath": "editor.snapResize",
            "eventLabel": PlacementI18n.i18n("Snap Resize (Drag Preview)"),
            "isParentNode": false
        }
    ]
}
