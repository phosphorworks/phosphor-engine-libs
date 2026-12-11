// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings

/**
 * @brief Animations (simple mode) — the pared-down animation surface.
 *
 * Shown ONLY in simple mode (registered SimpleOnly); advanced mode replaces
 * it with the full per-event Animations tree. The page is the SAME
 * viewport-virtualized AnimationEventCardList the advanced pages use — real
 * AnimationEventCards, not forked simplified controls — but each card
 * covers a whole group of analogous events:
 *
 *   - Window opened & closed: the open card, declaring the close leaf as a
 *     write MIRROR (see AnimationEventCard.mirrorPaths), so every edit the
 *     card makes lands on both leaves. The card READS the open leaf, so a
 *     close-leaf value diverged in advanced mode is not shown here and is
 *     overwritten by the next edit on this card — and only by that.
 *   - Window minimized: the single minimize leaf (the restore direction is
 *     the same effect reversed; there is no separate leaf).
 *   - Window movement: the `window.movement` CASCADE PARENT — maximize,
 *     snap in/out, and layout switch all inherit from it natively, so one
 *     card controls the whole geometry class with no mirroring. A child
 *     override set in advanced mode shadows it; the card's built-in
 *     shadowing-children banner surfaces that.
 *   - Window moved: the drag-time `move` class. Its shader class is
 *     opt-in and never inherited, so it cannot ride the movement parent
 *     and keeps its own card.
 *   - Desktop switched: the desktop.switch leaf (peek stays advanced).
 *
 * The header block leads with the Global animation defaults card (enable
 * toggle + the same curve/timing/duration editor the advanced General page
 * uses) followed by the animation window-filter card; the grouped event
 * cards come after. Everything else (focus, OSDs, overlays, panels,
 * widgets, editor, the library) is advanced-mode depth.
 */
AnimationEventCardList {
    id: simplePage

    Accessible.name: PlacementI18n.i18n("Animation essentials")
    simpleTiming: true
    headerText: PlacementI18n.i18n("Each card covers a whole group of events. Switch to Advanced in the sidebar for full per-event control and the shader library.")
    // The shared GlobalTimingDefaultsCard (curve summary + Customize,
    // Easing/Spring, Duration), the same component the advanced General page
    // hosts — without that page's sequencing / stagger / minimum-distance
    // rows, which it appends as its own children. It keeps its FULL timing
    // editor here even though the cards below are trimmed: the curve is
    // chosen once, globally, and every grouped card inherits it, so this is
    // the one place simple mode needs it. The editor drives the Global
    // profile every card below inherits from; a per-card Duration overrides
    // it for that event group.
    // `controller` (declared by AnimationEventCardList) is this page's
    // ConfigPage. It has the data of the two cards below
    // (animationsGeneralPageEntries()) and the parts of the event cards.
    headerComponent: Component {
        ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            GlobalTimingDefaultsCard {
                Layout.fillWidth: true
                cardSettings: PlacementContext.settings
                controller: simplePage.controller
                collapsible: false
            }

            // The same animation window filter the advanced General page
            // hosts (animation-specific config group, distinct from the
            // snapping/tiling and decoration filters), explainer banner
            // included.
            AnimationWindowFilterCard {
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
