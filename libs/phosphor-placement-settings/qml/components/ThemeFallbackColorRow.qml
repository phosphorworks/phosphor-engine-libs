// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief One theme-fallback color row: a swatch, the hex, and a reset.
 *
 * The standard control for every color setting whose default is "follow a
 * system color", wrapped in SettingsRow chrome for the settings pages. A
 * stored SENTINEL value (empty string by default) means "follow", which no
 * plain color control can express, because a picker always has some color
 * selected. So the row pairs the swatch with an explicit Reset that clears
 * back to the sentinel, and previews the theme color it would fall back to
 * while it is unset. Without that pairing there would be no way back to the
 * default once a color had been picked.
 *
 * A host whose config key uses a different sentinel (the rules editor's
 * "accent") sets `sentinel` and `fallbackLabel` to match; the row itself
 * never interprets the value beyond comparing against the sentinel. Hosts
 * with different chrome use ThemeFallbackColorControl, the inner control
 * this row wraps, directly. One surface deliberately stays OFF this
 * pattern: the layout editor's per-zone color rows (editor/src
 * ColorPickerRow), whose "unset" convention is alpha == 0 behind a separate
 * useCustomColors gate. These are per-zone JSON overrides in another process,
 * not theme-fallback settings.
 *
 * The picker itself is PAGE-LEVEL and passed in rather than owned here: a page
 * rebuild while the dialog is open would destroy a row-scoped dialog and tear
 * the popup down under the user. (A card collapse would not, because
 * SettingsCard only drives its clip height and never destroys the subtree.) The accepted
 * handler is transient and self-disconnects, so several rows can share one
 * dialog without crossing wires.
 */
SettingsRow {
    id: root

    /// The stored value: a hex string, or `sentinel` for "follow the theme".
    property string storedColor: ""
    /// The stored value that means "follow the system color". Empty string
    /// for the config theme-fallback keys; a host key with a reserved token
    /// (e.g. "accent") overrides it.
    property string sentinel: ""
    /// What the label shows while the sentinel is stored, naming the system
    /// color being followed.
    property string fallbackLabel: PlacementI18n.i18n("Color scheme")
    /// What the Reset button announces and its tooltip says. The default
    /// composes the row title in, so a card hosting several color rows does
    /// not announce the same name for every Reset button.
    property string resetAccessibleName: PlacementI18n.i18nc("@action:button", "Reset %1 to the color scheme", root.title)
    property string resetToolTip: PlacementI18n.i18n("Follow the color scheme")
    /// Whether the Reset button exists at all. It is forwarded to the inner
    /// control so the two surfaces expose one API.
    property bool showReset: true
    /// What the indicator actually draws while storedColor is the sentinel.
    /// Shown as the swatch so the row previews the real result rather than a
    /// blank.
    property color themeColor: Kirigami.Theme.highlightColor
    /// The page-level ColorDialog (see the class note). Deliberately `var`
    /// rather than a typed `Dialog`: the row duck-types anything exposing
    /// accepted / rejected / selectedColor / open(), so a host can substitute
    /// its own picker without this file importing QtQuick.Dialogs.
    property var picker: null

    /// What a screen reader announces for the swatch. Defaults to the title
    /// with "color" appended, which reads correctly for a title naming the
    /// thing being colored ("Active tab" -> "Active tab color"). A host whose
    /// title already says "color" MUST override this, or the announcement
    /// stutters ("Fill color color").
    property string swatchAccessibleName: PlacementI18n.i18nc("@action:button", "%1 color", root.title)

    /// Emitted with the chosen `#AARRGGBB`, or the sentinel on reset.
    signal colorChosen(string hex)

    ThemeFallbackColorControl {
        storedColor: root.storedColor
        sentinel: root.sentinel
        fallbackLabel: root.fallbackLabel
        resetAccessibleName: root.resetAccessibleName
        resetToolTip: root.resetToolTip
        showReset: root.showReset
        themeColor: root.themeColor
        picker: root.picker
        swatchAccessibleName: root.swatchAccessibleName
        onColorChosen: function (hex) {
            root.colorChosen(hex);
        }
    }
}
