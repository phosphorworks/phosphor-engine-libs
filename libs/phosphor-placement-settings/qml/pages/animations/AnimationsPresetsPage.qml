// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Animations → Presets: built-in and user curve / spring presets.
 *
 * Mirrors PR #291's two-pane layout (Easing / Spring × Built-in / User).
 * Built-ins live in the CurvePresets singleton; user presets are read
 * from `~/.local/share/phosphor-works/profiles/` via
 * `AnimationsPageController.userPresets()` (file-per-preset, name field
 * disambiguates from per-event override files).
 *
 * "Use as Default" routes through `PlacementContext.settings.animationEasingCurve`, which is
 * the existing config-driven Global path, and additionally through
 * `animationDuration` when the preset carries one (user easing presets do;
 * built-ins and spring presets do not). For a spring preset the curve string is
 * the wire form `"spring:omega,zeta"`; the Settings::animationProfile getter
 * routes it through CurveRegistry like any other curve string.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context. `controller` is this page's ConfigPage,
    // with the animations controller as its `shaders` part. settingsApp is
    // declared even though this page does not read it: PageHost passes it to
    // every such page.
    required property QtObject controller
    required property ApplicationController settingsApp

    readonly property QtObject shaders: root.controller.parts.shaders
    // Refresh hook bound to the controller signal below. The list is loaded
    // from a Q_INVOKABLE. QML can't observe the controller's internal state
    // through that boundary, so the Connections block below manually
    // reassigns `userPresetsList` whenever the controller emits a change
    // signal. The cached `_easingUserPresets` / `_springUserPresets`
    // bindings re-evaluate from the new list automatically.
    property var userPresetsList: root.shaders.userPresets()
    // QVariantList from C++
    readonly property var _easingUserPresets: filterUserPresets(false)
    // QVariantList from C++
    readonly property var _springUserPresets: filterUserPresets(true)
    /// Name of the preset whose delete is in flight, empty when none. A
    /// string rather than a bool so only the affected row disables while
    /// userPresetsChanged confirms the removal.
    property string _deletingPresetName: ""

    function isSpringEntry(curveStr) {
        return typeof curveStr === "string" && curveStr.indexOf("spring:") === 0;
    }

    // Filter user presets by easing/spring AND keep the preset name +
    // payload in one entry the QML rows can bind to without further
    // shuffling.
    function filterUserPresets(wantSpring) {
        var result = [];
        for (var i = 0; i < userPresetsList.length; i++) {
            var entry = userPresetsList[i];
            var isSpring = isSpringEntry(entry.curve);
            if (isSpring === wantSpring)
                result.push(entry);
        }
        return result;
    }

    /// @p duration is optional: built-in presets carry none, and a spring
    /// preset deliberately stores none (it derives its own settle time). When a
    /// preset DOES carry one, applying it writes that duration too. Otherwise
    /// the duration a user saved with the curve was recorded and then silently
    /// ignored on every use, which is worse than not recording it.
    // The single predicate for "this preset carries a usable duration",
    // returning the value the write would use or -1. Both the row label and
    // applyAsDefault() go through it, so a row can never show a duration that
    // is then not written, or hide one that is. Entries come straight out of a
    // JSON file the user can hand-edit, so the type check is not optional:
    // `"500"` would otherwise pass `> 0` on its way to an int Q_PROPERTY.
    function _usableDuration(d) {
        return (typeof d === "number" && isFinite(d) && d > 0) ? Math.round(d) : -1;
    }

    function applyAsDefault(curveStr, duration) {
        // Global path is settings-driven (kSettingsDrivenProfilePaths in
        // src/runtime/engine/animation_profiles.cpp). Writing through the existing
        // animationEasingCurve Q_PROPERTY lets the daemon's
        // publishActiveAnimationProfile pick it up via the same wire
        // every other Global edit uses.
        PlacementContext.settings.animationEasingCurve = curveStr;
        const ms = root._usableDuration(duration);
        if (ms > 0)
            PlacementContext.settings.animationDuration = ms;
    }

    // `naturalContentHeight`, not `contentHeight`: reassigning userPresetsList
    // below swaps the JS-array models of both user-preset Repeaters, which
    // tears every delegate down for a few frames. See the model-swap scroll
    // guard in SettingsFlickable.
    naturalContentHeight: content.implicitHeight
    clip: true

    Connections {
        function onUserPresetsChanged() {
            // Hold the current height across the delegate teardown the model
            // swap causes, or the page snaps to the top whenever a preset is
            // saved or deleted while scrolled down.
            root.holdContentHeight();
            root.userPresetsList = root.shaders.userPresets();
            root._deletingPresetName = "";
        }

        target: root.shaders
    }

    /// ONE page-level dialog for both preset lists, opened with the target
    /// name captured on `presetName` (the convention LayoutBrowserPage /
    /// ShaderSetsPage / ProfilesPage use). The previous shape (a
    /// PromptDialog INSIDE each Repeater delegate) meant any external write
    /// to the profiles dir rebuilt the model and destroyed a delegate with
    /// its popup still open (the Qt6 popup-teardown hazard), and its
    /// onDiscarded read modelData off a delegate possibly mid-teardown.
    Kirigami.PromptDialog {
        id: deletePresetConfirm

        property string presetName: ""

        title: PlacementI18n.i18n("Delete preset?")
        subtitle: PlacementI18n.i18n("“%1” will be permanently removed.", presetName)
        standardButtons: Kirigami.Dialog.Discard | Kirigami.Dialog.Cancel
        onDiscarded: {
            // Block the row until userPresetsChanged confirms the removal.
            // removeUserPreset returns false on rare disk failures (file
            // race / permissions) and emits no signal in that case. Without
            // restoring the guard here the row would lock forever.
            root._deletingPresetName = presetName;
            if (!root.shaders.removeUserPreset(presetName))
                root._deletingPresetName = "";

            deletePresetConfirm.close();
        }
    }

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // ════════════════ EASING PRESETS ════════════════
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Easing presets")
            searchAnchor: "easingPresets"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                // Built-ins
                Repeater {
                    model: CurvePresets.quickPresets

                    delegate: RowLayout {
                        required property var modelData

                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.largeSpacing
                        Layout.rightMargin: Kirigami.Units.largeSpacing
                        spacing: Kirigami.Units.smallSpacing

                        CurveThumbnail {
                            implicitWidth: Kirigami.Units.gridUnit * 5
                            implicitHeight: Kirigami.Units.gridUnit * 3
                            curve: modelData.curve
                            timingMode: CurvePresets.timingModeEasing
                            Accessible.name: PlacementI18n.i18n("Curve preview for %1", modelData.label)
                        }

                        Label {
                            Layout.fillWidth: true
                            text: modelData.label
                            color: Kirigami.Theme.textColor
                        }

                        Label {
                            // Through _usableDuration like the user rows, so
                            // the row-shows-what-the-write-does invariant the
                            // predicate documents holds here too. quickPresets
                            // carry no duration today, so this renders the
                            // bare curve, but a future duration-bearing
                            // built-in cannot silently diverge.
                            readonly property int usableDuration: root._usableDuration(modelData.duration)
                            text: usableDuration > 0 ? PlacementI18n.i18nc("curve, then duration in milliseconds", "%1 · %2 ms", modelData.curve, usableDuration) : modelData.curve
                            color: Kirigami.Theme.disabledTextColor
                            font.pointSize: SmallText.pointSize
                        }

                        Button {
                            Accessible.name: PlacementI18n.i18n("Use %1 as default", modelData.label)
                            text: PlacementI18n.i18n("Use as default")
                            onClicked: root.applyAsDefault(modelData.curve, modelData.duration)
                        }
                    }
                }

                // User presets
                SettingsSeparator {
                    visible: root._easingUserPresets.length > 0
                }

                Repeater {
                    model: root._easingUserPresets

                    delegate: RowLayout {
                        required property var modelData

                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.largeSpacing
                        Layout.rightMargin: Kirigami.Units.largeSpacing
                        spacing: Kirigami.Units.smallSpacing

                        CurveThumbnail {
                            implicitWidth: Kirigami.Units.gridUnit * 5
                            implicitHeight: Kirigami.Units.gridUnit * 3
                            curve: modelData.curve || CurvePresets.defaultEasingCurve
                            timingMode: CurvePresets.timingModeEasing
                            Accessible.name: PlacementI18n.i18n("Curve preview for %1", modelData.name)
                        }

                        Label {
                            Layout.fillWidth: true
                            // Through i18nc so the marker can be repositioned
                            // for RTL; the star is what visually distinguishes
                            // a user preset from the built-in rows above, so
                            // Accessible.name spells the distinction out.
                            text: PlacementI18n.i18nc("marks a user-created preset", "★ %1", modelData.name)
                            Accessible.name: PlacementI18n.i18n("User preset %1", modelData.name)
                            color: Kirigami.Theme.textColor
                        }

                        Label {
                            // Names the duration when the preset carries one:
                            // "Use as Default" writes it, so it has to be
                            // visible before the click.
                            text: root._usableDuration(modelData.duration) > 0 ? PlacementI18n.i18nc("curve, then duration in milliseconds", "%1 · %2 ms", modelData.curve || "", root._usableDuration(modelData.duration)) : (modelData.curve || "")
                            color: Kirigami.Theme.disabledTextColor
                            font.pointSize: SmallText.pointSize
                        }

                        Button {
                            Accessible.name: PlacementI18n.i18n("Use %1 as default", modelData.name)
                            text: PlacementI18n.i18n("Use as default")
                            onClicked: root.applyAsDefault(modelData.curve, modelData.duration)
                        }

                        Button {
                            Accessible.name: PlacementI18n.i18n("Delete preset %1", modelData.name)
                            icon.name: "edit-delete"
                            display: AbstractButton.IconOnly
                            ToolTip.text: PlacementI18n.i18n("Delete preset")
                            ToolTip.visible: hovered
                            enabled: root._deletingPresetName !== modelData.name
                            onClicked: {
                                deletePresetConfirm.presetName = modelData.name;
                                deletePresetConfirm.open();
                            }
                        }
                    }
                }

                Label {
                    visible: root._easingUserPresets.length === 0
                    text: PlacementI18n.i18n("No custom easing presets yet. Use “Save as preset…” in the curve editor to create one.")
                    color: Kirigami.Theme.disabledTextColor
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    font.italic: true
                }
            }
        }

        // ════════════════ SPRING PRESETS ════════════════
        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Spring presets")
            searchAnchor: "springPresets"
            collapsible: true

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                // Built-ins
                Repeater {
                    model: CurvePresets.springPresets

                    delegate: RowLayout {
                        required property var modelData

                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.largeSpacing
                        Layout.rightMargin: Kirigami.Units.largeSpacing
                        spacing: Kirigami.Units.smallSpacing

                        CurveThumbnail {
                            implicitWidth: Kirigami.Units.gridUnit * 5
                            implicitHeight: Kirigami.Units.gridUnit * 3
                            timingMode: CurvePresets.timingModeSpring
                            curve: ""
                            omega: modelData.omega
                            zeta: modelData.zeta
                            Accessible.name: PlacementI18n.i18n("Spring preview for %1", modelData.label)
                        }

                        Label {
                            Layout.fillWidth: true
                            text: modelData.label
                            color: Kirigami.Theme.textColor
                        }

                        Label {
                            text: PlacementI18n.i18n("ω=%1 · ζ=%2", modelData.omega.toFixed(1), modelData.zeta.toFixed(2))
                            color: Kirigami.Theme.disabledTextColor
                            font.pointSize: SmallText.pointSize
                        }

                        Button {
                            Accessible.name: PlacementI18n.i18n("Use %1 as default", modelData.label)
                            text: PlacementI18n.i18n("Use as default")
                            onClicked: root.applyAsDefault("spring:" + modelData.omega.toFixed(2) + "," + modelData.zeta.toFixed(2))
                        }
                    }
                }

                // User presets
                SettingsSeparator {
                    visible: root._springUserPresets.length > 0
                }

                Repeater {
                    model: root._springUserPresets

                    delegate: RowLayout {
                        id: row

                        required property var modelData
                        readonly property var _spring: CurvePresets.parseSpring(modelData.curve)

                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.largeSpacing
                        Layout.rightMargin: Kirigami.Units.largeSpacing
                        spacing: Kirigami.Units.smallSpacing

                        CurveThumbnail {
                            implicitWidth: Kirigami.Units.gridUnit * 5
                            implicitHeight: Kirigami.Units.gridUnit * 3
                            timingMode: CurvePresets.timingModeSpring
                            curve: ""
                            omega: row._spring.omega
                            zeta: row._spring.zeta
                            Accessible.name: PlacementI18n.i18n("Spring preview for %1", modelData.name)
                        }

                        Label {
                            Layout.fillWidth: true
                            // Same marker treatment as the easing list above.
                            text: PlacementI18n.i18nc("marks a user-created preset", "★ %1", modelData.name)
                            Accessible.name: PlacementI18n.i18n("User preset %1", modelData.name)
                            color: Kirigami.Theme.textColor
                        }

                        Label {
                            text: PlacementI18n.i18n("ω=%1 · ζ=%2", row._spring.omega.toFixed(1), row._spring.zeta.toFixed(2))
                            color: Kirigami.Theme.disabledTextColor
                            font.pointSize: SmallText.pointSize
                        }

                        Button {
                            Accessible.name: PlacementI18n.i18n("Use %1 as default", modelData.name)
                            text: PlacementI18n.i18n("Use as default")
                            // Curve only, like the built-in spring rows above.
                            // A spring settles on its own physics, so the row
                            // shows no duration, and must not write one a
                            // hand-edited file happens to carry.
                            onClicked: root.applyAsDefault(modelData.curve)
                        }

                        Button {
                            Accessible.name: PlacementI18n.i18n("Delete preset %1", modelData.name)
                            icon.name: "edit-delete"
                            display: AbstractButton.IconOnly
                            ToolTip.text: PlacementI18n.i18n("Delete preset")
                            ToolTip.visible: hovered
                            enabled: root._deletingPresetName !== modelData.name
                            onClicked: {
                                deletePresetConfirm.presetName = modelData.name;
                                deletePresetConfirm.open();
                            }
                        }
                    }
                }

                Label {
                    visible: root._springUserPresets.length === 0
                    text: PlacementI18n.i18n("No custom spring presets yet. Use “Save as preset…” in the curve editor to create one.")
                    color: Kirigami.Theme.disabledTextColor
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                    Layout.leftMargin: Kirigami.Units.largeSpacing
                    Layout.rightMargin: Kirigami.Units.largeSpacing
                    font.italic: true
                }
            }
        }
    }
}
