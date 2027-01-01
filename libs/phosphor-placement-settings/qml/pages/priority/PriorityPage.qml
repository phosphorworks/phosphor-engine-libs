// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings
import "../.."

// Consolidated Priority page: switches between Snapping layouts, Tiling
// algorithms, and Scrolling templates using a segmented mode selector.
Item {
    id: root

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp
    property string activeMode: "snapping"

    readonly property var _modeOptions: [
        {
            "text": PlacementI18n.i18n("Snapping"),
            "value": "snapping"
        },
        {
            "text": PlacementI18n.i18n("Tiling"),
            "value": "tiling"
        },
        {
            "text": PlacementI18n.i18n("Scrolling"),
            "value": "scrolling"
        }
    ]

    function selectMode(mode: string): void {
        if (mode === "snapping" || mode === "tiling" || mode === "scrolling")
            root.activeMode = mode;
    }

    function revealAnchor(anchor: string): void {
        if (anchor === "snappingOrdering") {
            root.activeMode = "snapping";
            orderingView.revealAnchor("ordering");
            return;
        }
        if (anchor === "tilingOrdering") {
            root.activeMode = "tiling";
            orderingView.revealAnchor("ordering");
            return;
        }
        if (anchor === "scrollingOrdering") {
            root.activeMode = "scrolling";
            orderingView.revealAnchor("ordering");
            return;
        }
        orderingView.revealAnchor(anchor);
    }

    Component {
        id: modeHeaderComponent

        Item {
            implicitWidth: modeSelector.implicitWidth
            implicitHeight: modeSelector.implicitHeight

            Segmented {
                id: modeSelector

                objectName: "priorityModeSelector"
                label: PlacementI18n.i18n("Placement mode")
                options: root._modeOptions
                onPicked: pickedValue => {
                    root.activeMode = String(pickedValue);
                }

                Binding {
                    target: modeSelector
                    property: "value"
                    value: root.activeMode
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    OrderingPage {
        id: orderingView

        anchors.fill: parent
        controller: root.controller
        settingsApp: root.settingsApp
        headerComponent: modeHeaderComponent
        order: root.activeMode === "tiling" ? root.controller.parts.tilingOrder : (root.activeMode === "scrolling" ? root.controller.parts.scrollingOrder : root.controller.parts.snappingOrder)
        headerText: root.activeMode === "tiling" ? PlacementI18n.i18n("Tiling algorithm priority") : (root.activeMode === "scrolling" ? PlacementI18n.i18n("Scrolling template priority") : PlacementI18n.i18n("Snapping layout priority"))
        infoText: root.activeMode === "tiling" ? PlacementI18n.i18n("Set the priority order for algorithms when cycling with keyboard shortcuts and in the zone selector popup. Drag rows or use the arrow buttons to reorder.") : (root.activeMode === "scrolling" ? PlacementI18n.i18n("Set the priority order for templates when cycling with keyboard shortcuts and in the layout picker. Drag rows or use the arrow buttons to reorder.") : PlacementI18n.i18n("Set the priority order for layouts when cycling with keyboard shortcuts and in the zone selector popup. Drag rows or use the arrow buttons to reorder."))
        emptyText: root.activeMode === "tiling" ? PlacementI18n.i18n("No algorithms available") : (root.activeMode === "scrolling" ? PlacementI18n.i18n("No templates available") : PlacementI18n.i18n("No layouts available"))
        emptyExplanation: root.activeMode === "tiling" ? PlacementI18n.i18n("Algorithms are registered by the daemon.") : (root.activeMode === "scrolling" ? PlacementI18n.i18n("Create templates on the Scrolling \u2192 Templates page first.") : PlacementI18n.i18n("Create layouts on the Snapping \u2192 Layouts page first."))
        resetAccessibleName: root.activeMode === "tiling" ? PlacementI18n.i18n("Reset algorithm order to default") : (root.activeMode === "scrolling" ? PlacementI18n.i18n("Reset template order to default") : PlacementI18n.i18n("Reset layout order to default"))
        previewZonesKey: root.activeMode === "tiling" ? "previewZones" : "zones"
        zoneCountKey: root.activeMode === "tiling" ? "defaultMaxWindows" : "zoneCount"
        nameKey: root.activeMode === "tiling" ? "name" : "displayName"
        hideZeroBadge: root.activeMode === "tiling"
        countNoun: root.activeMode === "scrolling" ? "width" : "zone"
    }
}
