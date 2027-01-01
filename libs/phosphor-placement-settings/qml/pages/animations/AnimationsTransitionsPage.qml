// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Consolidated Transitions animations page: Windows, On-screen displays,
// Overlays, Workspaces, and Shell tabs in one SettingsFlickable-rooted page.
SettingsFlickable {
    id: root

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    property Item _activeTabColumn: null

    function selectTab(tabId: string): bool {
        return tabSlot.selectTab(tabId);
    }

    function _trackActiveColumn(colItem: Item, active: bool): void {
        if (active)
            root._activeTabColumn = colItem;
        else if (root._activeTabColumn === colItem)
            root._activeTabColumn = null;
    }

    objectName: "animationsTransitionsPage"
    Accessible.name: PlacementI18n.i18n("Transition animations")
    contentWidth: width
    naturalContentHeight: Math.max(pageColumn.implicitHeight, root._activeTabColumn ? root._activeTabColumn.implicitHeight : 0) + 2 * Metrics.pageMargin

    Column {
        id: pageColumn

        x: root.centeredContentX
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        TabExtensionSlot {
            id: tabSlot

            objectName: "animationsTransitionsTabSlot"
            width: parent.width
            Accessible.name: PlacementI18n.i18n("Transitions")
            settingsApp: root.settingsApp
            pageId: "placement:animations-transitions"
            slot: "tabs"
            onTabActivated: root.contentY = -root.topMargin
            builtInTabs: [
                {
                    "tabId": "windows",
                    "title": PlacementI18n.i18n("Windows"),
                    "order": 10,
                    "tabComponent": windowsTabComponent
                },
                {
                    "tabId": "osds",
                    "title": PlacementI18n.i18n("On-screen displays"),
                    "order": 20,
                    "tabComponent": osdsTabComponent
                },
                {
                    "tabId": "overlays",
                    "title": PlacementI18n.i18n("Overlays"),
                    "order": 30,
                    "tabComponent": overlaysTabComponent
                },
                {
                    "tabId": "workspaces",
                    "title": PlacementI18n.i18n("Workspaces"),
                    "order": 40,
                    "tabComponent": workspacesTabComponent
                },
                {
                    "tabId": "shell",
                    "title": PlacementI18n.i18n("Shell"),
                    "order": 50,
                    "tabComponent": shellTabComponent
                }
            ]
        }
    }

    Component {
        id: focusedEventSlot

        ExtensionSlot {
            settingsApp: root.settingsApp
            pageId: "placement:animations-transitions"
            slot: "focused-event"
        }
    }

    Component {
        id: windowsTabComponent

        AnimationEventCardColumn {
            objectName: "transitionsWindowsTab"
            Accessible.name: PlacementI18n.i18n("Window transition animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "windows"
            onTabActiveChanged: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            Component.onCompleted: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            eventModel: [
                {
                    "eventPath": "window.appearance",
                    "eventLabel": PlacementI18n.i18n("All windows"),
                    "isParentNode": true
                },
                {
                    "eventPath": "window.appearance.open",
                    "eventLabel": PlacementI18n.i18n("Opened"),
                    "isParentNode": false
                },
                {
                    "eventPath": "window.appearance.close",
                    "eventLabel": PlacementI18n.i18n("Closed"),
                    "isParentNode": false
                },
                {
                    "eventPath": "window.appearance.minimize",
                    "eventLabel": PlacementI18n.i18n("Minimized"),
                    "isParentNode": false
                },
                {
                    "eventPath": "window.appearance.focus",
                    "eventLabel": PlacementI18n.i18n("Focused"),
                    "isParentNode": false,
                    "extraComponent": focusedEventSlot
                }
            ]
        }
    }

    Component {
        id: osdsTabComponent

        AnimationEventCardColumn {
            objectName: "transitionsOsdsTab"
            Accessible.name: PlacementI18n.i18n("On-screen display transition animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "osds"
            onTabActiveChanged: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            Component.onCompleted: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            eventModel: [
                {
                    "eventPath": "osd",
                    "eventLabel": PlacementI18n.i18n("All on-screen displays"),
                    "isParentNode": true
                },
                {
                    "eventPath": "osd.show",
                    "eventLabel": PlacementI18n.i18n("Shown"),
                    "isParentNode": false
                },
                {
                    "eventPath": "osd.pop",
                    "eventLabel": PlacementI18n.i18n("Shown again"),
                    "isParentNode": false
                },
                {
                    "eventPath": "osd.hide",
                    "eventLabel": PlacementI18n.i18n("Hidden"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: overlaysTabComponent

        AnimationEventCardColumn {
            objectName: "transitionsOverlaysTab"
            Accessible.name: PlacementI18n.i18n("Overlay transition animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "overlays"
            onTabActiveChanged: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            Component.onCompleted: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            eventModel: [
                {
                    "eventPath": "popup",
                    "eventLabel": PlacementI18n.i18n("All overlays"),
                    "isParentNode": true
                },
                {
                    "eventPath": "popup.zoneSelector.show",
                    "eventLabel": PlacementI18n.i18n("Drag selector shown"),
                    "isParentNode": false
                },
                {
                    "eventPath": "popup.zoneSelector.hide",
                    "eventLabel": PlacementI18n.i18n("Drag selector hidden"),
                    "isParentNode": false
                },
                {
                    "eventPath": "popup.layoutPicker.show",
                    "eventLabel": PlacementI18n.i18n("Layout picker shown"),
                    "isParentNode": false
                },
                {
                    "eventPath": "popup.layoutPicker.hide",
                    "eventLabel": PlacementI18n.i18n("Layout picker hidden"),
                    "isParentNode": false
                },
                {
                    "eventPath": "popup.snapAssist.show",
                    "eventLabel": PlacementI18n.i18n("Window picker shown"),
                    "isParentNode": false
                },
                {
                    "eventPath": "popup.snapAssist.hide",
                    "eventLabel": PlacementI18n.i18n("Window picker hidden"),
                    "isParentNode": false
                },
                {
                    "eventPath": "popup.cheatsheet.show",
                    "eventLabel": PlacementI18n.i18n("Shortcut list shown"),
                    "isParentNode": false
                },
                {
                    "eventPath": "popup.cheatsheet.hide",
                    "eventLabel": PlacementI18n.i18n("Shortcut list hidden"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: workspacesTabComponent

        AnimationEventCardColumn {
            objectName: "transitionsWorkspacesTab"
            Accessible.name: PlacementI18n.i18n("Workspace transition animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "workspaces"
            onTabActiveChanged: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            Component.onCompleted: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            eventModel: [
                {
                    "eventPath": "desktop",
                    "eventLabel": PlacementI18n.i18n("All workspaces"),
                    "isParentNode": true
                },
                {
                    "eventPath": "desktop.switch",
                    "eventLabel": PlacementI18n.i18n("Workspace changes"),
                    "isParentNode": false
                },
                {
                    "eventPath": "desktop.peek",
                    "eventLabel": PlacementI18n.i18n("Desktop shows"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: shellTabComponent

        AnimationEventCardColumn {
            objectName: "transitionsShellTab"
            Accessible.name: PlacementI18n.i18n("Shell transition animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "shell"
            onTabActiveChanged: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            Component.onCompleted: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            headerText: PlacementI18n.i18n("Window shaders do not apply to shell surfaces. The desktop shell animates them until you pick a shader.")
            eventModel: [
                {
                    "eventPath": "shell",
                    "eventLabel": PlacementI18n.i18nc("@item the category root card that every shell surface inherits from", "All shell surfaces"),
                    "isParentNode": true
                },
                {
                    "eventPath": "shell.appletPopup.show",
                    "eventLabel": PlacementI18n.i18n("Bar popup shown"),
                    "isParentNode": false
                },
                {
                    "eventPath": "shell.appletPopup.hide",
                    "eventLabel": PlacementI18n.i18n("Bar popup hidden"),
                    "isParentNode": false
                }
            ]
        }
    }
}
