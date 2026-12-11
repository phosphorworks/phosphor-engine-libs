// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

// Reusable "Window filtering" card — the exclude-transient toggle plus the two
// minimum-size spin boxes shared by the General, Animations, and Decorations
// pages. Each host binds the values to its own settings group and wires the
// change signals, so the values stay independent per feature while the UI is
// defined once. The animations host also supplies an extra notifications/OSD
// row through `insertAfterTransient`, and the General host hides the transient
// row through `showTransientRow`.
//
// Host-driven: this component holds no settings state of its own. Values come in
// as properties; edits go out as signals. Descriptions and accessible names are
// host-provided so each feature keeps its own wording (and its translations stay
// in the host page).
SettingsCard {
    id: card

    headerText: PlacementI18n.i18n("Window filtering")
    searchAnchor: "windowFiltering"
    collapsible: true

    // ── Exclude-transient toggle ──
    // False drops the row for a host whose feature has no working transient
    // filter. The card then leads with whatever follows it. An
    // `insertAfterTransient` row supplies its own leading separator for the
    // transient row above it, so a host that hides the row supplies no insert.
    property bool showTransientRow: true
    property bool excludeTransient: false
    property string transientDescription: ""
    property string transientAccessibleName: ""
    signal excludeTransientToggled(bool value)

    // ── Optional extra row, inserted between the transient toggle and the
    // minimum-width row (the Animations page uses it for notifications/OSD). ──
    property Component insertAfterTransient: null

    // ── Minimum width / height ──
    property int minWidth: 0
    property int minHeight: 0
    property int minWidthFrom: 0
    property int minWidthTo: 2000
    property int minHeightFrom: 0
    property int minHeightTo: 2000
    // Shown when the value is > 0; the disabled variant is shown at 0 ("Off").
    property string minWidthDescription: ""
    property string minWidthDisabledDescription: ""
    property string minHeightDescription: ""
    property string minHeightDisabledDescription: ""
    property string minWidthAccessibleName: ""
    property string minHeightAccessibleName: ""
    signal minWidthModified(int value)
    signal minHeightModified(int value)

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        // Built only when shown, so a host that hides it registers no
        // `excludeTransient` reveal anchor on its page either.
        Loader {
            Layout.fillWidth: true
            active: card.showTransientRow
            visible: active

            sourceComponent: SettingsRow {
                title: PlacementI18n.i18n("Exclude transient windows")
                description: card.transientDescription
                searchAnchor: "excludeTransient"

                SettingsSwitch {
                    checked: card.excludeTransient
                    accessibleName: card.transientAccessibleName
                    onToggled: function (newValue) {
                        card.excludeTransientToggled(newValue);
                    }
                }
            }
        }

        // Extra host-supplied content (e.g. the animations notifications/OSD
        // toggle), inserted between the transient toggle and the size rows. The
        // component supplies its own leading separator so it composes with the
        // transient row above without a dangling divider.
        Loader {
            Layout.fillWidth: true
            active: card.insertAfterTransient !== null
            visible: active
            sourceComponent: card.insertAfterTransient
        }

        // Divides the rows above from the size rows, so it goes when nothing
        // is above.
        SettingsSeparator {
            enabled: card.showTransientRow || card.insertAfterTransient !== null
        }

        SettingsRow {
            title: PlacementI18n.i18n("Minimum window width")
            searchAnchor: "minimumWindowWidth"
            description: card.minWidth === 0 ? card.minWidthDisabledDescription : card.minWidthDescription

            SettingsSpinBox {
                id: minWidthSpin

                // Schema-driven bounds — literal bounds would silently truncate
                // a saved value outside the literal range when the SpinBox
                // clamped the bound `value` on render.
                from: card.minWidthFrom
                to: card.minWidthTo
                stepSize: 10
                // Feed value through a guarded Binding so a host-side config
                // change keeps refreshing the control: a plain `value:` binding
                // is destroyed by SettingsSpinBox's own edit echo after the
                // first edit. RestoreNone + the focus gate keeps a live edit
                // from being clobbered.
                Binding on value {
                    value: card.minWidth
                    when: !minWidthSpin.editing
                    restoreMode: Binding.RestoreNone
                }
                // textFromValue already emits the localized "%1 px" suffix;
                // suppress SettingsSpinBox's default "px" Label so the value
                // reads "100 px" rather than "100 px px" (and "Off" not "Off px").
                unitText: ""
                accessibleName: card.minWidthAccessibleName
                onValueModified: value => {
                    card.minWidthModified(value);
                }
                textFromValue: function (value) {
                    return value === 0 ? PlacementI18n.i18n("Off") : PlacementI18n.i18nc("pixel-unit suffix in spin box", "%1 px", value);
                }
            }
        }

        SettingsSeparator {}

        SettingsRow {
            title: PlacementI18n.i18n("Minimum window height")
            searchAnchor: "minimumWindowHeight"
            description: card.minHeight === 0 ? card.minHeightDisabledDescription : card.minHeightDescription

            SettingsSpinBox {
                id: minHeightSpin

                from: card.minHeightFrom
                to: card.minHeightTo
                stepSize: 10
                // See minWidthSpin: guarded Binding so a host-side config change
                // keeps refreshing after the first edit destroys a plain binding.
                Binding on value {
                    value: card.minHeight
                    when: !minHeightSpin.editing
                    restoreMode: Binding.RestoreNone
                }
                unitText: ""
                accessibleName: card.minHeightAccessibleName
                onValueModified: value => {
                    card.minHeightModified(value);
                }
                textFromValue: function (value) {
                    return value === 0 ? PlacementI18n.i18n("Off") : PlacementI18n.i18nc("pixel-unit suffix in spin box", "%1 px", value);
                }
            }
        }
    }
}
