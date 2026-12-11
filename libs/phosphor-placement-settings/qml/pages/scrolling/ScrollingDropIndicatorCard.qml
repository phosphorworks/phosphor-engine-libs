// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The drop-target highlight painted while a drag re-insert is armed.
 *
 * Sits beside the Triggers card because it only ever appears during the drag
 * those triggers arm.
 *
 * Deliberately mirrors the snapping zone overlay's appearance vocabulary
 * (Snapping → Overlay → Appearance): a fill color, a border color, a fill
 * opacity, a border width and a corner radius, with the same bounds. The two
 * highlights answer the same question — "which space is about to receive this
 * window?" — so a user who has tuned one should find the other already
 * speaking their language.
 *
 * What it does NOT borrow from that page: labels, zone numbers and the
 * active/inactive color pair. There is no text in a drop indicator, and
 * exactly one drop target at a time, so there is no inactive state to color.
 *
 * The layout itself is not configurable, unlike the tab indicator's. The rect
 * comes from the engine's own layout math and cannot be positioned
 * independently of where the drop actually lands.
 */
SettingsCard {
    id: root

    /// The page-level ColorDialog, shared by both color rows. Deliberately
    /// `var` rather than a typed Dialog, matching ThemeFallbackColorRow's own
    /// picker property: the row duck-types anything exposing accepted /
    /// rejected / selectedColor / open(), and typing it here would drag a
    /// QtQuick.Dialogs import into a card that never constructs one.
    /// Page-level for the same reason the Tabs page shares one: a page rebuild
    /// while a row-scoped dialog is open would tear the popup down under the
    /// user.
    required property var picker

    /// The ConfigPage of the hosting page.
    required property QtObject controller

    headerText: PlacementI18n.i18n("Drop indicator")
    searchAnchor: "scrollingDropIndicator"
    collapsible: true
    // The master switch lives in the card HEADER (like the Borders and
    // Opacity-and-tint cards), not as a body row: search deep-links to the
    // color rows below land on the invisible-target fallback while the
    // indicator is off, and that fallback scrolls to and pulses the card
    // header on the assumption its toggle is what un-hides the target.
    showToggle: true
    toggleChecked: root.controller.values.scrollingDropIndicator
    onToggleClicked: checked => root.controller.values.scrollingDropIndicator = checked

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        ThemeFallbackColorRow {
            id: dropFillColorRow

            title: PlacementI18n.i18n("Fill color")
            // Overridden because the title already says "color"; the default
            // would announce "Fill color color".
            swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Drop indicator fill color")
            searchAnchor: "scrollingDropIndicatorColor"
            description: PlacementI18n.i18n("Color filling the space the window will land in. Follows the color scheme unless you pick one.")

            storedColor: root.controller.values.scrollingDropIndicatorColor
            // The RESOLVED color, not Kirigami.Theme's own highlight: Settings
            // owns the fallback now (resolvedSystemColor), and previewing a
            // second resolution here could show a swatch the indicator never
            // paints. Its NOTIFY rides the palette-change fan-out, so the
            // preview still follows a theme switch live. It is not a setting,
            // so it comes from PlacementContext.settings and not from the page's values.
            themeColor: PlacementContext.settings.scrollingDropIndicatorColor
            picker: root.picker
            onColorChosen: function (hex) {
                // The FILL alpha is owned by the opacity slider below (the
                // paint path replaces the color's own alpha with it), so
                // store the pick opaque like the snapping fill rows do —
                // otherwise the swatch previews a transparency the
                // indicator never draws. The border row keeps its alpha:
                // it has no slider, so the color's alpha is its single
                // control.
                root.controller.values.scrollingDropIndicatorColor = hex === dropFillColorRow.sentinel ? hex : "#FF" + hex.slice(3);
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Fill opacity")
            searchAnchor: "scrollingDropIndicatorOpacity"
            description: PlacementI18n.i18n("How solid the fill is. This replaces any transparency carried by the fill color.")

            ConfigPercentSlider {
                accessibleName: PlacementI18n.i18n("Fill opacity")
                tickMarkStepSize: 0
                controller: root.controller
                anchor: "scrollingDropIndicatorOpacity"
            }
        }

        SettingsSeparator {}

        ThemeFallbackColorRow {
            title: PlacementI18n.i18n("Border color")
            // See the fill row above.
            swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Drop indicator border color")
            searchAnchor: "scrollingDropIndicatorBorderColor"
            description: PlacementI18n.i18n("Color of the indicator's edge. Follows the color scheme unless you pick one.")

            storedColor: root.controller.values.scrollingDropIndicatorBorderColor
            // See the fill row: the resolved color, which is opaque so an
            // unset border previews as solid as it draws.
            themeColor: PlacementContext.settings.scrollingDropIndicatorBorderColor
            picker: root.picker
            onColorChosen: function (hex) {
                root.controller.values.scrollingDropIndicatorBorderColor = hex;
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Border width")
            searchAnchor: "scrollingDropIndicatorBorderWidth"
            description: PlacementI18n.i18n("Thickness of the indicator's edge in pixels. Zero draws the fill with no edge.")

            ConfigSpinBox {
                accessibleName: PlacementI18n.i18n("Border width")
                controller: root.controller
                anchor: "scrollingDropIndicatorBorderWidth"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Corner radius")
            searchAnchor: "scrollingDropIndicatorBorderRadius"
            description: PlacementI18n.i18n("Corner rounding of the indicator in pixels.")

            ConfigSpinBox {
                accessibleName: PlacementI18n.i18n("Corner radius")
                controller: root.controller
                anchor: "scrollingDropIndicatorBorderRadius"
            }
        }
    }
}
