// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief Edge auto-scroll during a drag re-insert.
 *
 * Sits between the Triggers card and the Drop indicator card because it only
 * runs during the drag those triggers arm, and it is what the drop indicator
 * follows while it runs.
 *
 * The three numbers are niri's dnd-edge-view-scroll vocabulary: how wide the
 * band at the working area's edge is, how long the pointer must sit in it
 * before the strip starts moving, and how fast the strip travels once the
 * pointer reaches the very edge. Speed ramps from nothing at the band's inner
 * edge up to the maximum, so where the pointer rests inside the band is the
 * throttle.
 *
 * The engine measures the POINTER against the WORKING AREA, not the dragged
 * window against the screen — a drag grab can hold the window far from the
 * pointer, and a panel insets the working area from the screen edge. The
 * Trigger width row's description carries that wording for the card; the
 * other two rows say "the edge" and lean on it.
 */
SettingsCard {
    id: root

    /// The ConfigPage of the hosting page.
    required property QtObject controller
    // The ranges come from the schema through controller.meta(). The step
    // sizes are this card's own editing granularity.

    headerText: PlacementI18n.i18n("Edge auto-scroll")
    searchAnchor: "scrollingDragScroll"
    collapsible: true
    // The master switch lives in the card HEADER, like the Drop indicator
    // card's: search deep-links to the rows below land on the
    // invisible-target fallback while the feature is off, and that fallback
    // scrolls to the card header on the assumption its toggle is what
    // un-hides the target.
    showToggle: true
    toggleChecked: root.controller.values.scrollingDragScroll
    onToggleClicked: checked => root.controller.values.scrollingDragScroll = checked

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("Trigger width")
            searchAnchor: "scrollingDragScrollTriggerWidth"
            description: PlacementI18n.i18n("How close to the edge of the work area the pointer has to be before the strip can start scrolling.")

            ConfigSpinBox {
                accessibleName: PlacementI18n.i18n("Edge auto-scroll trigger width")
                stepSize: 5
                editable: true
                controller: root.controller
                anchor: "scrollingDragScrollTriggerWidth"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Start delay")
            searchAnchor: "scrollingDragScrollDelayMs"
            description: PlacementI18n.i18n("How long the pointer has to stay near the edge before the strip moves. Stops a drag that only passes by an edge from scrolling.")

            ConfigSpinBox {
                accessibleName: PlacementI18n.i18n("Edge auto-scroll start delay")
                unitText: PlacementI18n.i18nc("milliseconds unit suffix in a spin box", "ms")
                stepSize: 10
                editable: true
                controller: root.controller
                anchor: "scrollingDragScrollDelayMs"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Maximum speed")
            searchAnchor: "scrollingDragScrollMaxSpeed"
            description: PlacementI18n.i18n("How fast the strip scrolls with the pointer held right at the edge. It moves more slowly the further from the edge the pointer sits.")

            ConfigSpinBox {
                accessibleName: PlacementI18n.i18n("Edge auto-scroll maximum speed")
                unitText: PlacementI18n.i18nc("pixels per second unit suffix in a spin box", "px/s")
                stepSize: 50
                // Typing enabled on all three spins: this range is ~200
                // arrow steps end to end, and the default textFromValue is
                // the plain number the default parser round-trips.
                editable: true
                controller: root.controller
                anchor: "scrollingDragScrollMaxSpeed"
            }
        }
    }
}
