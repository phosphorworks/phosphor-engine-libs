// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Phosphor.Design as Design
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

// Appearance → Overlays → Appearance. How the drag-time zone overlay LOOKS: zone
// colors, opacity, borders and labels (the former "Zones" page) merged with
// the overlay effects (numbers, flash: the former "Effects" page). The shader
// frame rate + audio spectrum controls moved to General, since they drive every
// shader category (overlay, animation, surface decoration), not just this
// overlay.
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context. `controller` is this page's ConfigPage:
    // each setting is bound by its anchor through `controller.values`, and its
    // range and default come from `controller.meta()`. The data of the page is
    // overlaysAppearancePageEntries() in pagedata.cpp. settingsApp is declared
    // even though this page does not read it: PageHost passes it to every such
    // page.
    required property QtObject controller
    required property ApplicationController settingsApp

    /// The five settings of the Font row. Its reset button puts them and the
    /// label scale to their defaults (no family, which is the default
    /// font, weight 600, none of the three effects, and a scale of 1).
    readonly property var _fontAnchors: ["labelFontFamily", "labelFontWeight", "labelFontItalic", "labelFontUnderline", "labelFontStrikeout"]
    readonly property bool _fontIsDefault: root._fontAnchors.every(anchor => root.controller.values[anchor] === root.controller.meta(anchor).defaultValue)

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // =================================================================
        // COLORS
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: colorsCard.implicitHeight

            SettingsCard {
                id: colorsCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Colors")
                searchAnchor: "colors"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    // Each color follows the desktop color scheme until the
                    // user picks one, and resets back per row. This is the same
                    // theme-fallback vocabulary as the scrolling and Windows
                    // pages, replacing the old all-or-nothing "system accent
                    // color" switch. The value of the anchor is the stored
                    // string (EMPTY = follow); the resolved PlacementContext.settings.*
                    // color previews what the overlay actually draws.
                    ThemeFallbackColorRow {
                        id: highlightColorRow
                        title: PlacementI18n.i18n("Highlight color")
                        // Overridden because the title already says "color".
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Zone highlight color")
                        searchAnchor: "highlightColor"
                        description: PlacementI18n.i18n("Color for the active/hovered zone. Follows the color scheme unless you pick one. The opacity sliders below replace any transparency carried by the color.")

                        storedColor: root.controller.values.highlightColor
                        // Alpha-stripped like the tint row's preview: the
                        // fill paints at the opacity slider's alpha, so
                        // previewing the zone alpha here would make the
                        // swatch jump from half-transparent to solid the
                        // moment a color is picked (picks store opaque).
                        themeColor: Qt.rgba(PlacementContext.settings.highlightColor.r, PlacementContext.settings.highlightColor.g, PlacementContext.settings.highlightColor.b, 1)
                        picker: zoneColorDialog
                        onColorChosen: function (hex) {
                            // The FILL alpha is owned by the opacity sliders
                            // (the paint path premultiplies the fill RGB by
                            // the slider and ignores the color's own alpha),
                            // so store the pick opaque rather than letting
                            // the shared alpha-capable dialog record a
                            // transparency the zone never draws. The border
                            // and label rows below DO honor alpha, which is
                            // why the dialog keeps the channel.
                            root.controller.values.highlightColor = hex === highlightColorRow.sentinel ? hex : "#FF" + hex.slice(3);
                        }
                    }

                    SettingsSeparator {}

                    ThemeFallbackColorRow {
                        id: inactiveColorRow
                        title: PlacementI18n.i18n("Inactive color")
                        // See the highlight row above.
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Inactive zone color")
                        searchAnchor: "inactiveColor"
                        description: PlacementI18n.i18n("Color for zones that are not hovered. Follows the color scheme unless you pick one. The opacity sliders below replace any transparency carried by the color.")

                        storedColor: root.controller.values.inactiveColor
                        // Alpha-stripped. See the highlight row above.
                        themeColor: Qt.rgba(PlacementContext.settings.inactiveColor.r, PlacementContext.settings.inactiveColor.g, PlacementContext.settings.inactiveColor.b, 1)
                        picker: zoneColorDialog
                        onColorChosen: function (hex) {
                            // Fill alpha owned by the opacity sliders. See
                            // the highlight row above.
                            root.controller.values.inactiveColor = hex === inactiveColorRow.sentinel ? hex : "#FF" + hex.slice(3);
                        }
                    }

                    SettingsSeparator {}

                    ThemeFallbackColorRow {
                        title: PlacementI18n.i18n("Border color")
                        // See the highlight row above.
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Zone border color")
                        searchAnchor: "borderColor"
                        description: PlacementI18n.i18n("Color for zone borders. Follows the color scheme unless you pick one.")

                        storedColor: root.controller.values.borderColor
                        themeColor: PlacementContext.settings.borderColor
                        picker: zoneColorDialog
                        onColorChosen: function (hex) {
                            root.controller.values.borderColor = hex;
                        }
                    }
                }
            }
        }

        // =================================================================
        // OPACITY
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: opacityCard.implicitHeight

            SettingsCard {
                id: opacityCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Opacity")
                searchAnchor: "opacity"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    SettingsRow {
                        title: PlacementI18n.i18n("Active opacity")
                        searchAnchor: "activeOpacity"
                        description: PlacementI18n.i18n("Opacity of the zone under the cursor")

                        ConfigPercentSlider {
                            accessibleName: PlacementI18n.i18n("Active opacity")
                            controller: root.controller
                            anchor: "activeOpacity"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Inactive opacity")
                        searchAnchor: "inactiveOpacity"
                        description: PlacementI18n.i18n("Opacity of zones not under the cursor. With the default color, 45% draws as 85% in a light color scheme.")

                        ConfigPercentSlider {
                            accessibleName: PlacementI18n.i18n("Inactive opacity")
                            controller: root.controller
                            anchor: "inactiveOpacity"
                        }
                    }
                }
            }
        }

        // =================================================================
        // BORDER
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: borderCard.implicitHeight

            SettingsCard {
                id: borderCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Border")
                searchAnchor: "border"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    SettingsRow {
                        title: PlacementI18n.i18n("Border width")
                        searchAnchor: "borderWidth"
                        description: PlacementI18n.i18n("Thickness of zone borders in pixels")

                        ConfigSpinBox {
                            accessibleName: PlacementI18n.i18n("Border width")
                            controller: root.controller
                            anchor: "borderWidth"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        // "Corner radius", not "Border radius": the radius
                        // rounds the SHAPE's corners and applies even at zero
                        // border width, so it is not a property of the border.
                        // Matches the window-appearance and tab-indicator rows.
                        title: PlacementI18n.i18n("Corner radius")
                        searchAnchor: "borderRadius"
                        description: PlacementI18n.i18n("Corner rounding of zones in pixels")

                        ConfigSpinBox {
                            accessibleName: PlacementI18n.i18n("Corner radius")
                            controller: root.controller
                            anchor: "borderRadius"
                        }
                    }
                }
            }
        }

        // =================================================================
        // ZONE LABELS
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: labelsCard.implicitHeight

            SettingsCard {
                id: labelsCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Zone labels")
                searchAnchor: "zoneLabels"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    ThemeFallbackColorRow {
                        title: PlacementI18n.i18n("Label color")
                        swatchAccessibleName: PlacementI18n.i18nc("@action:button", "Zone label text color")
                        searchAnchor: "labelColor"
                        description: PlacementI18n.i18n("Text color for zone labels. Follows the color scheme unless you pick one.")

                        storedColor: root.controller.values.labelColor
                        themeColor: PlacementContext.settings.labelFontColor
                        picker: zoneColorDialog
                        onColorChosen: function (hex) {
                            root.controller.values.labelColor = hex;
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Font")
                        searchAnchor: "font"
                        description: PlacementI18n.i18n("Typeface and style for zone labels")

                        RowLayout {
                            spacing: Kirigami.Units.smallSpacing

                            Button {
                                text: root.controller.values.labelFontFamily || PlacementI18n.i18n("Default font")
                                font.family: root.controller.values.labelFontFamily || fontPickerDialog.defaultFamily
                                font.weight: root.controller.values.labelFontWeight
                                font.italic: root.controller.values.labelFontItalic
                                font.underline: root.controller.values.labelFontUnderline
                                font.strikeout: root.controller.values.labelFontStrikeout
                                icon.name: "font-select-symbolic"
                                onClicked: {
                                    fontPickerDialog.selectedFamily = root.controller.values.labelFontFamily;
                                    fontPickerDialog.selectedWeight = root.controller.values.labelFontWeight;
                                    fontPickerDialog.selectedItalic = root.controller.values.labelFontItalic;
                                    fontPickerDialog.selectedUnderline = root.controller.values.labelFontUnderline;
                                    fontPickerDialog.selectedStrikeout = root.controller.values.labelFontStrikeout;
                                    fontPickerDialog.open();
                                }
                            }

                            Button {
                                icon.name: "edit-clear"
                                // The reset also covers the label scale, so it
                                // shows while the scale is off its default too.
                                visible: !root._fontIsDefault || Math.abs(root.controller.values.labelScale - root.controller.meta("labelScale").defaultValue) > 0.01
                                Accessible.name: PlacementI18n.i18n("Reset to defaults")
                                onClicked: root.controller.resetAnchors(root._fontAnchors.concat(["labelScale"]))
                            }
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Label scale")
                        searchAnchor: "labelScale"
                        description: PlacementI18n.i18n("Size multiplier for zone label text")

                        ConfigPercentSlider {
                            accessibleName: PlacementI18n.i18n("Label scale")
                            controller: root.controller
                            anchor: "labelScale"
                            stepSize: 5
                            tickMarkStepSize: 0
                        }
                    }
                }
            }
        }

        // =================================================================
        // EFFECTS
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: effectsCard.implicitHeight

            SettingsCard {
                id: effectsCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Effects")
                searchAnchor: "effects"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    SettingsRow {
                        title: PlacementI18n.i18n("Zone numbers")
                        searchAnchor: "zoneNumbers"
                        description: PlacementI18n.i18n("Display a number label inside each zone")

                        ConfigSwitch {
                            accessibleName: PlacementI18n.i18n("Show zone numbers")
                            controller: root.controller
                            anchor: "zoneNumbers"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Flash on layout switch")
                        searchAnchor: "flashOnLayoutSwitch"
                        description: PlacementI18n.i18n("Briefly flash zones when switching between layouts")

                        ConfigSwitch {
                            accessibleName: PlacementI18n.i18n("Flash zones on layout switch")
                            controller: root.controller
                            anchor: "flashOnLayoutSwitch"
                        }
                    }
                }
            }
        }
    }

    // =====================================================================
    // COLOR DIALOG. It is page-level and shared by the four theme-fallback rows,
    // like the scrolling pages, because a page rebuild while a row-scoped dialog is
    // open would tear the popup down under the user. The rows connect
    // transiently and write on accept, so no onAccepted lives here.
    // =====================================================================
    ColorDialog {
        id: zoneColorDialog

        options: ColorDialog.ShowAlphaChannel
        title: PlacementI18n.i18n("Choose Zone Color")
    }

    // Hold the back and forward input of the window while a dialog of the
    // page is open, so page stepping cannot swap the page out from under it.
    // The same pattern as RulesPage, for every dialog of this page.
    readonly property bool anyModalOpen: zoneColorDialog.visible || fontPickerDialog.visible
    onAnyModalOpenChanged: {
        PlacementWindow.holdHistoryInput(root, root, anyModalOpen);
    }
    // Release the hold when the page goes (RulesPage's own teardown pattern).
    Component.onDestruction: {
        PlacementWindow.holdHistoryInput(root, root, false);
    }

    FontPickerDialog {
        id: fontPickerDialog

        // The font of a zone label with no family of its own in the plain
        // overlay. A zone shader draws that label in the font of the process.
        defaultFamily: Design.Metrics.fontMono
        fonts: root.controller.parts.fonts
        onAccepted: {
            root.controller.values.labelFontFamily = selectedFamily;
            root.controller.values.labelFontWeight = selectedWeight;
            root.controller.values.labelFontItalic = selectedItalic;
            root.controller.values.labelFontUnderline = selectedUnderline;
            root.controller.values.labelFontStrikeout = selectedStrikeout;
        }
    }
}
