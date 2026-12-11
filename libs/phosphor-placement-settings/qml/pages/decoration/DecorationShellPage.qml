// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Decoration → Shell. Viewport-virtualized by DecorationSurfaceCardList. It is
// a thin model declaration like the other decoration sub-pages, with
// PlacementI18n.i18n() labels in QML.
//
// Unlike the window surfaces, these surfaces belong to the desktop shell, not
// to a managed window. The `shell` subtree is baseline-isolated: it never
// inherits the global default chain. None of these surfaces honors the plain
// border and opacity settings or the window rules. There is no separate enable
// toggle. A pack chain set here is the only decoration of these surfaces.
// "All Shell Surfaces" (path "shell") is the category root card,
// which each surface can override through the DecorationProfileTree walk-up.
DecorationSurfaceCardList {
    Accessible.name: PlacementI18n.i18n("Shell decoration surfaces")
    headerText: PlacementI18n.i18n("Decoration for the panels and applet popups of the desktop shell. The global default decoration never applies to them. They have no decoration until you pick one here.")
    surfaceModel: [
        {
            "surfacePath": "shell",
            "cardLabel": PlacementI18n.i18nc("@item the category root card that every shell surface inherits from", "All Shell Surfaces"),
            "alwaysEnabled": false,
            "isParentNode": true
        },
        {
            "surfacePath": "shell.panel",
            "cardLabel": PlacementI18n.i18n("Panels"),
            "alwaysEnabled": false,
            "isParentNode": false
        },
        {
            "surfacePath": "shell.appletPopup",
            "cardLabel": PlacementI18n.i18n("Applet Popups"),
            "alwaysEnabled": false,
            "isParentNode": false
        }
    ]
}
