// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import "../../js/PresetList.js" as PresetList
import org.phosphor.placementsettings

/**
 * @brief Scrolling → Columns: what a fresh column and a fresh tile look like
 * (default width and height, display mode). One of the three advanced
 * scrolling leaves (Columns / Tabs / Window).
 *
 * The New columns card is per-monitor overridable through its scope chip
 * (the Columns sub-domain of the per-screen scrolling map). Templates own
 * both the preset vocabularies the cycling shortcuts step through and the
 * DEFAULT template itself, so neither is edited here: a template is made
 * default from its card's context menu on Scrolling → Templates. Every row
 * on this page answers only for screens whose template does not override it,
 * which is what the width and display descriptions say.
 *
 * This page decides WHICH columns open tabbed (the display row on the New
 * columns card). How a tabbed column's indicator is drawn is the Tabs leaf.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage, with the data
    // scrollingColumnsPageEntries() in pagedata.cpp, and the parts `scope`,
    // `overrides` (the scrolling overrides) and `scrollingConstants`.
    // settingsApp is declared even though this page does not read it:
    // PageHost passes it to every such page, and assigning it to a page that
    // lacks the property logs an error.
    required property QtObject controller
    required property ApplicationController settingsApp

    // Kind vocabularies and value bounds, mirroring ConfigDefaults (the
    // scrollingConstants part). The C++ side is the single home for these
    // numbers (kind ints, slider and spin ranges, the preset-index ceiling).
    // The width value key holds a fraction or pixels, so its schema range
    // spans both kinds, and each width row takes its own range from here.
    readonly property var _scrollConsts: root.controller.parts.scrollingConstants
    readonly property int widthKindProportion: _scrollConsts.kindProportion
    readonly property int widthKindFixed: _scrollConsts.kindFixed
    readonly property int widthKindPreset: _scrollConsts.kindPreset
    readonly property int heightKindFixed: _scrollConsts.heightKindFixed
    readonly property int heightKindPreset: _scrollConsts.heightKindPreset

    // Live preset counts, through the shared PresetList.js parse
    // so the page has exactly one implementation of "how many presets".
    readonly property int widthPresetCount: PresetList.count(root.controller.values.presetColumnWidths)
    readonly property int heightPresetCount: PresetList.count(root.controller.values.presetWindowHeights)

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

    // Largest 1-based preset number a spin may offer: the shorter of the live
    // list and the schema's stored-index ceiling.
    function presetSpinCeiling(count) {
        return Math.max(1, Math.min(count, root._scrollConsts.presetIndexMax + 1));
    }

    // Gate on construction being finished: the count bindings settle while the
    // page is built, and a write from that first evaluation would badge the
    // page dirty before the user has touched anything.
    property bool built: false

    Component.onCompleted: root.built = true

    // A preset list can shrink under a stored index. The spin would then
    // display-clamp without firing onValueModified, leaving config holding an
    // index the user can no longer see, so write the clamped value back.
    function clampPresetIndex(count, anchor) {
        if (!root.built)
            return;
        var maxIndex = root.presetSpinCeiling(count) - 1;
        // Clamp the GLOBAL value directly. Routing through the scope helper
        // while a monitor happens to be scoped would materialize a stray
        // per-screen override holding the clamp and leave the global index
        // unclamped. A scoped override past the ceiling display-clamps in the
        // spin and re-clamps at relayout, so it needs no write-back here.
        if (root.controller.values[anchor] > maxIndex)
            root.controller.values[anchor] = maxIndex;
    }

    onWidthPresetCountChanged: root.clampPresetIndex(root.widthPresetCount, "defaultColumnWidthPresetIndex")
    onHeightPresetCountChanged: root.clampPresetIndex(root.heightPresetCount, "defaultWindowHeightPresetIndex")

    PerScreenOverrideHelper {
        id: psHelper

        controller: root.controller
        // Shared app-wide scope. A monitor picked on any per-monitor page
        // stays picked here.
        scope: root.controller.parts.scope
        overrides: root.controller.parts.overrides
    }

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // =================================================================
        // New Columns Card
        // =================================================================
        ScopedSettingsCard {
            id: newColumnsCard

            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("New columns")
            searchAnchor: "newColumns"
            collapsible: true
            // Per-monitor like the Tiling Algorithm card: default column/tile
            // sizing is layout tuning a monitor legitimately owns. The map
            // ALSO carries the strip axis, which the Strip direction card on
            // the Window page scopes with a chip of its own, so this chip
            // scopes to the sizing sub-domain and its reset leaves the
            // monitor's strip direction alone. Everything else scrolling
            // offers is app-wide, with rules as the per-context escape hatch.
            scope: root.controller.parts.scope
            scopeOverrides: root.controller.parts.overrides
            scopeSection: "sizing"

            // The kind the size rows key off: the scoped monitor's override
            // when present, else the global.
            readonly property int effectiveWidthKind: psHelper.value("defaultColumnWidthKind", "DefaultColumnWidthKind")
            readonly property int effectiveHeightKind: psHelper.value("defaultWindowHeightKind", "DefaultWindowHeightKind")

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Default width")
                    searchAnchor: "defaultColumnWidthKind"
                    description: PlacementI18n.i18n("How wide a column is when it first opens. A screen with a layout template of its own takes the width from that template instead, including the width set for this monitor.")

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Default column width")
                        controller: root.controller
                        anchor: "defaultColumnWidthKind"
                        scopeHelper: psHelper
                        overrideKey: "DefaultColumnWidthKind"
                        setter: root.setWidthKind
                    }
                }

                // The three width controls share one stored value, so only the
                // one matching the selected kind is live. They stay VISIBLE
                // while disabled rather than taking SettingsRow's default
                // collapse: each carries a search anchor, and a deep link that
                // reveals nothing is worse than a grayed row that shows which
                // kind owns it. Separator convention on this page: a dependent
                // row hugs the row that gates it, so no separator sits between
                // a kind combo and the controls it governs.
                SettingsRow {
                    title: PlacementI18n.i18n("Proportion of the strip")
                    searchAnchor: "defaultColumnWidthProportion"
                    description: PlacementI18n.i18n("How much of the strip a new column takes")
                    enabled: newColumnsCard.effectiveWidthKind === root.widthKindProportion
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
                        value: psHelper.value("defaultColumnWidthValue", "DefaultColumnWidthValue") * 100
                        formatValue: function (v) {
                            return PlacementI18n.i18nc("a whole-number percentage", "%1%", Math.round(v));
                        }
                        onMoved: function (newValue) {
                            psHelper.write("defaultColumnWidthValue", "DefaultColumnWidthValue", Math.round(newValue) / 100, root.setWidthValue);
                        }
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Fixed width")
                    searchAnchor: "defaultColumnWidthFixed"
                    description: PlacementI18n.i18n("How many pixels a new column takes along the strip")
                    enabled: newColumnsCard.effectiveWidthKind === root.widthKindFixed
                    visible: true

                    SettingsSpinBox {
                        id: fixedWidthSpin

                        accessibleName: PlacementI18n.i18n("Fixed column width")
                        from: root._scrollConsts.fixedMin
                        to: root._scrollConsts.fixedMax
                        stepSize: root._scrollConsts.fixedStep
                        onValueModified: value => psHelper.write("defaultColumnWidthValue", "DefaultColumnWidthValue", value, root.setWidthValue)
                        // Fed through a guarded Binding rather than a plain
                        // `value:` one: SettingsSpinBox echoes each edit back
                        // into its own `value`, which would destroy a plain
                        // binding after the first edit and strand every later
                        // config-side change.
                        Binding on value {
                            value: Math.round(psHelper.value("defaultColumnWidthValue", "DefaultColumnWidthValue"))
                            when: !fixedWidthSpin.editing
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Preset width")
                    searchAnchor: "defaultColumnWidthPresetIndex"
                    description: PlacementI18n.i18n("Which width a new column opens at, counted from 1 into the widths of the screen's layout template. Screens with no template of their own use the default template from Scrolling → Templates, and with no template at all the built-in width steps apply. Columns opened this way follow later changes to the list they came from.")
                    enabled: newColumnsCard.effectiveWidthKind === root.widthKindPreset
                    visible: true

                    SettingsSpinBox {
                        id: widthPresetIndexSpin

                        accessibleName: PlacementI18n.i18n("Column width preset number")
                        // An ordinal, not a measurement. SettingsSpinBox's
                        // default unit would render it as pixels.
                        unitText: ""
                        from: 1
                        to: root.presetSpinCeiling(root.widthPresetCount)
                        stepSize: 1
                        // Stored 0-based, shown 1-based to match the preset
                        // cycling OSD.
                        onValueModified: value => psHelper.write("defaultColumnWidthPresetIndex", "DefaultColumnWidthPresetIndex", value - 1)
                        Binding on value {
                            value: psHelper.value("defaultColumnWidthPresetIndex", "DefaultColumnWidthPresetIndex") + 1
                            when: !widthPresetIndexSpin.editing
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Open new columns as")
                    searchAnchor: "defaultColumnDisplay"
                    description: PlacementI18n.i18n("Normal stacks the windows of a column above each other. Tabbed shows one window at a time behind a tab strip. A screen with a layout template of its own takes this from that template instead, and the template's starting columns each carry their own.")

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Open new columns as")
                        controller: root.controller
                        anchor: "defaultColumnDisplay"
                        scopeHelper: psHelper
                        overrideKey: "DefaultColumnDisplay"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Default height")
                    searchAnchor: "defaultWindowHeightKind"
                    description: PlacementI18n.i18n("How tall a window is when it joins a column. With Share the column evenly, a new window splits the remaining space with its neighbors. With Window decides, it opens at the height the application asked for.")

                    ConfigComboBox {
                        Accessible.name: PlacementI18n.i18n("Default window height")
                        controller: root.controller
                        anchor: "defaultWindowHeightKind"
                        scopeHelper: psHelper
                        overrideKey: "DefaultWindowHeightKind"
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Fixed height")
                    searchAnchor: "defaultWindowHeightFixed"
                    description: PlacementI18n.i18n("How much space a new window takes inside its column, in pixels")
                    enabled: newColumnsCard.effectiveHeightKind === root.heightKindFixed
                    visible: true

                    SettingsSpinBox {
                        id: fixedHeightSpin

                        accessibleName: PlacementI18n.i18n("Fixed window height")
                        from: root._scrollConsts.heightFixedMin
                        to: root._scrollConsts.heightFixedMax
                        stepSize: root._scrollConsts.heightFixedStep
                        onValueModified: value => psHelper.write("defaultWindowHeightValue", "DefaultWindowHeightValue", value)
                        // Same guarded-binding rationale as the fixed width.
                        Binding on value {
                            value: Math.round(psHelper.value("defaultWindowHeightValue", "DefaultWindowHeightValue"))
                            when: !fixedHeightSpin.editing
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                SettingsRow {
                    title: PlacementI18n.i18n("Preset height")
                    searchAnchor: "defaultWindowHeightPresetIndex"
                    description: PlacementI18n.i18n("Which height a new window opens at, counted from 1 into the heights of the screen's layout template. Screens with no template of their own use the default template from Scrolling → Templates, and with no template at all the built-in height steps apply.")
                    enabled: newColumnsCard.effectiveHeightKind === root.heightKindPreset
                    visible: true

                    SettingsSpinBox {
                        id: heightPresetIndexSpin

                        accessibleName: PlacementI18n.i18n("Window height preset number")
                        unitText: ""
                        from: 1
                        to: root.presetSpinCeiling(root.heightPresetCount)
                        stepSize: 1
                        // Stored 0-based, shown 1-based (see the width twin).
                        onValueModified: value => psHelper.write("defaultWindowHeightPresetIndex", "DefaultWindowHeightPresetIndex", value - 1)
                        Binding on value {
                            value: psHelper.value("defaultWindowHeightPresetIndex", "DefaultWindowHeightPresetIndex") + 1
                            when: !heightPresetIndexSpin.editing
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }
        }

        // =================================================================
        // Width and Height Presets Card
        // =================================================================
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Width and height presets")
            searchAnchor: "scrollingPresets"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                // Template precedence note. Plain label rather than an
                // InlineMessage: this is standing behavior, not a condition
                // the page can detect (templates resolve per screen, desktop
                // and activity, the lists here are app-wide).
                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    text: PlacementI18n.i18n("These are the steps the cycling shortcuts walk on a screen with no layout template. A screen using a template walks that template's own lists instead, and each list is replaced whole, so a template that carries widths but no heights leaves the heights here in play.")
                    font.pointSize: SmallText.pointSize
                    color: Kirigami.Theme.disabledTextColor
                    wrapMode: Text.Wrap
                }

                // Section header + full-width card grid, the Virtual Screens
                // presets shape: the rows carry the titles, the editors get
                // the card content width with the page's standard margins.
                SettingsRow {
                    title: PlacementI18n.i18n("Column widths")
                    searchAnchor: "presetColumnWidths"
                    description: PlacementI18n.i18n("Percentages of the work area along the strip, cycled in this order by the preset shortcuts")
                }

                PresetListEditor {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    presets: root.controller.values.presetColumnWidths
                    maxEntries: root._scrollConsts.presetIndexMax + 1
                    cardName: PlacementI18n.i18nc("accessible name for one preset card, %1 is a percentage", "%1% column width preset")
                    removeName: PlacementI18n.i18nc("accessible name for a preset card's remove button, %1 is a percentage", "Remove the %1% column width preset")
                    addValueName: PlacementI18n.i18nc("accessible name for the add-preset percentage field", "New column width preset percentage")
                    addName: PlacementI18n.i18nc("accessible name for the add-preset button", "Add a column width preset")
                    commit: function (joined) {
                        root.controller.values.presetColumnWidths = joined;
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Window heights")
                    searchAnchor: "presetWindowHeights"
                    description: PlacementI18n.i18n("Percentages of the work area across the strip, cycled in this order by the preset shortcuts")
                }

                PresetListEditor {
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    Layout.bottomMargin: Kirigami.Units.largeSpacing
                    presets: root.controller.values.presetWindowHeights
                    maxEntries: root._scrollConsts.presetIndexMax + 1
                    cardName: PlacementI18n.i18nc("accessible name for one preset card, %1 is a percentage", "%1% window height preset")
                    removeName: PlacementI18n.i18nc("accessible name for a preset card's remove button, %1 is a percentage", "Remove the %1% window height preset")
                    addValueName: PlacementI18n.i18nc("accessible name for the add-preset percentage field", "New window height preset percentage")
                    addName: PlacementI18n.i18nc("accessible name for the add-preset button", "Add a window height preset")
                    vertical: true
                    commit: function (joined) {
                        root.controller.values.presetWindowHeights = joined;
                    }
                }
            }
        }
    }
}
