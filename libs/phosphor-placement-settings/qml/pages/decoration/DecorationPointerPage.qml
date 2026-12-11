// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// Decoration → Pointer. One card for the "pointer" surface, whose chain is
// stored in the same DecorationProfileTree as every other surface. The path is
// baseline-isolated (DecorationSurfaceRegistry.h), so it inherits nothing and
// the pointer stays undecorated until a pointer pack is added here.
DecorationSurfaceCardList {
    Accessible.name: PlacementI18n.i18n("Pointer decoration surface")
    headerText: PlacementI18n.i18n("Decoration for the mouse pointer.")
    surfaceModel: [
        {
            "surfacePath": "pointer",
            "cardLabel": PlacementI18n.i18n("Mouse Pointer"),
            "alwaysEnabled": false,
            "isParentNode": false
        }
    ]
}
