// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Overlay animation events: the transient popups invoked by user action (zone
// selector, layout picker, snap assist), each with a show and hide leg. "All
// Overlays" is the `popup` cascade parent. All rows are the appearance
// contract; the shader picker is filtered accordingly.
//
// Card list is viewport-virtualized by AnimationEventCardList.
AnimationEventCardList {
    Accessible.name: PlacementI18n.i18n("Overlay animation events")
    headerText: PlacementI18n.i18n("Animations for overlays like the zone selector and snap assist. “All Overlays” is the default. Each event can override it.")
    eventModel: [
        {
            "eventPath": "popup",
            "eventLabel": PlacementI18n.i18n("All Overlays"),
            "isParentNode": true
        },
        {
            "eventPath": "popup.zoneSelector.show",
            "eventLabel": PlacementI18n.i18n("Zone Selector Shown"),
            "isParentNode": false
        },
        {
            "eventPath": "popup.zoneSelector.hide",
            "eventLabel": PlacementI18n.i18n("Zone Selector Hidden"),
            "isParentNode": false
        },
        {
            "eventPath": "popup.layoutPicker.show",
            "eventLabel": PlacementI18n.i18n("Layout Picker Shown"),
            "isParentNode": false
        },
        {
            "eventPath": "popup.layoutPicker.hide",
            "eventLabel": PlacementI18n.i18n("Layout Picker Hidden"),
            "isParentNode": false
        },
        {
            "eventPath": "popup.snapAssist.show",
            "eventLabel": PlacementI18n.i18n("Snap Assist Shown"),
            "isParentNode": false
        },
        {
            "eventPath": "popup.snapAssist.hide",
            "eventLabel": PlacementI18n.i18n("Snap Assist Hidden"),
            "isParentNode": false
        },
        {
            "eventPath": "popup.cheatsheet.show",
            "eventLabel": PlacementI18n.i18n("Shortcut Cheatsheet Shown"),
            "isParentNode": false
        },
        {
            "eventPath": "popup.cheatsheet.hide",
            "eventLabel": PlacementI18n.i18n("Shortcut Cheatsheet Hidden"),
            "isParentNode": false
        }
    ]
}
