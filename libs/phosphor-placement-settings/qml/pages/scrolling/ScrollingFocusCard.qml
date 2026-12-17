// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// QtQuick is load-bearing here: the Accessible attached type on the centering
// combo box below comes from it, not from Layouts or Kirigami.
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The scrolling Focus and view card, the peer of TilingFocusCard and
 * SnappingFocusCard. Alongside the two focus rows those siblings carry, it
 * holds the viewport rows the strip needs: how the view follows the focused
 * column, how a column at the screen edge is shown (crop versus resize), and
 * the two wheel chords ("scroll keys") that drive the strip. All belong with
 * focus rather than on a page of their own, so the card hosts them and the
 * former Scrolling → View leaf is gone. Which way the strip runs is the Strip
 * direction card above this one, which moved out to take a per-monitor scope
 * chip.
 *
 * The hosting page passes its ConfigPage in, and each row binds its setting
 * by anchor. App-wide only, matching the tiling/snapping window pages:
 * per-context centering is a rules job (the SetCenterFocusedColumn context
 * action), not a per-monitor chip. The two scroll-key rows bind the
 * `triggers` part of the page (ScrollingTriggers), because trigger lists
 * need the bitmask/enum conversion, exactly as the drag re-insert card's
 * trigger row does.
 */
SettingsCard {
    id: root

    /// The ConfigPage of the hosting page.
    required property QtObject controller

    headerText: PlacementI18n.i18n("Focus and view")
    searchAnchor: "scrollingFocus"
    collapsible: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        SettingsRow {
            title: PlacementI18n.i18n("Center the focused column")
            searchAnchor: "centerFocusedColumn"
            description: PlacementI18n.i18nc("the words Never, Always, and On overflow must match the option labels shown in the picker beside this text", "With Never, the strip stays still until the focused column or its linked group would leave the screen. With Always, the focused column or its fitting linked group parks in the middle. With On overflow, it centers only once the strip runs past the edge of the screen.")

            ConfigComboBox {
                Accessible.name: PlacementI18n.i18n("Center the focused column")
                controller: root.controller
                anchor: "centerFocusedColumn"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Center a lone column")
            searchAnchor: "alwaysCenterSingleColumn"
            description: PlacementI18n.i18nc("the quoted phrase Center the focused column and the word Never must match the sibling row's title and option label", "When the strip holds a single column or one linked group that fits, center it even when Center the focused column is set to Never.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Center a lone column")
                controller: root.controller
                anchor: "alwaysCenterSingleColumn"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Crop columns at the screen edge")
            searchAnchor: "cropStraddlers"
            description: PlacementI18n.i18n("When this is on, a column at the screen edge keeps its full size and is cut off at the edge. When it is off, a column at an edge with another monitor past it shrinks to fit, or slides away once too little of it is left. At an edge with no monitor past it, the column keeps its full size. Cropping stops fullscreen video and games from being sent straight to the screen, so they use more power while any screen uses scrolling.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Crop columns at the screen edge")
                controller: root.controller
                anchor: "cropStraddlers"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Focus new windows")
            searchAnchor: "scrollingFocusNewWindows"
            description: PlacementI18n.i18n("Focus a window when it opens.")

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Focus newly opened windows")
                controller: root.controller
                anchor: "scrollingFocusNewWindows"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Focus follows mouse")
            searchAnchor: "scrollingFocusFollowsMouse"
            description: PlacementI18n.i18n("Moving the mouse pointer over a window gives it focus.")

            ConfigSwitch {
                id: focusFollowsMouseSwitch

                accessibleName: PlacementI18n.i18n("Focus follows mouse pointer")
                controller: root.controller
                anchor: "scrollingFocusFollowsMouse"
            }
        }

        // Dependent row: it hugs the switch that gates it, with no separator
        // between them, and stays visible while disabled so a deep link can
        // still reveal its anchor. Same caveat as the scroll-key rows below.
        SettingsRow {
            title: PlacementI18n.i18n("Limit how far the strip scrolls")
            searchAnchor: "scrollingFocusFollowsMouseMaxScroll"
            description: PlacementI18n.i18n("Moving the pointer onto a column that is partly off screen scrolls the strip to bring it in. When that scroll would be longer than this share of the work area along the strip, the pointer is ignored and focus stays put. At 100% nothing is ignored.")
            enabled: focusFollowsMouseSwitch.checked
            visible: true

            ConfigIntPercentSlider {
                accessibleName: PlacementI18n.i18n("Limit how far the strip scrolls")
                tickMarkStepSize: 5
                controller: root.controller
                anchor: "scrollingFocusFollowsMouseMaxScroll"
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Scroll the strip with the mouse wheel")
            searchAnchor: "wheelFocusEnabled"
            description: PlacementI18n.i18n("Turn the wheel with a scroll key held to move along the strip. When this is off, both scroll keys are left to the compositor.")

            ConfigSwitch {
                id: wheelEnabledSwitch

                accessibleName: PlacementI18n.i18n("Scroll the strip with the mouse wheel")
                controller: root.controller
                anchor: "wheelFocusEnabled"
            }
        }

        // Both lists holding the same chord is legal, and the effect resolves
        // it the same way every time (focus wins), but the view binding is
        // then dead and nothing else on the page would say so.
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Warning
            text: PlacementI18n.i18n("Both scroll keys use the same chord, so the view scroll key never runs. Give them different chords to use both.")
            visible: root.controller.parts.triggers.wheelTriggersCollide && wheelEnabledSwitch.checked
        }

        // The two scroll keys hug the switch that gates them, and stay
        // visible while disabled so a deep link can still reveal their
        // anchors.
        //
        // CAVEAT for all three of the rows that follow (both scroll keys and
        // the invert row), and for the scroll-cap row above that points here:
        // the sanctioned `visible: true` idiom drops BOTH of SettingsRow's
        // gates, so marking any of them advancedOnly later would silently
        // keep it visible in simple mode. Re-plumb the visible binding if
        // that curation ever happens.
        SettingsRow {
            title: PlacementI18n.i18n("Scroll key for column focus")
            searchAnchor: "wheelFocusTriggers"
            description: PlacementI18n.i18n("Hold this and turn the wheel to move focus from column to column.")
            enabled: wheelEnabledSwitch.checked
            visible: true

            ModifierAndMouseCheckBoxes {
                width: TriggerLabels.editorPreferredWidth
                // Same capture as the drag trigger rows: a chord is either a
                // modifier combination or a single mouse button, never both
                // at once. That either-or shape is what keeps the exact
                // matcher unambiguous. Modifiers compare exactly, so a
                // modifier-only chord and a button-only chord can never
                // satisfy each other. canonicalWheelTriggerList mirrors the
                // shape in storage.
                acceptMode: acceptModeAll
                accessibleContext: PlacementI18n.i18nc("@info:accessibility a sentence fragment substituted into 'Remove trigger for %1' and 'Reset %1 to defaults'", "the column focus scroll key")
                triggers: root.controller.parts.triggers.scrollingWheelFocusTriggers
                defaultTriggers: root.controller.parts.triggers.defaultScrollingWheelFocusTriggers
                tooltipEnabled: false
                onTriggersModified: triggers => {
                    root.controller.parts.triggers.scrollingWheelFocusTriggers = triggers;
                }
            }
        }

        SettingsRow {
            title: PlacementI18n.i18n("Scroll key for the view")
            searchAnchor: "wheelViewTriggers"
            description: PlacementI18n.i18n("Hold this and turn the wheel to move the view along the strip without changing which column has focus.")
            enabled: wheelEnabledSwitch.checked
            visible: true

            ModifierAndMouseCheckBoxes {
                width: TriggerLabels.editorPreferredWidth
                // Same either-or capture as the focus row above.
                acceptMode: acceptModeAll
                accessibleContext: PlacementI18n.i18nc("@info:accessibility a sentence fragment substituted into 'Remove trigger for %1' and 'Reset %1 to defaults'", "the view scroll key")
                triggers: root.controller.parts.triggers.scrollingWheelViewTriggers
                defaultTriggers: root.controller.parts.triggers.defaultScrollingWheelViewTriggers
                tooltipEnabled: false
                onTriggersModified: triggers => {
                    root.controller.parts.triggers.scrollingWheelViewTriggers = triggers;
                }
            }
        }

        // Dependent row: it hugs the row that gates it (no separator between
        // them, the card's convention) and stays visible while disabled rather
        // than taking SettingsRow's default collapse, because it carries a
        // search anchor a deep link must reveal. See the caveat above the two
        // scroll-key rows for what the `visible: true` override costs.
        SettingsRow {
            title: PlacementI18n.i18n("Invert wheel direction")
            searchAnchor: "wheelFocusInverted"
            description: PlacementI18n.i18n("Scrolling down moves toward the start of the strip instead of the end, for both scroll keys.")
            enabled: wheelEnabledSwitch.checked
            visible: true

            ConfigSwitch {
                accessibleName: PlacementI18n.i18n("Invert wheel direction")
                controller: root.controller
                anchor: "wheelFocusInverted"
            }
        }
    }
}
