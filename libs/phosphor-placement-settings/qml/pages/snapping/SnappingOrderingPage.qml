// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

OrderingPage {
    headerText: PlacementI18n.i18n("Snapping layout priority")
    infoText: PlacementI18n.i18n("Set the priority order for layouts when cycling with keyboard shortcuts and in the zone selector popup. Drag rows or use the arrow buttons to reorder.")
    emptyText: PlacementI18n.i18n("No layouts available")
    emptyExplanation: PlacementI18n.i18n("Create layouts on the Snapping → Layouts page first.")
    resetAccessibleName: PlacementI18n.i18n("Reset layout order to default")
    previewZonesKey: "zones"
    zoneCountKey: "zoneCount"
}
