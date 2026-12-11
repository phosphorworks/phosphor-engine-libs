// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

/**
 * @brief Decorations → Library → Sets.
 *
 * A decoration set is a snapshot of the decoration profile tree (every
 * per-surface override) persisted as one JSON file under
 * `~/.local/share/phosphor-works/decorationsets/<slug>.json`. Applying a set
 * merges: surfaces it covers are replaced, surfaces it does not cover keep
 * their current chains.
 *
 * Everything below is domain copy over the shared ShaderSetsPage.
 */
ShaderSetsPage {
    saveAnchor: "saveDecorationSet"
    importAnchor: "importDecorationSets"
    savedAnchor: "savedDecorationSets"

    infoBannerText: PlacementI18n.i18n("A set bundles your per-surface pack chains into one shareable JSON file. Applying a set merges into your current decoration. Surfaces it doesn't cover are left unchanged.")
    saveDescription: PlacementI18n.i18n("Capture every per-surface override as a named set.")

    // Coverage chips are keyed on the root segment of a surface path
    // ("window.tiled" → "window"), matching the five Decoration surface pages.
    // A root with no case here renders its raw untranslated token, so a new
    // surface root needs a case added the same day it ships.
    coverageLabel: function (token) {
        switch (token) {
        case "window":
            return PlacementI18n.i18nc("@label decoration surface group", "Windows");
        case "osd":
            return PlacementI18n.i18nc("@label decoration surface group", "OSDs");
        case "popup":
            return PlacementI18n.i18nc("@label decoration surface group", "Popups");
        case "shell":
            return PlacementI18n.i18nc("@label decoration surface group", "Desktop shell");
        case "pointer":
            return PlacementI18n.i18nc("@label decoration surface group", "Pointer");
        default:
            return token;
        }
    }
    // Title-case noun, matching the Rules list's badge convention.
    coverageCountLabel: function (count) {
        return PlacementI18n.i18np("%n Surface", "%n Surfaces", count);
    }
    applySubtitleFor: function (name) {
        return PlacementI18n.i18n("“%1” will replace the decoration on every surface it covers. The change is not saved yet, so Discard still undoes it.", name);
    }
}
