// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import "../../js/PresetList.js" as PresetList
import org.phosphor.placementsettings

/**
 * @brief Simple-mode Scrolling page: the everyday decisions (default column
 * width, and whether tabbed columns are marked and how) plus three shared
 * cards: Strip direction, Window Handling, and Focus and view. Which way the
 * strip runs is the Strip direction card's own row; the Focus card carries
 * the centering and wheel rows. The advanced counterpart is the Columns page
 * (scrolling-columns); dirtiness, Reset, and Discard delegate to all three
 * advanced leaves via simplePageBackingPages.
 *
 * Scope: every row of this page binds the global value through the page's
 * ConfigPage, and so do the shared Window Handling and Focus cards. The one
 * deliberate exception is the shared Strip
 * direction card, which carries its per-monitor scope chip on both hosting
 * pages. A portrait monitor is exactly the everyday case the card exists
 * for, so simple mode edits the per-monitor axis in place. Column SIZING
 * overrides stay advanced-mode depth, so for those this page only warns that
 * one is in effect rather than offering to edit it.
 *
 * The width-kind combo offers all four kinds, so this page hosts a control
 * for each one it can host. Restricting the combo instead would leave a
 * stored Fixed or Preset width unreadable in simple mode.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage, with the data
    // scrollingSimplePageEntries() in pagedata.cpp. The rows and the cards
    // bind each setting by its anchor through it, and the trigger lists
    // through its `triggers` part (ScrollingTriggers). The parts `scope` and
    // `overrides` (the scrolling overrides) give the override notice, and
    // `scrollingConstants` the ranges of the width rows. settingsApp is
    // declared even though this page does not read it: PageHost passes it to
    // every such page, and assigning it to a page that lacks the property
    // logs an error.
    required property QtObject controller
    required property ApplicationController settingsApp

    readonly property var _scrollConsts: root.controller.parts.scrollingConstants
    readonly property int widthKindProportion: _scrollConsts.kindProportion
    readonly property int widthKindFixed: _scrollConsts.kindFixed
    readonly property int widthKindPreset: _scrollConsts.kindPreset

    readonly property int presetCount: PresetList.count(root.controller.values.presetColumnWidths)
    readonly property int widthKind: root.controller.values.defaultColumnWidthKind

    // The global setters of the column width kind and value are hand-written
    // on Settings: a kind change seeds a value that fits the new kind, and
    // the value is clamped to the range of the kind. So the two width keys
    // write through them, not through the values of the page.
    function setWidthKind(v) {
        PlacementContext.settings.scrollingDefaultColumnWidthKind = v;
    }

    function setWidthValue(v) {
        PlacementContext.settings.scrollingDefaultColumnWidthValue = v;
    }

    // The setter of the style is hand-written on Settings: it also moves the
    // thickness and the corner radius when they still have the values of the
    // other style. So the style writes through it, not through the values of
    // the page.
    function setTabIndicatorStyle(v) {
        PlacementContext.settings.scrollingTabIndicatorStyle = v;
    }

    // Largest 1-based preset number the spin may offer: the shorter of the
    // live list and the schema's stored-index ceiling. Same rule as the
    // Columns page's presetSpinCeiling, over the same global key.
    function presetSpinCeiling(count) {
        return Math.max(1, Math.min(count, root._scrollConsts.presetIndexMax + 1));
    }

    // Gate on construction being finished: the count binding settles while
    // the page is built, and a write from that first evaluation would badge
    // the page dirty before the user has touched anything.
    property bool built: false

    Component.onCompleted: root.built = true

    // Twin of ScrollingColumnsPage's write-back over the same global key: a
    // preset list can shrink under a stored index, and the spin would then
    // display-clamp without firing onValueModified, leaving config holding an
    // index the user can no longer see. This page is global-scope only, so
    // the write goes straight to the global value.
    onPresetCountChanged: {
        if (!root.built)
            return;
        var maxIndex = root.presetSpinCeiling(root.presetCount) - 1;
        if (root.controller.values.defaultColumnWidthPresetIndex > maxIndex)
            root.controller.values.defaultColumnWidthPresetIndex = maxIndex;
    }

    // Bumped on every override change so the check below re-runs:
    // hasOverrides() is a plain invokable with no NOTIFY, so a binding over
    // it would never re-evaluate on its own.
    property int overrideRevision: 0

    // True while any monitor carries a column-SIZING override, which would
    // win over the sizing values this page edits. Deliberately not widened to
    // the axis sub-domain: the Strip direction card hosted below carries its
    // own per-monitor chip (with an override dot), so an axis override is
    // visible and editable in place rather than warned about.
    readonly property bool anyScreenOverridden: {
        void root.overrideRevision;
        var list = root.controller.parts.scope.screens || [];
        for (var i = 0; i < list.length; i++) {
            if (root.controller.parts.overrides.hasOverrides(list[i].name, "sizing"))
                return true;
        }
        return false;
    }

    contentHeight: content.implicitHeight
    clip: true

    // Recompute the override notice when an override is added or cleared on
    // another page.
    Connections {
        function onChanged() {
            root.overrideRevision++;
        }

        target: root.controller.parts.overrides
    }

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Information
            visible: root.anyScreenOverridden
            text: PlacementI18n.i18n("At least one monitor has its own column sizing, which wins over the values below. Switch to advanced mode to edit it on Scrolling → Columns.")
        }

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Scrolling")
            searchAnchor: "scrollingSimple"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Default width")
                    searchAnchor: "simpleDefaultColumnWidthKind"
                    description: PlacementI18n.i18n("How wide a column is when it first opens")

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Default column width")
                        controller: root.controller
                        anchor: "defaultColumnWidthKind"
                        setter: root.setWidthKind
                    }
                }

                // The three width controls share one stored value, so only the
                // one matching the selected kind is live. They stay VISIBLE
                // while disabled rather than taking SettingsRow's default
                // collapse: each carries a search anchor, and a deep link that
                // reveals nothing is worse than a grayed row. A dependent row
                // hugs the row that gates it, so no separator sits between the
                // kind combo and the controls it governs.
                SettingsRow {
                    title: PlacementI18n.i18n("Proportion of the strip")
                    searchAnchor: "simpleDefaultColumnWidthProportion"
                    description: PlacementI18n.i18n("How much of the strip a new column takes")
                    enabled: root.widthKind === root.widthKindProportion
                    visible: true

                    SettingsSlider {
                        accessibleName: PlacementI18n.i18n("Proportion of the strip")
                        // Percent units, not the stored fraction: the step is
                        // 1% and the tick-mark hint is an int, so ticks can
                        // only stay readable (one per 5%) in whole percent.
                        from: Math.round(root._scrollConsts.proportionMin * 100)
                        to: Math.round(root._scrollConsts.proportionMax * 100)
                        stepSize: Math.max(1, Math.round(root._scrollConsts.proportionStep * 100))
                        tickMarkStepSize: 5
                        value: root.controller.values.defaultColumnWidthValue * 100
                        formatValue: function (v) {
                            return PlacementI18n.i18nc("a whole-number percentage", "%1%", Math.round(v));
                        }
                        onMoved: function (newValue) {
                            root.setWidthValue(Math.round(newValue) / 100);
                        }
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Fixed width")
                    searchAnchor: "simpleDefaultColumnWidthFixed"
                    description: PlacementI18n.i18n("How many pixels a new column takes along the strip")
                    enabled: root.widthKind === root.widthKindFixed
                    visible: true

                    SettingsSpinBox {
                        id: fixedWidthSpin

                        accessibleName: PlacementI18n.i18n("Fixed column width")
                        from: root._scrollConsts.fixedMin
                        to: root._scrollConsts.fixedMax
                        stepSize: root._scrollConsts.fixedStep
                        onValueModified: value => root.setWidthValue(value)
                        // Guarded Binding, not a plain `value:` one:
                        // SettingsSpinBox echoes each edit back into its own
                        // `value`, which would destroy a plain binding after
                        // the first edit.
                        Binding on value {
                            value: Math.round(root.controller.values.defaultColumnWidthValue)
                            when: !fixedWidthSpin.editing
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Preset width")
                    searchAnchor: "simpleDefaultColumnWidthPresetIndex"
                    description: PlacementI18n.i18n("Which width a new column opens at, counted from 1 into the widths of the screen's layout template. Screens with no template of their own use the default template from Scrolling → Templates, and with no template at all the built-in width steps apply.")
                    enabled: root.widthKind === root.widthKindPreset
                    visible: true

                    SettingsSpinBox {
                        id: presetIndexSpin

                        accessibleName: PlacementI18n.i18n("Column width preset number")
                        // An ordinal, not a measurement.
                        unitText: ""
                        from: 1
                        to: root.presetSpinCeiling(root.presetCount)
                        stepSize: 1
                        // Stored 0-based, shown 1-based to match the preset
                        // cycling OSD.
                        onValueModified: value => root.controller.values.defaultColumnWidthPresetIndex = value - 1
                        Binding on value {
                            value: root.controller.values.defaultColumnWidthPresetIndex + 1
                            when: !presetIndexSpin.editing
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }
        }

        // =================================================================
        // Tabs Card
        // =================================================================
        // Three of the eighteen tab-indicator knobs: whether it shows, and
        // the two that change what you actually see. The rest (thickness,
        // length, the two gaps, corner radius, colors, the five label-font
        // knobs, place-within-column, hide-for-single-tab) are tuning for an
        // indicator you have already decided you want, which is advanced-mode
        // depth. They live on Scrolling → Tabs.
        //
        // These keys are OWNED by scrolling-tabs, so this page has no
        // pageOwnedConfigKeys entry for them; dirtiness, Reset and Discard
        // delegate through simplePageBackingPages, which lists scrolling-tabs
        // for exactly this reason.
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Tabs")
            searchAnchor: "simpleTabs"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Show the tab indicator")
                    searchAnchor: "simpleTabIndicatorEnabled"
                    description: PlacementI18n.i18n("Mark a tabbed column's windows on screen. Tabbed columns keep working without it.")

                    ConfigSwitch {
                        controller: root.controller
                        anchor: "tabIndicatorEnabled"
                        accessibleName: PlacementI18n.i18n("Show the tab indicator")
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Style")
                    searchAnchor: "simpleTabIndicatorStyle"
                    description: PlacementI18n.i18n("Titled chips label each window. A segment bar is thinner and shows only how many there are.")
                    enabled: root.controller.values.tabIndicatorEnabled

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Tab indicator style")
                        controller: root.controller
                        anchor: "tabIndicatorStyle"
                        setter: root.setTabIndicatorStyle
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Position")
                    searchAnchor: "simpleTabIndicatorPosition"
                    description: PlacementI18n.i18n("Which edge of the column the indicator runs along.")
                    enabled: root.controller.values.tabIndicatorEnabled

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Tab indicator position")
                        controller: root.controller
                        anchor: "tabIndicatorPosition"
                    }
                }
            }
        }

        ScrollingWindowHandlingCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        ScrollingStripDirectionCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        ScrollingFocusCard {
            Layout.fillWidth: true
            controller: root.controller
        }
    }
}
