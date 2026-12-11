// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Animations → General — global defaults that apply to every event.
 *
 * This is the "global" branch of the inheritance tree: any sub-page event
 * without its own override falls back through its category up to here.
 * Edits route through `PlacementContext.settings.animation*` (the existing config-driven
 * `Global` profile in `kSettingsDrivenProfilePaths`), not through the
 * per-event override tree, so this page intentionally bypasses
 * `AnimationsPageController.setOverride` and writes through the same
 * `Settings::animationProfile` Q_PROPERTYs the legacy General > Animations
 * card has always used.
 *
 * The enable toggle and the curve / timing-mode / duration editor live in
 * the shared GlobalTimingDefaultsCard (also hosted by the simple-mode
 * Animations page), which owns the spring-string encode/parse round-trip
 * and the per-axis caching that preserves an easing curve across a Spring
 * preview. This page adds the sequencing, stagger and minimum-distance rows
 * to that card as default children, plus the animation window filter below
 * it.
 *
 * The switch and the filter settings bind through `controller.values`. The
 * sequencing, stagger and minimum-distance rows are fields of the global
 * motion Profile blob: they write through the per-field setters of Settings
 * (`PlacementContext.settings`), which merge and clamp each field, and read their bounds
 * from the `animationConstants` part.
 */
SettingsFlickable {
    id: page

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context. `controller` is this page's ConfigPage
    // (animationsGeneralPageEntries()). settingsApp is declared even though
    // this page does not read it: PageHost passes it to every such page.
    required property QtObject controller
    required property ApplicationController settingsApp

    readonly property var constants: page.controller.parts.animationConstants

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Information
            // Kirigami.InlineMessage defaults to hidden; opt in explicitly.
            visible: true
            text: PlacementI18n.i18n("These defaults apply to every animation event unless a sub-page (Windows, OSDs, Desktops, etc.) defines its own override.")
        }

        GlobalTimingDefaultsCard {
            id: defaultsCard

            Layout.fillWidth: true
            cardSettings: PlacementContext.settings
            controller: page.controller
            collapsible: true

            SettingsSeparator {}

            SettingsRow {
                title: PlacementI18n.i18n("Multiple windows")
                searchAnchor: "multipleWindows"
                description: PlacementI18n.i18n("How to animate when moving several windows at once")

                WideComboBox {
                    id: sequenceModeCombo

                    // The combo index IS the SequenceMode value, so no mapping
                    // table is needed in either direction. Named here because
                    // the "Stagger delay" row below gates on the same value and
                    // would otherwise read as a bare literal.
                    readonly property int cascadeMode: 1

                    Accessible.name: PlacementI18n.i18n("Multiple windows")
                    enabled: defaultsCard.toggleChecked
                    model: [PlacementI18n.i18n("All at once"), PlacementI18n.i18n("One by one")]
                    onActivated: index => {
                        PlacementContext.settings.animationSequenceMode = index;
                    }

                    // Guarded Binding so a user activation can't sever the
                    // binding and a config change keeps refreshing the
                    // control. RestoreNone + the popup gate keeps an open
                    // dropdown from being clobbered mid-selection.
                    Binding on currentIndex {
                        value: PlacementContext.settings.animationSequenceMode
                        when: !sequenceModeCombo.popup.visible
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingsRow {
                visible: PlacementContext.settings.animationSequenceMode === sequenceModeCombo.cascadeMode
                title: PlacementI18n.i18n("Stagger delay")
                searchAnchor: "staggerDelay"
                description: PlacementI18n.i18n("Pause between each window's animation start")

                SettingsSlider {
                    accessibleName: PlacementI18n.i18n("Stagger delay")
                    enabled: defaultsCard.toggleChecked
                    from: page.constants.staggerIntervalMin
                    to: page.constants.staggerIntervalMax
                    stepSize: 10
                    value: PlacementContext.settings.animationStaggerInterval
                    valueSuffix: " " + PlacementI18n.i18nc("milliseconds, unit appended to a slider value", "ms")
                    labelWidth: Kirigami.Units.gridUnit * 4
                    onMoved: value => {
                        PlacementContext.settings.animationStaggerInterval = Math.round(value);
                    }
                }
            }

            SettingsSeparator {}

            SettingsRow {
                title: PlacementI18n.i18n("Minimum distance")
                searchAnchor: "minimumDistance"
                description: PlacementContext.settings.animationMinDistance === 0 ? PlacementI18n.i18n("Always animates with no distance threshold") : PlacementI18n.i18n("Skip animation when geometry changes less than this")

                SettingsSpinBox {
                    id: minDistanceSpin

                    accessibleName: PlacementI18n.i18n("Minimum distance")
                    enabled: defaultsCard.toggleChecked
                    from: page.constants.minDistanceMin
                    to: page.constants.minDistanceMax
                    stepSize: 5
                    // Feed value through a guarded Binding so a config change
                    // keeps refreshing the control: a plain `value:` binding is
                    // destroyed by SettingsSpinBox's own edit echo after the
                    // first edit. RestoreNone + the focus gate keeps a live edit
                    // from being clobbered.
                    Binding on value {
                        value: PlacementContext.settings.animationMinDistance
                        when: !minDistanceSpin.editing
                        restoreMode: Binding.RestoreNone
                    }
                    // Match the "zero = disabled, otherwise px" treatment used
                    // by the Minimum window width / height spinboxes below so
                    // the user sees a consistent "Off" / "%1 px" rendering
                    // across every threshold-with-disable spinbox on the page.
                    unitText: ""
                    onValueModified: value => {
                        PlacementContext.settings.animationMinDistance = value;
                    }
                    textFromValue: function (value) {
                        return value === 0 ? PlacementI18n.i18n("Off") : PlacementI18n.i18nc("pixel-unit suffix in spin box", "%1 px", value);
                    }
                }
            }
        }

        // ── Window Filtering ─────────────────────────────────────────
        // Animation-global gating: which windows are eligible for any
        // animation at all. Relocated here from the old Animations App
        // Rules page — these are global config toggles, not per-window
        // rules, so they belong on the General page. Per-window
        // overrides now live on the unified Rules page. The card carries its
        // own explainer banner, so both hosts get it from one declaration.
        AnimationWindowFilterCard {
            controller: page.controller
        }
    }
}
