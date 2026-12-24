// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import Phosphor.Components as Components
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Scrolling → Tabs: the indicator drawn alongside a tabbed column.
 *
 * Its own leaf rather than a card on the Columns page: the family is eighteen
 * knobs across four concerns (whether it shows, how it is laid out, what
 * color it is, and how its labels are typeset), which is a page's worth of
 * surface, and none of it is per-monitor overridable the way the Columns
 * page's New columns card is.
 *
 * WHICH columns are tabbed is deliberately NOT here. That is the New columns
 * card on Scrolling → Columns (per-monitor overridable, unlike anything on
 * this page) and the Meta+Alt+T shortcut, which toggles the focused column.
 * This page only governs how a column that is already tabbed advertises it.
 *
 * The cards narrow the search, so a user hunting for one knob picks a card
 * rather than scanning the whole list. Layout is split across two of them
 * (Tab indicator carries style, position and the label font, Size and spacing
 * carries the measurements) because there are more measurements than anything
 * else.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage: each setting is bound by its
    // anchor through `controller.values`, and its range, default and choices
    // come from `controller.meta()` and `controller.options()`. The data of the
    // page is scrollingTabsPageEntries() in pagedata.cpp. settingsApp is
    // declared even though this page does not read it: PageHost passes it to
    // every such page, and assigning it to a page that lacks the property logs
    // an error.
    required property QtObject controller
    required property ApplicationController settingsApp

    // The steps and the pill sentinel of the corner radius, from
    // ConfigDefaults (the scrollingConstants part). The ranges come from the
    // schema through controller.meta().
    readonly property var _scrollConsts: root.controller.parts.scrollingConstants

    /// Every row below the master switch is dead while the indicator is off.
    /// Named once here rather than repeated per row so the gate cannot drift.
    readonly property bool indicatorOn: root.controller.values.tabIndicatorEnabled

    // The setter of the style is hand-written on Settings: it also moves the
    // thickness and the corner radius when they still have the values of the
    // other style. So the style writes through it, not through the values of
    // the page.
    function setTabIndicatorStyle(v) {
        PlacementContext.settings.scrollingTabIndicatorStyle = v;
    }

    /// The five settings of the Font row. Its reset button puts them to their
    /// defaults (no family, which follows the system font, weight 600, and none of
    /// the three effects), and shows only while one of them differs.
    readonly property var _fontAnchors: ["tabIndicatorFontFamily", "tabIndicatorFontWeight", "tabIndicatorFontItalic", "tabIndicatorFontUnderline", "tabIndicatorFontStrikeout"]
    readonly property bool _fontIsDefault: root._fontAnchors.every(anchor => root.controller.values[anchor] === root.controller.meta(anchor).defaultValue)

    // PAGE-LEVEL, shared by the three color rows: a page rebuild while the
    // dialog is open would destroy a row-scoped dialog and tear the popup down
    // under the user. (A card COLLAPSE would not, because SettingsCard only drives
    // its clip height and never destroys the subtree.) Each row connects to `accepted`
    // transiently and disconnects on close, so sharing cannot cross wires.
    ColorDialog {
        id: tabColorDialog

        title: PlacementI18n.i18n("Choose Tab Color")
        options: ColorDialog.ShowAlphaChannel
    }

    // Hold the back and forward input of the window while the dialog is open,
    // so page stepping cannot swap the page out from under it. The same
    // pattern as RulesPage.
    readonly property bool anyModalOpen: tabColorDialog.visible || fontPickerDialog.visible
    onAnyModalOpenChanged: {
        PlacementWindow.holdHistoryInput(root, root, anyModalOpen);
    }
    // Release the hold when the page goes (RulesPage's own teardown pattern).
    Component.onDestruction: {
        PlacementWindow.holdHistoryInput(root, root, false);
    }

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // =================================================================
        // Tab Indicator Card
        // =================================================================
        // Whether the indicator shows at all, and what shape it takes. The
        // two visibility rows lead because everything after them is moot
        // when the indicator is off.
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Tab indicator")
            searchAnchor: "tabIndicator"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Show the tab indicator")
                    searchAnchor: "tabIndicatorEnabled"
                    description: PlacementI18n.i18n("Mark a tabbed column's windows on screen. Tabbed columns keep working without it.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Show the tab indicator")
                        controller: root.controller
                        anchor: "tabIndicatorEnabled"
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Hide it for a single window")
                    searchAnchor: "tabIndicatorHideWhenSingleTab"
                    description: PlacementI18n.i18n("Leave a tabbed column unmarked while it holds only one window.")
                    enabled: root.indicatorOn

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Hide the tab indicator for a single window")
                        controller: root.controller
                        anchor: "tabIndicatorHideWhenSingleTab"
                    }
                }

                SettingsSeparator {
                    enabled: root.indicatorOn
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Style")
                    searchAnchor: "tabIndicatorStyle"
                    description: PlacementI18n.i18n("Titled chips label each window. A segment bar is thinner and shows only how many there are.")
                    enabled: root.indicatorOn

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Tab indicator style")
                        controller: root.controller
                        anchor: "tabIndicatorStyle"
                        setter: root.setTabIndicatorStyle
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Position")
                    searchAnchor: "tabIndicatorPosition"
                    description: PlacementI18n.i18n("Which edge of the column the indicator runs along.")
                    enabled: root.indicatorOn

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Tab indicator position")
                        controller: root.controller
                        anchor: "tabIndicatorPosition"
                    }
                }

                // Shape rather than metric, so it sits with Style and Position
                // instead of on the Size and spacing card. There is no size row
                // on purpose: the effect fits each title to the indicator, so
                // Thickness on the next card already is the size control.
                SettingsRow {
                    title: PlacementI18n.i18n("Font")
                    searchAnchor: "tabIndicatorFont"
                    description: PlacementI18n.i18n("Typeface and style for the tab labels. Their size comes from Thickness, so there is no size to set here. A segment bar draws no labels, so it ignores this.")
                    enabled: root.indicatorOn

                    RowLayout {
                        spacing: Kirigami.Units.smallSpacing

                        Button {
                            text: root.controller.values.tabIndicatorFontFamily || PlacementI18n.i18n("System font")
                            font.family: root.controller.values.tabIndicatorFontFamily || fontPickerDialog.defaultFamily
                            font.weight: root.controller.values.tabIndicatorFontWeight
                            font.italic: root.controller.values.tabIndicatorFontItalic
                            font.underline: root.controller.values.tabIndicatorFontUnderline
                            font.strikeout: root.controller.values.tabIndicatorFontStrikeout
                            icon.name: "font-select-symbolic"
                            // Names the family, so a screen reader reads out
                            // the same thing the button shows. A static name
                            // left the current setting readable only to
                            // sighted users.
                            Accessible.name: PlacementI18n.i18n("Tab label font: %1", root.controller.values.tabIndicatorFontFamily || PlacementI18n.i18n("System font"))
                            onClicked: {
                                fontPickerDialog.selectedFamily = root.controller.values.tabIndicatorFontFamily;
                                fontPickerDialog.selectedWeight = root.controller.values.tabIndicatorFontWeight;
                                fontPickerDialog.selectedItalic = root.controller.values.tabIndicatorFontItalic;
                                fontPickerDialog.selectedUnderline = root.controller.values.tabIndicatorFontUnderline;
                                fontPickerDialog.selectedStrikeout = root.controller.values.tabIndicatorFontStrikeout;
                                fontPickerDialog.open();
                            }
                        }

                        Button {
                            icon.name: "edit-clear"
                            visible: !root._fontIsDefault
                            ToolTip.visible: hovered
                            ToolTip.text: PlacementI18n.i18n("Reset the tab label font")
                            Accessible.name: PlacementI18n.i18n("Reset the tab label font")
                            onClicked: root.controller.resetAnchors(root._fontAnchors)
                        }
                    }
                }
            }
        }

        // =================================================================
        // Size and Spacing Card
        // =================================================================
        // Everything that decides how much room the indicator takes and
        // where that room comes from. Place-within-column leads: it is the
        // one row here that moves windows, and it changes what the gap below
        // it means.
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Size and spacing")
            searchAnchor: "tabIndicatorSizing"
            collapsible: true
            enabled: root.indicatorOn

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Make room inside the column")
                    searchAnchor: "tabIndicatorPlaceWithinColumn"
                    description: PlacementI18n.i18n("Shrink the windows to fit the indicator. Off, it is drawn beside the column and can overlap a neighbor or run off screen.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Make room for the tab indicator inside the column")
                        controller: root.controller
                        anchor: "tabIndicatorPlaceWithinColumn"
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Gap")
                    searchAnchor: "tabIndicatorGap"
                    description: PlacementI18n.i18n("Space between the indicator and the window. A negative gap draws it over the window instead.")

                    ConfigSpinBox {
                        accessibleName: PlacementI18n.i18n("Gap around the tab indicator")
                        controller: root.controller
                        anchor: "tabIndicatorGap"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Thickness")
                    searchAnchor: "tabIndicatorWidth"
                    description: PlacementI18n.i18n("How thick the indicator is. When it makes room inside the column, this is exactly how much room it takes. A segment bar reads well at a few pixels. Titled chips need enough for their labels, which on a left or right edge means a lot.")

                    ConfigSpinBox {
                        accessibleName: PlacementI18n.i18n("Tab indicator thickness")
                        controller: root.controller
                        anchor: "tabIndicatorWidth"
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Length")
                    searchAnchor: "tabIndicatorLength"
                    description: PlacementI18n.i18n("How much of the column edge the indicator spans, centered on it.")

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Tab indicator length")
                        from: root.controller.meta("tabIndicatorLength").minimum
                        to: root.controller.meta("tabIndicatorLength").maximum
                        stepSize: root._scrollConsts.tabLengthStep
                        value: root.controller.values.tabIndicatorLength
                        formatValue: function (v) {
                            return PlacementI18n.i18nc("a whole-number percentage", "%1%", Math.round(v * 100));
                        }
                        onMoved: function (newValue) {
                            root.controller.values.tabIndicatorLength = newValue;
                        }
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Gap between tabs")
                    searchAnchor: "tabIndicatorGapsBetweenTabs"
                    description: PlacementI18n.i18n("Space separating one tab from the next.")

                    ConfigSpinBox {
                        accessibleName: PlacementI18n.i18n("Gap between tabs")
                        controller: root.controller
                        anchor: "tabIndicatorGapsBetweenTabs"
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Fully rounded tabs")
                    searchAnchor: "tabIndicatorFullyRounded"
                    description: PlacementI18n.i18n("Round each tab to a pill. Off, the corner radius below applies instead.")

                    SettingsSwitch {
                        checked: root.controller.values.tabIndicatorCornerRadius === root._scrollConsts.tabCornerRadiusPill
                        accessibleName: PlacementI18n.i18n("Fully rounded tabs")
                        // The pill is stored as a sentinel in the same key the
                        // radius uses, so the toggle writes the sentinel one way
                        // and the default radius of the style the other. So on and
                        // off again gives the tabs of before, and the radius goes
                        // on to follow the style.
                        onToggled: function (newValue) {
                            root.controller.values.tabIndicatorCornerRadius = newValue ? root._scrollConsts.tabCornerRadiusPill : root._scrollConsts.tabCornerRadiusByStyle[root.controller.values.tabIndicatorStyle];
                        }
                    }
                }

                // Dependent row, so it hugs the switch that gates it with no
                // separator between them. This is the convention the Columns page's
                // kind-and-value pairs follow.
                SettingsRow {
                    title: PlacementI18n.i18n("Corner radius")
                    searchAnchor: "tabIndicatorCornerRadius"
                    description: PlacementI18n.i18n("How rounded each tab's corners are. On a segment bar with no gap between tabs, only the two ends of the run are rounded.")
                    // Collapses out while the pill sentinel is stored. This
                    // says `enabled`, and SettingsRow is visible:enabled, so
                    // the row HIDES rather than graying. That is the component's
                    // documented policy for a setting that cannot apply, and
                    // the same thing every other conditional row on this page
                    // does. (An earlier note here claimed the opposite,
                    // "disabled, not hidden". It never was.) The consequence
                    // is that a deep link to this row's search anchor lands on
                    // a row that is not on screen until the sentinel is
                    // cleared, which it shares with every disabled row in the
                    // app rather than being specific to this one.
                    enabled: root.controller.values.tabIndicatorCornerRadius !== root._scrollConsts.tabCornerRadiusPill

                    SettingsSpinBox {
                        id: tabCornerRadiusSpin

                        accessibleName: PlacementI18n.i18n("Tab corner radius")
                        // Floors at 0, not at the sentinel: the pill is the
                        // switch's job, and letting this spin reach -1 would
                        // give the same state two controls.
                        from: 0
                        to: root.controller.meta("tabIndicatorCornerRadius").maximum
                        stepSize: 1
                        onValueModified: value => root.controller.values.tabIndicatorCornerRadius = value
                        // Clamped at 0 on the way in so the pill sentinel shows
                        // as a square rather than as a nonsensical -1.
                        Binding on value {
                            value: Math.max(0, root.controller.values.tabIndicatorCornerRadius)
                            when: !tabCornerRadiusSpin.editing
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }
        }

        // =================================================================
        // Colors Card
        // =================================================================
        // Each color is EMPTY by default, meaning "follow the color
        // scheme", so every row pairs its swatch with a reset that clears
        // back to empty rather than picking some hardcoded default.
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Colors")
            searchAnchor: "tabIndicatorColors"
            collapsible: true
            enabled: root.indicatorOn

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                // Swatch previews bind the SHARED fallback constants (see
                // ZoneColorDefaults) so they show exactly what the renderer
                // draws, including the style-dependent inactive fallback:
                // titled chips rest unfilled, so previewing the bar's gray
                // there would show a color the indicator never paints.
                ThemeFallbackColorRow {
                    title: PlacementI18n.i18n("Active tab")
                    searchAnchor: "tabIndicatorActiveColor"
                    description: PlacementI18n.i18n("The tab of the window the column is currently showing.")
                    storedColor: root.controller.values.tabIndicatorActiveColor
                    themeColor: Components.ZoneColorDefaults.tabActiveColor
                    picker: tabColorDialog
                    onColorChosen: function (hex) {
                        root.controller.values.tabIndicatorActiveColor = hex;
                    }
                }

                SettingsSeparator {}

                ThemeFallbackColorRow {
                    title: PlacementI18n.i18n("Inactive tabs")
                    searchAnchor: "tabIndicatorInactiveColor"
                    description: PlacementI18n.i18n("The tabs of the column's other windows.")
                    storedColor: root.controller.values.tabIndicatorInactiveColor
                    // 0 = titled chips (see ISettings::scrollingTabIndicatorStyle).
                    themeColor: root.controller.values.tabIndicatorStyle === 0 ? Components.ZoneColorDefaults.tabInactiveChipColor : Components.ZoneColorDefaults.tabInactiveBarColor
                    picker: tabColorDialog
                    onColorChosen: function (hex) {
                        root.controller.values.tabIndicatorInactiveColor = hex;
                    }
                }

                SettingsSeparator {}

                ThemeFallbackColorRow {
                    title: PlacementI18n.i18n("Urgent tab")
                    searchAnchor: "tabIndicatorUrgentColor"
                    description: PlacementI18n.i18n("The tab of a window that is asking for attention.")
                    storedColor: root.controller.values.tabIndicatorUrgentColor
                    themeColor: Components.ZoneColorDefaults.tabUrgentColor
                    picker: tabColorDialog
                    onColorChosen: function (hex) {
                        root.controller.values.tabIndicatorUrgentColor = hex;
                    }
                }
            }
        }
    }

    // PAGE-LEVEL like the color dialog above, for the same reason.
    FontPickerDialog {
        id: fontPickerDialog

        // A tab with no family has the small font of the desktop, not the font
        // of the application.
        defaultLabel: PlacementI18n.i18n("System font")
        defaultFamily: Kirigami.Theme.smallFont.family
        fonts: root.controller.parts.fonts
        // The shared dialog names the zone labels in its own title, so say what
        // this instance edits instead.
        title: PlacementI18n.i18n("Choose Tab Font")
        onAccepted: {
            root.controller.values.tabIndicatorFontFamily = selectedFamily;
            root.controller.values.tabIndicatorFontWeight = selectedWeight;
            root.controller.values.tabIndicatorFontItalic = selectedItalic;
            root.controller.values.tabIndicatorFontUnderline = selectedUnderline;
            root.controller.values.tabIndicatorFontStrikeout = selectedStrikeout;
        }
    }
}
