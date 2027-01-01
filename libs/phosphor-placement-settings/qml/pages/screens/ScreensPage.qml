// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Consolidated Screens page: Overview and Virtual screens tabs, plus host
// extension tabs (such as Size and position, Color).
SettingsFlickable {
    id: root

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    function selectTab(tabId: string): bool {
        return tabSlot.selectTab(tabId);
    }

    contentWidth: width
    naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

    Column {
        id: pageColumn

        x: root.centeredContentX
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        TabExtensionSlot {
            id: tabSlot

            objectName: "screensTabSlot"
            width: parent.width
            Accessible.name: PlacementI18n.i18n("Screens")
            settingsApp: root.settingsApp
            pageId: "placement:screens"
            slot: "tabs"
            builtInTabs: [
                {
                    "tabId": "overview",
                    "title": PlacementI18n.i18n("Overview"),
                    "order": 10,
                    "tabComponent": overviewTabComponent
                },
                {
                    "tabId": "virtualscreens",
                    "title": PlacementI18n.i18n("Virtual screens"),
                    "order": 20,
                    "tabComponent": virtualScreensTabComponent
                }
            ]
        }
    }

    Component {
        id: overviewTabComponent

        MonitorStatePage {
            objectName: "screensOverviewTab"
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
        }
    }

    Component {
        id: virtualScreensTabComponent

        VirtualScreensPage {
            objectName: "screensVirtualScreensTab"
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
        }
    }
}
