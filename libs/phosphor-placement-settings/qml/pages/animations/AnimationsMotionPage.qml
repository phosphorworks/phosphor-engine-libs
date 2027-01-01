// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Consolidated Motion animations page: Windows, Dragging, Scrolling, Side
// panels, Controls, and Layout editor tabs in one SettingsFlickable-rooted page.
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

    objectName: "animationsMotionPage"
    Accessible.name: PlacementI18n.i18n("Motion animations")
    contentWidth: width
    naturalContentHeight: Math.max(pageColumn.implicitHeight, root._activeTabColumn ? root._activeTabColumn.implicitHeight : 0) + 2 * Metrics.pageMargin

    Column {
        id: pageColumn

        x: root.centeredContentX
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        TabExtensionSlot {
            id: tabSlot

            objectName: "animationsMotionTabSlot"
            width: parent.width
            Accessible.name: PlacementI18n.i18n("Motion")
            settingsApp: root.settingsApp
            pageId: "placement:animations-motion"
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
                    "tabId": "dragging",
                    "title": PlacementI18n.i18n("Dragging"),
                    "order": 20,
                    "tabComponent": draggingTabComponent
                },
                {
                    "tabId": "scrolling",
                    "title": PlacementI18n.i18n("Scrolling"),
                    "order": 30,
                    "tabComponent": scrollingTabComponent
                },
                {
                    "tabId": "side-panels",
                    "title": PlacementI18n.i18n("Side panels"),
                    "order": 40,
                    "tabComponent": sidePanelsTabComponent
                },
                {
                    "tabId": "controls",
                    "title": PlacementI18n.i18n("Controls"),
                    "order": 50,
                    "tabComponent": controlsTabComponent
                },
                {
                    "tabId": "layout-editor",
                    "title": PlacementI18n.i18n("Layout editor"),
                    "order": 60,
                    "tabComponent": layoutEditorTabComponent
                }
            ]
        }
    }

    Component {
        id: windowsTabComponent

        AnimationEventCardColumn {
            objectName: "motionWindowsTab"
            Accessible.name: PlacementI18n.i18n("Window motion animations")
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
                    "eventPath": "window.movement",
                    "eventLabel": PlacementI18n.i18n("All windows"),
                    "isParentNode": true
                },
                {
                    "eventPath": "window.movement.placeIn",
                    "eventLabel": PlacementI18n.i18n("Placed"),
                    "isParentNode": false
                },
                {
                    "eventPath": "window.movement.placeOut",
                    "eventLabel": PlacementI18n.i18n("Released"),
                    "isParentNode": false
                },
                {
                    "eventPath": "window.movement.layoutSwitch",
                    "eventLabel": PlacementI18n.i18n("New layout"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: draggingTabComponent

        AnimationEventCardColumn {
            objectName: "motionDraggingTab"
            Accessible.name: PlacementI18n.i18n("Window dragging animation")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "dragging"
            onTabActiveChanged: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            Component.onCompleted: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            headerText: PlacementI18n.i18n("Drag shaders are physics driven and follow the pointer until you release the window.")
            eventModel: [
                {
                    "eventPath": "window.movement.move",
                    "eventLabel": PlacementI18n.i18n("Dragged windows"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: scrollingTabComponent

        AnimationEventCardColumn {
            objectName: "motionScrollingTab"
            Accessible.name: PlacementI18n.i18n("Scrolling motion animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "scrolling"
            onTabActiveChanged: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            Component.onCompleted: {
                if (root.searchAnchorsClosed !== true)
                    root._trackActiveColumn(this, tabActive);
            }
            headerText: PlacementI18n.i18n("Strip moves animates the whole strip, and Tab changes animates a tab replacing another in its column.")
            eventModel: [
                {
                    "eventPath": "scrolling.view",
                    "eventLabel": PlacementI18n.i18n("Strip moves"),
                    "isParentNode": false
                },
                {
                    "eventPath": "scrolling.tabSwitch",
                    "eventLabel": PlacementI18n.i18n("Tab changes"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: sidePanelsTabComponent

        AnimationEventCardColumn {
            objectName: "motionSidePanelsTab"
            Accessible.name: PlacementI18n.i18n("Side panel motion animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "side-panels"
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
                    "eventPath": "panel",
                    "eventLabel": PlacementI18n.i18n("All side panels"),
                    "isParentNode": true
                },
                {
                    "eventPath": "panel.slideIn",
                    "eventLabel": PlacementI18n.i18n("Slide in"),
                    "isParentNode": false
                },
                {
                    "eventPath": "panel.slideOut",
                    "eventLabel": PlacementI18n.i18n("Slide out"),
                    "isParentNode": false
                },
                {
                    "eventPath": "panel.fadeIn",
                    "eventLabel": PlacementI18n.i18n("Fade in"),
                    "isParentNode": false
                },
                {
                    "eventPath": "panel.fadeOut",
                    "eventLabel": PlacementI18n.i18n("Fade out"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: controlsTabComponent

        AnimationEventCardColumn {
            objectName: "motionControlsTab"
            Accessible.name: PlacementI18n.i18n("Control motion animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "controls"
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
                    "eventPath": "widget",
                    "eventLabel": PlacementI18n.i18n("All controls"),
                    "isParentNode": true
                },
                {
                    "eventPath": "widget.hover",
                    "eventLabel": PlacementI18n.i18n("Hover"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.press",
                    "eventLabel": PlacementI18n.i18n("Press"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.toggleOn",
                    "eventLabel": PlacementI18n.i18n("Switch on"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.toggleOff",
                    "eventLabel": PlacementI18n.i18n("Switch off"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.badgeShow",
                    "eventLabel": PlacementI18n.i18n("Badge shows"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.badgeHide",
                    "eventLabel": PlacementI18n.i18n("Badge hides"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.badgePulse",
                    "eventLabel": PlacementI18n.i18n("Badge pulses"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.tint",
                    "eventLabel": PlacementI18n.i18n("Tint"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.dim",
                    "eventLabel": PlacementI18n.i18n("Dim"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.fadeIn",
                    "eventLabel": PlacementI18n.i18n("Fade in"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.fadeOut",
                    "eventLabel": PlacementI18n.i18n("Fade out"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.reorder",
                    "eventLabel": PlacementI18n.i18n("New order"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.accordionExpand",
                    "eventLabel": PlacementI18n.i18n("Row opens"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.accordionCollapse",
                    "eventLabel": PlacementI18n.i18n("Row closes"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.progress",
                    "eventLabel": PlacementI18n.i18n("Progress"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.zoneHighlight",
                    "eventLabel": PlacementI18n.i18n("Color under pointer"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.zoneHighlight.pop",
                    "eventLabel": PlacementI18n.i18n("Size under pointer"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.zoneHighlight.border",
                    "eventLabel": PlacementI18n.i18n("Border under pointer"),
                    "isParentNode": false
                },
                {
                    "eventPath": "widget.zoneOverlayFlash",
                    "eventLabel": PlacementI18n.i18n("Flash on layout change"),
                    "isParentNode": false
                },
                {
                    "eventPath": "cursor.hover",
                    "eventLabel": PlacementI18n.i18n("Pointer over a control"),
                    "isParentNode": false
                },
                {
                    "eventPath": "cursor.click",
                    "eventLabel": PlacementI18n.i18n("Pointer click"),
                    "isParentNode": false
                }
            ]
        }
    }

    Component {
        id: layoutEditorTabComponent

        AnimationEventCardColumn {
            objectName: "motionLayoutEditorTab"
            Accessible.name: PlacementI18n.i18n("Layout editor motion animations")
            controller: root.controller
            settingsApp: root.settingsApp
            anchorHost: root
            tabActive: tabSlot.currentTabId === "layout-editor"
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
                    "eventPath": "editor",
                    "eventLabel": PlacementI18n.i18n("All layout editor events"),
                    "isParentNode": true
                },
                {
                    "eventPath": "editor.snapIn",
                    "eventLabel": PlacementI18n.i18n("Fill into a zone"),
                    "isParentNode": false
                },
                {
                    "eventPath": "editor.snapOut",
                    "eventLabel": PlacementI18n.i18n("Fill out of a zone"),
                    "isParentNode": false
                },
                {
                    "eventPath": "editor.snapResize",
                    "eventLabel": PlacementI18n.i18n("Drag to a new size"),
                    "isParentNode": false
                }
            ]
        }
    }
}
