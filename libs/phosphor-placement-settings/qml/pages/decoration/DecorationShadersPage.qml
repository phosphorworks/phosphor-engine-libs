// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Decoration → Shaders: the browser of installed decoration packs.
 *
 * Thin wrapper around the pack-agnostic `ShaderBrowserPage` (the same
 * component behind Animations → Shaders and Snapping → Shaders). This
 * file only provides the bridge (the DecorationPageController surface)
 * and decoration-domain copy.
 *
 * Both decoration pack families are listed: surface packs and pointer packs.
 * The Type axis separates them.
 *
 * Per-surface pack assignment lives in each surface card's chain editor;
 * this page exists so users can survey what's installed, see parameter
 * metadata, and drop in their own packs.
 */
ShaderBrowserPage {
    id: page

    // PageHost sets both before the page's bindings run, because this page's registry entry passes
    // context. `controller` is this page's ConfigPage, with the decoration controller as the
    // `shaders` part, and the surface and pointer presets as the `presets` and `pointerPresets`
    // parts. settingsApp is declared even though this page does not read it: PageHost
    // passes it to every such page.
    required property QtObject controller
    required property ApplicationController settingsApp

    bridge: page.controller.parts.shaders
    presets: page.controller.parts.presets
    pointerPresets: page.controller.parts.pointerPresets
    settingsCategory: "DecorationShadersFilterBar"
    infoBannerText: PlacementI18n.i18n("Browse installed decoration packs. Stack packs onto a surface's chain from the Windows, OSDs, Popups, Shell, and Pointer pages.")
    // Two pack families share this browser. Every row the decoration bridge
    // returns declares one of these as its type, so the Type filter, group-by
    // and card badge appear here and stay hidden on the single-family
    // browsers. The axis hides itself when only one type is installed.
    typeCatalog: [
        {
            "key": "surface",
            "label": PlacementI18n.i18nc("@item decoration pack family (windows, OSDs, popups, shell)", "Surface"),
            "order": 1
        },
        {
            "key": "pointer",
            "label": PlacementI18n.i18nc("@item decoration pack family (the mouse pointer)", "Pointer"),
            "order": 2
        }
    ]
    // "Places", not "surfaces": the usage list can include the global default
    // chain (set over D-Bus), which is not a surface.
    usageHeaderTextFn: function (count) {
        return PlacementI18n.i18ncp("@info shader usage section header (decoration)", "Used in %n place", "Used in %n places", count);
    }
    usageChipTextFn: function (count) {
        return PlacementI18n.i18ncp("@info shader usage chip (decoration)", "%n place", "%n places", count);
    }
}
