// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

OrderingPage {
    headerText: PlacementI18n.i18n("Scrolling template priority")
    infoText: PlacementI18n.i18n("Set the priority order for templates when cycling with keyboard shortcuts and in the layout picker. Drag rows or use the arrow buttons to reorder.")
    emptyText: PlacementI18n.i18n("No templates available")
    emptyExplanation: PlacementI18n.i18n("Create templates on the Scrolling → Templates page first.")
    resetAccessibleName: PlacementI18n.i18n("Reset template order to default")
    previewZonesKey: "zones"
    zoneCountKey: "zoneCount"
    countNoun: "width"
}
