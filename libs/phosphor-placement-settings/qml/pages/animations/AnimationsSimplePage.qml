// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Animations (simple mode): the pared-down animation surface.
 *
 * Shown ONLY in simple mode (registered SimpleOnly). Advanced mode replaces
 * it with the consolidated Animations pages (General, Transitions, Motion, and
 * Library). The page wraps the same viewport-virtualized
 * AnimationEventCardColumn that Transitions and Motion tabs use (real
 * AnimationEventCards, not forked simplified controls), but each card
 * covers a whole group of analogous events:
 *
 *   - Window opened & closed: the open card, declaring the close leaf as a
 *     write MIRROR (see AnimationEventCard.mirrorPaths), so every edit the
 *     card makes lands on both leaves.
 *   - Window minimized: the single minimize leaf.
 *   - Window movement: the `window.movement` CASCADE PARENT.
 *   - Window moved: the drag-time `move` class.
 *   - Desktop switched: the desktop.switch leaf.
 */
AnimationEventCardList {
    id: simplePage

    objectName: "animationsSimplePage"
    Accessible.name: PlacementI18n.i18n("Animation essentials")
    simpleTiming: true
    headerText: PlacementI18n.i18n("Each card covers a whole group of events. Switch to Advanced in the sidebar for full per-event control and the shader library.")
    headerComponent: Component {
        Column {
            width: parent ? parent.width : 0
            spacing: Metrics.gapSection

            GlobalTimingDefaultsCard {
                width: parent.width
                cardSettings: PlacementContext.settings
                controller: simplePage.controller
                collapsible: false
            }

            AnimationWindowFilterCard {
                width: parent.width
                controller: simplePage.controller
            }
        }
    }
    eventModel: [
        {
            "eventPath": "window.appearance.open",
            "eventLabel": PlacementI18n.i18n("Window opened & closed"),
            "isParentNode": false,
            "mirrorPaths": ["window.appearance.close"]
        },
        {
            "eventPath": "window.appearance.minimize",
            "eventLabel": PlacementI18n.i18n("Window minimized"),
            "isParentNode": false
        },
        {
            "eventPath": "window.movement",
            "eventLabel": PlacementI18n.i18n("Window movement"),
            "isParentNode": true
        },
        {
            "eventPath": "window.movement.move",
            "eventLabel": PlacementI18n.i18n("Window moved"),
            "isParentNode": false
        },
        {
            "eventPath": "desktop.switch",
            "eventLabel": PlacementI18n.i18n("Desktop switched"),
            "isParentNode": false
        }
    ]
}
