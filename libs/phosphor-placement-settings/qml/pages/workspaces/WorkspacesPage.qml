// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Consolidated Workspaces page: Behavior and Named workspaces tabs, plus host
// extension tabs and Behavior-tab extension sections.
SettingsFlickable {
    id: root

    required property QtObject controller
    property PhosphorControl.ApplicationController settingsApp: null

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

            objectName: "workspacesTabSlot"
            width: parent.width
            Accessible.name: PlacementI18n.i18n("Workspaces")
            settingsApp: root.settingsApp
            pageId: "placement:workspaces"
            slot: "tabs"
            builtInTabs: [
                {
                    "tabId": "behavior",
                    "title": PlacementI18n.i18n("Behavior"),
                    "order": 10,
                    "tabComponent": behaviorTabComponent
                },
                {
                    "tabId": "named",
                    "title": PlacementI18n.i18n("Named workspaces"),
                    "order": 20,
                    "tabComponent": namedTabComponent
                }
            ]
        }
    }

    Component {
        id: behaviorTabComponent

        WorkspacesBehaviorPage {
            objectName: "workspacesBehaviorTab"
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
        }
    }

    Component {
        id: namedTabComponent

        NamedWorkspacesPage {
            objectName: "workspacesNamedTab"
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
        }
    }
}
