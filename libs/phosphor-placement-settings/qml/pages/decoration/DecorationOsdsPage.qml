// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Decoration → OSDs. Viewport-virtualized by DecorationSurfaceCardList; thin
// model declaration like the animation sub-pages. The OSD surface is its own
// root card whose toggle engages/clears the "osd" override (OFF inherits
// the empty baseline, rendering the OSD undecorated). No title bar.
DecorationSurfaceCardList {
    Accessible.name: PlacementI18n.i18n("OSD decoration surface")
    headerText: PlacementI18n.i18n("Decoration for the on-screen display.")
    surfaceModel: [
        {
            "surfacePath": "osd",
            "cardLabel": PlacementI18n.i18n("On-Screen Display"),
            "alwaysEnabled": false,
            "isParentNode": false
        }
    ]
}
