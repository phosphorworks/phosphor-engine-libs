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

    // The name that the host gives its layout editor. Empty without one.
    readonly property string _editorName: String(root.controller?.parts?.layoutEditorName ?? "")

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
                    "title": root._editorName || PlacementI18n.i18n("Layout editor"),
                    "order": 60,
                    "tabComponent": layoutEditorTabComponent
                }
            ]
        }
    }

    Component {
        id: windowsTabComponent

        AnimationEventTab {
            objectName: "motionWindowsTab"
            Accessible.name: PlacementI18n.i18n("Window motion animations")
            controller: root.controller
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
            group: ({
                    "eventPath": "window.movement",
                    "eventLabel": PlacementI18n.i18n("All windows")
                })
            sameText: PlacementI18n.i18nc("@info an animation event has the values of its group", "Same as all windows")
            events: [
                {
                    "eventPath": "window.movement.placeIn",
                    "eventLabel": PlacementI18n.i18n("Placed")
                },
                {
                    "eventPath": "window.movement.placeOut",
                    "eventLabel": PlacementI18n.i18n("Released")
                },
                {
                    "eventPath": "window.movement.layoutSwitch",
                    "eventLabel": PlacementI18n.i18n("New layout")
                }
            ]
        }
    }

    Component {
        id: draggingTabComponent

        AnimationEventTab {
            objectName: "motionDraggingTab"
            Accessible.name: PlacementI18n.i18n("Window dragging animation")
            controller: root.controller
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
            group: ({
                    "eventPath": "window.movement.move",
                    "eventLabel": PlacementI18n.i18n("Dragged windows")
                })
        }
    }

    Component {
        id: scrollingTabComponent

        AnimationEventTab {
            objectName: "motionScrollingTab"
            Accessible.name: PlacementI18n.i18n("Scrolling motion animations")
            controller: root.controller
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
            events: [
                {
                    "eventPath": "scrolling.view",
                    "eventLabel": PlacementI18n.i18n("Strip moves")
                },
                {
                    "eventPath": "scrolling.tabSwitch",
                    "eventLabel": PlacementI18n.i18n("Tab changes")
                }
            ]
        }
    }

    Component {
        id: sidePanelsTabComponent

        AnimationEventTab {
            objectName: "motionSidePanelsTab"
            Accessible.name: PlacementI18n.i18n("Side panel motion animations")
            controller: root.controller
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
            group: ({
                    "eventPath": "panel",
                    "eventLabel": PlacementI18n.i18n("All side panels")
                })
            sameText: PlacementI18n.i18nc("@info an animation event has the values of its group", "Same as all side panels")
            events: [
                {
                    "eventPath": "panel.slideIn",
                    "eventLabel": PlacementI18n.i18n("Slide in")
                },
                {
                    "eventPath": "panel.slideOut",
                    "eventLabel": PlacementI18n.i18n("Slide out")
                },
                {
                    "eventPath": "panel.fadeIn",
                    "eventLabel": PlacementI18n.i18n("Fade in")
                },
                {
                    "eventPath": "panel.fadeOut",
                    "eventLabel": PlacementI18n.i18n("Fade out")
                }
            ]
        }
    }

    Component {
        id: controlsTabComponent

        AnimationEventTab {
            objectName: "motionControlsTab"
            Accessible.name: PlacementI18n.i18n("Control motion animations")
            controller: root.controller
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
            group: ({
                    "eventPath": "widget",
                    "eventLabel": PlacementI18n.i18n("All controls")
                })
            sameText: PlacementI18n.i18nc("@info an animation event has the values of its group", "Same as all controls")
            events: [
                {
                    "eventPath": "widget.hover",
                    "eventLabel": PlacementI18n.i18n("Hover")
                },
                {
                    "eventPath": "widget.press",
                    "eventLabel": PlacementI18n.i18n("Press")
                },
                {
                    "eventPath": "widget.toggleOn",
                    "eventLabel": PlacementI18n.i18n("Switch on")
                },
                {
                    "eventPath": "widget.toggleOff",
                    "eventLabel": PlacementI18n.i18n("Switch off")
                },
                {
                    "eventPath": "widget.badgeShow",
                    "eventLabel": PlacementI18n.i18n("Badge shows")
                },
                {
                    "eventPath": "widget.badgeHide",
                    "eventLabel": PlacementI18n.i18n("Badge hides")
                },
                {
                    "eventPath": "widget.badgePulse",
                    "eventLabel": PlacementI18n.i18n("Badge pulses")
                },
                {
                    "eventPath": "widget.tint",
                    "eventLabel": PlacementI18n.i18n("Tint")
                },
                {
                    "eventPath": "widget.dim",
                    "eventLabel": PlacementI18n.i18n("Dim")
                },
                {
                    "eventPath": "widget.fadeIn",
                    "eventLabel": PlacementI18n.i18n("Fade in")
                },
                {
                    "eventPath": "widget.fadeOut",
                    "eventLabel": PlacementI18n.i18n("Fade out")
                },
                {
                    "eventPath": "widget.reorder",
                    "eventLabel": PlacementI18n.i18n("New order")
                },
                {
                    "eventPath": "widget.accordionExpand",
                    "eventLabel": PlacementI18n.i18n("Row opens")
                },
                {
                    "eventPath": "widget.accordionCollapse",
                    "eventLabel": PlacementI18n.i18n("Row closes")
                },
                {
                    "eventPath": "widget.progress",
                    "eventLabel": PlacementI18n.i18n("Progress")
                },
                {
                    "eventPath": "widget.zoneHighlight",
                    "eventLabel": PlacementI18n.i18n("Color under pointer")
                },
                {
                    "eventPath": "widget.zoneHighlight.pop",
                    "eventLabel": PlacementI18n.i18n("Size under pointer"),
                    "sameText": PlacementI18n.i18nc("@info an animation event has the values of another event", "Same as color under pointer"),
                    "samePath": "widget.zoneHighlight"
                },
                {
                    "eventPath": "widget.zoneHighlight.border",
                    "eventLabel": PlacementI18n.i18n("Border under pointer"),
                    "sameText": PlacementI18n.i18nc("@info an animation event has the values of another event", "Same as color under pointer"),
                    "samePath": "widget.zoneHighlight"
                },
                {
                    "eventPath": "widget.zoneOverlayFlash",
                    "eventLabel": PlacementI18n.i18n("Flash on layout change")
                },
                {
                    "eventPath": "cursor.hover",
                    "eventLabel": PlacementI18n.i18n("Pointer over a control"),
                    "sameText": PlacementI18n.i18nc("@info an animation event has the values of the General page", "Same as general"),
                    "samePath": "global"
                },
                {
                    "eventPath": "cursor.click",
                    "eventLabel": PlacementI18n.i18n("Pointer click"),
                    "sameText": PlacementI18n.i18nc("@info an animation event has the values of the General page", "Same as general"),
                    "samePath": "global"
                }
            ]
        }
    }

    Component {
        id: layoutEditorTabComponent

        AnimationEventTab {
            objectName: "motionLayoutEditorTab"
            Accessible.name: root._editorName === "" ? PlacementI18n.i18n("Layout editor motion animations") : PlacementI18n.i18nc("@title %1 is the name of the layout editor", "%1 motion animations", root._editorName)
            controller: root.controller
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
            group: ({
                    "eventPath": "editor",
                    "eventLabel": root._editorName === "" ? PlacementI18n.i18n("All layout editor events") : PlacementI18n.i18nc("@title %1 is the name of the layout editor", "All %1 events", root._editorName)
                })
            sameText: root._editorName === "" ? PlacementI18n.i18nc("@info an animation event has the values of its group", "Same as all layout editor events") : PlacementI18n.i18nc("@info an animation event has the values of its group, %1 is the name of the layout editor", "Same as all %1 events", root._editorName)
            events: [
                {
                    "eventPath": "editor.snapIn",
                    "eventLabel": PlacementI18n.i18n("Fill into a zone")
                },
                {
                    "eventPath": "editor.snapOut",
                    "eventLabel": PlacementI18n.i18n("Fill out of a zone")
                },
                {
                    "eventPath": "editor.snapResize",
                    "eventLabel": PlacementI18n.i18n("Drag to a new size")
                }
            ]
        }
    }
}
