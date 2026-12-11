// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Widget animation events. Viewport-virtualized via AnimationEventCardList
// (only visible AnimationEventCards build) — see that component.
AnimationEventCardList {
    Accessible.name: PlacementI18n.i18n("Widget animation events")
    headerText: PlacementI18n.i18n("Animations for widget interactions. “All Widget Events” is the default. Each event can override it.")
    eventModel: [
        {
            "eventPath": "widget",
            "eventLabel": PlacementI18n.i18n("All Widget Events"),
            "isParentNode": true
        },
        {
            "eventPath": "widget.hover",
            "eventLabel": PlacementI18n.i18n("Hover"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.press",
            "eventLabel": PlacementI18n.i18n("Press"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.toggleOn",
            "eventLabel": PlacementI18n.i18n("Toggle On"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.toggleOff",
            "eventLabel": PlacementI18n.i18n("Toggle Off"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.badgeShow",
            "eventLabel": PlacementI18n.i18n("Show (badge)"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.badgeHide",
            "eventLabel": PlacementI18n.i18n("Hide (badge)"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.badgePulse",
            "eventLabel": PlacementI18n.i18n("Pulse (badge)"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.tint",
            "eventLabel": PlacementI18n.i18n("Tint"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.dim",
            "eventLabel": PlacementI18n.i18n("Dim"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.fadeIn",
            "eventLabel": PlacementI18n.i18n("Fade In"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.fadeOut",
            "eventLabel": PlacementI18n.i18n("Fade Out"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.reorder",
            "eventLabel": PlacementI18n.i18n("Reorder"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.accordionExpand",
            "eventLabel": PlacementI18n.i18n("Expand (accordion)"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.accordionCollapse",
            "eventLabel": PlacementI18n.i18n("Collapse (accordion)"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.progress",
            "eventLabel": PlacementI18n.i18n("Progress"),
            "isParentNode": false
        },
        // Zone-rect widget. Embedded across the runtime overlay, settings
        // dialogs, layout thumbnails, the new-layout dialog, shared
        // previews. The animation lives with the widget; the surface
        // hosting it is incidental.
        {
            "eventPath": "widget.zoneHighlight",
            "eventLabel": PlacementI18n.i18n("Zone Highlight"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.zoneHighlight.pop",
            "eventLabel": PlacementI18n.i18n("Zone Highlight: Pop"),
            "isParentNode": false
        },
        {
            "eventPath": "widget.zoneHighlight.border",
            "eventLabel": PlacementI18n.i18n("Zone Highlight: Border"),
            "isParentNode": false
        },
        // One-shot flash on the main zone-overlay surface when the active
        // layout switches mid-drag.
        {
            "eventPath": "widget.zoneOverlayFlash",
            "eventLabel": PlacementI18n.i18n("Zone Overlay: Layout-Switch Flash"),
            "isParentNode": false
        },
        {
            "eventPath": "cursor.hover",
            "eventLabel": PlacementI18n.i18n("Cursor Hover"),
            "isParentNode": false
        },
        {
            "eventPath": "cursor.click",
            "eventLabel": PlacementI18n.i18n("Cursor Click"),
            "isParentNode": false
        }
    ]
}
