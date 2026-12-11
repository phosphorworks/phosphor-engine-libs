// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

OrderingPage {
    headerText: PlacementI18n.i18n("Tiling algorithm priority")
    infoText: PlacementI18n.i18n("Set the priority order for algorithms when cycling with keyboard shortcuts and in the zone selector popup. Drag rows or use the arrow buttons to reorder.")
    emptyText: PlacementI18n.i18n("No algorithms available")
    emptyExplanation: PlacementI18n.i18n("Algorithms are registered by the daemon.")
    resetAccessibleName: PlacementI18n.i18n("Reset algorithm order to default")
    previewZonesKey: "previewZones"
    zoneCountKey: "defaultMaxWindows"
    nameKey: "name"
    hideZeroBadge: true
}
