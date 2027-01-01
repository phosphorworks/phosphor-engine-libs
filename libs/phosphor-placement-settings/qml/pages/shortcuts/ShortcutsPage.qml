// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings
import "../layouts"
import "../workspaces"

// Consolidated Shortcuts page: Quick slots tab combining Snapping, Tiling,
// Scrolling, and (when available) Workspace shortcuts, plus host extension tabs.
SettingsFlickable {
    id: root

    required property QtObject controller
    property PhosphorControl.ApplicationController settingsApp: null

    readonly property QtObject workspaces: root.controller && root.controller.parts ? root.controller.parts.workspaces : null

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

            objectName: "shortcutsTabSlot"
            width: parent.width
            Accessible.name: PlacementI18n.i18n("Shortcuts")
            settingsApp: root.settingsApp
            pageId: "placement:shortcuts"
            slot: "tabs"
            hideTabBarWhenSingle: true
            builtInTabs: [
                {
                    "tabId": "quick-slots",
                    "title": PlacementI18n.i18n("Quick slots"),
                    "order": 20,
                    "tabComponent": quickSlotsTabComponent
                }
            ]
        }
    }

    Component {
        id: quickSlotsTabComponent

        Column {
            width: parent ? parent.width : Metrics.pageWidth
            spacing: Metrics.gapSection

            QuickLayoutSlotsCard {
                objectName: "snappingQuickLayoutSlotsCard"
                quickSlots: root.controller.parts.snappingSlots
                searchAnchor: "snappingQuickShortcuts"
                collapsible: true
                expanded: true
            }

            QuickLayoutSlotsCard {
                objectName: "tilingQuickLayoutSlotsCard"
                quickSlots: root.controller.parts.tilingSlots
                searchAnchor: "tilingQuickShortcuts"
                collapsible: true
                expanded: true
            }

            QuickLayoutSlotsCard {
                objectName: "scrollingQuickLayoutSlotsCard"
                quickSlots: root.controller.parts.scrollingSlots
                searchAnchor: "scrollingQuickShortcuts"
                collapsible: true
                expanded: true
            }

            Loader {
                id: workspacesShortcutsLoader

                objectName: "workspacesShortcutsLoader"
                width: parent.width
                active: root.workspaces !== null && root.workspaces.available
                visible: active
                height: visible && item ? item.implicitHeight : 0

                sourceComponent: WorkspacesShortcutsPage {
                    objectName: "workspacesShortcutsSection"
                    width: workspacesShortcutsLoader.width
                    controller: root.controller
                    settingsApp: root.settingsApp
                    anchorHost: root
                }
            }
        }
    }
}
