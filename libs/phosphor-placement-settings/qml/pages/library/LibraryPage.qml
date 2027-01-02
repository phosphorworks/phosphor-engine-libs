// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// The library: the packs of effects, the curves and the sets that other pages use. Another
// module can add a tab.
SettingsFlickable {
    id: root

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    readonly property var _parts: root.controller.parts
    property Item _activeTab: null

    function selectTab(tabId: string): bool {
        return tabSlot.selectTab(tabId);
    }

    // The height of the page follows the open tab.
    function _trackTab(tab: Item, active: bool): void {
        if (root.searchAnchorsClosed)
            return;
        if (active)
            root._activeTab = tab;
        else if (root._activeTab === tab)
            root._activeTab = null;
    }

    objectName: "libraryPage"
    Accessible.name: PlacementI18n.i18nc("@title the page with the packs, the curves and the sets", "Library")
    maxContentWidth: 920
    contentWidth: width
    naturalContentHeight: Math.max(pageColumn.implicitHeight, root._activeTab ? root._activeTab.implicitHeight : 0) + 2 * Metrics.pageMargin

    Column {
        id: pageColumn

        x: root.centeredContentX
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        TabExtensionSlot {
            id: tabSlot

            objectName: "libraryTabSlot"
            width: parent.width
            Accessible.name: PlacementI18n.i18nc("@title the page with the packs, the curves and the sets", "Library")
            settingsApp: root.settingsApp
            pageId: "placement:library"
            slot: "tabs"
            onTabActivated: root.contentY = -root.topMargin
            builtInTabs: [
                {
                    "tabId": "effects",
                    "title": PlacementI18n.i18nc("@title:tab animation packs", "Effects"),
                    "order": 10,
                    "tabComponent": effectsTab
                },
                {
                    "tabId": "decorations",
                    "title": PlacementI18n.i18nc("@title:tab", "Decorations"),
                    "order": 20,
                    "tabComponent": decorationsTab
                },
                {
                    "tabId": "overlays",
                    "title": PlacementI18n.i18nc("@title:tab", "Overlays"),
                    "order": 30,
                    "tabComponent": overlaysTab
                },
                {
                    "tabId": "curves",
                    "title": PlacementI18n.i18nc("@title:tab", "Curves"),
                    "order": 40,
                    "tabComponent": curvesTab
                },
                {
                    "tabId": "sets",
                    "title": PlacementI18n.i18nc("@title:tab", "Sets"),
                    "order": 50,
                    "tabComponent": setsTab
                }
            ]
        }
    }

    component PackTab: LibraryPackTab {
        id: packTab

        required property string tabId
        required property string anchor

        removal: root._parts.packRemoval
        tabActive: tabSlot.currentTabId === packTab.tabId
        onTabActiveChanged: root._trackTab(packTab, tabActive)
        onAboutToRebuild: root.holdContentHeight()
        Component.onCompleted: {
            root._trackTab(packTab, tabActive);
            root.registerSearchAnchor(packTab.anchor, packTab);
        }
        Component.onDestruction: {
            if (!root.searchAnchorsClosed)
                root.unregisterSearchAnchor(packTab.anchor, packTab);
        }
    }

    // The rows of the curves and the sets have the width of a normal page.
    component RowTab: Item {
        id: rowTab

        required property string tabId
        property Item body: null

        readonly property bool tabActive: tabSlot.currentTabId === rowTab.tabId

        implicitHeight: body ? body.implicitHeight : 0
        onTabActiveChanged: root._trackTab(rowTab, tabActive)
        Component.onCompleted: root._trackTab(rowTab, tabActive)
    }

    Component {
        id: effectsTab

        PackTab {
            objectName: "libraryEffectsTab"
            tabId: "effects"
            anchor: "effectPacks"
            bridge: root._parts.animations
            presets: root._parts.animationPresets
        }
    }

    Component {
        id: decorationsTab

        PackTab {
            objectName: "libraryDecorationsTab"
            tabId: "decorations"
            anchor: "decorationPacks"
            bridge: root._parts.decorations
            presets: root._parts.surfacePresets
            pointerPresets: root._parts.pointerPresets
        }
    }

    Component {
        id: overlaysTab

        PackTab {
            objectName: "libraryOverlaysTab"
            tabId: "overlays"
            anchor: "overlayPacks"
            bridge: root._parts.overlays
            presets: root._parts.overlayPresets
        }
    }

    Component {
        id: curvesTab

        RowTab {
            tabId: "curves"
            body: curves

            LibraryCurvesTab {
                id: curves

                objectName: "libraryCurvesTab"
                width: Math.min(parent.width, Metrics.pageWidth)
                animations: root._parts.animations
                onAboutToRebuild: root.holdContentHeight()
                Component.onCompleted: {
                    root.registerSearchAnchor("curves", curves);
                    root.registerSearchAnchor("springs", curves.springs);
                }
                Component.onDestruction: {
                    if (root.searchAnchorsClosed)
                        return;
                    root.unregisterSearchAnchor("curves", curves);
                    root.unregisterSearchAnchor("springs", curves.springs);
                }
            }
        }
    }

    Component {
        id: setsTab

        RowTab {
            tabId: "sets"
            body: setsContent

            LibrarySetsTab {
                id: setsContent

                objectName: "librarySetsTab"
                width: Math.min(parent.width, Metrics.pageWidth)
                bridge: root._parts.sets
                onAboutToRebuild: root.holdContentHeight()
                Component.onCompleted: {
                    root.registerSearchAnchor("sets", setsContent);
                    root.registerSearchAnchor("saveSet", setsContent.saveArea);
                    root.registerSearchAnchor("importSet", setsContent.importArea);
                }
                Component.onDestruction: {
                    if (root.searchAnchorsClosed)
                        return;
                    root.unregisterSearchAnchor("sets", setsContent);
                    root.unregisterSearchAnchor("saveSet", setsContent.saveArea);
                    root.unregisterSearchAnchor("importSet", setsContent.importArea);
                }
            }
        }
    }
}
