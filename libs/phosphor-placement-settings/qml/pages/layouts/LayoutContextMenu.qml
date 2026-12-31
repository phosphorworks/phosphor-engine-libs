// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/MenuInsert.js" as MenuInsert
import org.phosphor.placementsettings

// Context menu for a layout, autotile-algorithm, or scrolling-template card.
// LayoutMenus creates one per window outside any Loader so Qt 6 never tears
// down an active menu chain inside a Loader.
Style.Menu {
    id: layoutContextMenu

    required property QtObject library
    required property QtObject scope
    required property QtObject edits
    property var appSettings: PlacementContext.settings
    property var aspectRatioLabels: AspectRatioLabels.labels
    property var layout: null
    property Item _returnFocusTarget: null
    property string _aspectRatioMenuKind: "none"

    readonly property bool isAutotile: Boolean(layout && layout.isAutotile === true)
    readonly property bool isTemplate: Boolean(layout && layout.isScrollingTemplate === true)
    readonly property string layoutId: layout ? String(layout.id || "") : ""
    readonly property string noLayoutToken: "none"

    readonly property var _aspectRatioOptions: {
        const labels = layoutContextMenu.aspectRatioLabels || ({});
        return [
            {
                "key": "any",
                "label": labels["any"],
                "index": 0
            },
            {
                "key": "standard",
                "label": labels["standard"],
                "index": 1
            },
            {
                "key": "ultrawide",
                "label": labels["ultrawide"],
                "index": 2
            },
            {
                "key": "super-ultrawide",
                "label": labels["super-ultrawide"],
                "index": 3
            },
            {
                "key": "portrait",
                "label": labels["portrait"],
                "index": 4
            }
        ];
    }

    readonly property var _cachedScreens: {
        const s = layoutContextMenu.scope ? (layoutContextMenu.scope.screens || []) : [];
        return s.length > 1 ? s : [];
    }

    // Aspect-ratio submenu added/taken imperatively by showForLayout().
    readonly property Style.Menu _aspectRatioSubMenuHolder: Style.Menu {
        id: aspectRatioSubMenu

        title: PlacementI18n.i18n("Aspect Ratio")
        icon.name: "fullscreen"
        margins: Metrics.space8
        enter: Transition {}
        exit: Transition {}

        Instantiator {
            id: aspectRatioItemInstantiator

            model: layoutContextMenu._aspectRatioOptions
            onObjectAdded: function (index: int, object: var): void {
                MenuInsert.insertInOrder(aspectRatioSubMenu, aspectRatioItemInstantiator, index, object, null);
            }
            onObjectRemoved: function (index: int, object: var): void {
                MenuInsert.remove(aspectRatioSubMenu, object);
            }

            delegate: Style.MenuItem {
                required property var modelData
                readonly property string _arKey: (modelData && modelData.key) ? String(modelData.key) : ""
                readonly property int _arIndex: (modelData && modelData.index !== undefined) ? Number(modelData.index) : 0
                readonly property bool isSelected: {
                    const current = (layoutContextMenu.layout && layoutContextMenu.layout.aspectRatioClass) || "any";
                    return _arKey === current;
                }

                text: (modelData && modelData.label) ? String(modelData.label) : ""
                iconName: isSelected ? "check" : ""
                iconSpace: true
                onTriggered: {
                    const targetId = layoutContextMenu.layoutId;
                    const idx = _arIndex;
                    Qt.callLater(function () {
                        if (typeof layoutContextMenu === "undefined" || !layoutContextMenu)
                            return;
                        aspectRatioSubMenu.visible = false;
                        layoutContextMenu.visible = false;
                        if (layoutContextMenu.library)
                            layoutContextMenu.library.setAspectRatio(targetId, idx);
                    });
                }
            }
        }
    }

    signal deleteRequested(var layout)
    signal exportRequested(string layoutId, bool isTemplateExport)

    function showForLayout(nextLayout: var): void {
        layoutContextMenu._returnFocusTarget = layoutContextMenu.parent && layoutContextMenu.parent.Window.activeFocusItem ? layoutContextMenu.parent.Window.activeFocusItem : null;
        layoutContextMenu.layout = nextLayout;
        const wantKind = (layoutContextMenu.isAutotile || layoutContextMenu.isTemplate) ? "autotile" : "snap";
        if (wantKind !== layoutContextMenu._aspectRatioMenuKind) {
            MenuInsert.keepCurrent(layoutContextMenu, function () {
                layoutContextMenu._reconcileAspectRatioMenu(wantKind);
            });
            layoutContextMenu._aspectRatioMenuKind = wantKind;
        }
        layoutContextMenu.popup();
    }

    function _reconcileAspectRatioMenu(wantKind: string): void {
        if (wantKind === "snap") {
            const markerIdx = MenuInsert.indexIn(layoutContextMenu, aspectRatioMarker);
            if (markerIdx >= 0)
                layoutContextMenu.insertMenu(markerIdx + 1, aspectRatioSubMenu);
            else
                layoutContextMenu.addMenu(aspectRatioSubMenu);
            return;
        }
        for (let m = 0; m < layoutContextMenu.count; ++m) {
            if (layoutContextMenu.menuAt(m) === aspectRatioSubMenu) {
                layoutContextMenu.takeMenu(m);
                break;
            }
        }
    }

    margins: Metrics.space8
    enter: Transition {}
    exit: Transition {}

    onVisibleChanged: PlacementWindow.holdHistoryInput(layoutContextMenu.parent, layoutContextMenu, visible)
    onClosed: {
        const restoreTarget = layoutContextMenu._returnFocusTarget;
        layoutContextMenu._returnFocusTarget = null;
        if (restoreTarget && restoreTarget.parent && restoreTarget.visible && restoreTarget.enabled)
            restoreTarget.forceActiveFocus();
    }
    Component.onDestruction: PlacementWindow.holdHistoryInput(layoutContextMenu.parent, layoutContextMenu, false)

    Style.MenuItem {
        id: editMenuItem

        objectName: "contextMenuEditItem"
        text: PlacementI18n.i18n("Edit")
        iconName: "edit"
        onTriggered: {
            if (layoutContextMenu.isTemplate)
                layoutContextMenu.library.editTemplate(layoutContextMenu.layoutId);
            else
                layoutContextMenu.library.editLayout(layoutContextMenu.layoutId);
        }
    }

    Instantiator {
        id: screenItemInstantiator

        model: layoutContextMenu._cachedScreens
        onObjectAdded: function (index: int, object: var): void {
            MenuInsert.insertInOrder(layoutContextMenu, screenItemInstantiator, index, object, editMenuItem);
        }
        onObjectRemoved: function (index: int, object: var): void {
            MenuInsert.remove(layoutContextMenu, object);
        }

        delegate: Style.MenuItem {
            required property var modelData
            readonly property string _screenName: (modelData && modelData.name) ? String(modelData.name) : ""

            visible: !layoutContextMenu.isTemplate
            height: layoutContextMenu.isTemplate ? 0 : implicitHeight
            text: PlacementI18n.i18n("Edit on %1", (modelData && modelData.displayLabel) || (modelData && modelData.name) || "")
            iconName: (modelData && modelData.isPrimary) ? "star" : "screen"
            onTriggered: {
                const screenName = _screenName;
                const targetId = layoutContextMenu.layoutId;
                Qt.callLater(function () {
                    if (typeof layoutContextMenu === "undefined" || !layoutContextMenu)
                        return;
                    layoutContextMenu.visible = false;
                    if (screenName.length > 0 && layoutContextMenu.library)
                        layoutContextMenu.library.editLayoutOnScreen(targetId, screenName);
                });
            }
        }
    }

    Style.MenuSeparator {
        visible: layoutContextMenu._cachedScreens.length > 0 && !layoutContextMenu.isTemplate
        height: (layoutContextMenu._cachedScreens.length > 0 && !layoutContextMenu.isTemplate) ? implicitHeight : 0
    }

    Style.MenuItem {
        objectName: "contextMenuOpenTextItem"
        text: PlacementI18n.i18n("Open in Text Editor")
        iconName: "file"
        onTriggered: {
            if (layoutContextMenu.isTemplate)
                layoutContextMenu.library.openTemplateFile(layoutContextMenu.layoutId);
            else if (layoutContextMenu.isAutotile)
                layoutContextMenu.library.openAlgorithm(layoutContextMenu.library.algorithmIdFromLayoutId(layoutContextMenu.layoutId));
            else
                layoutContextMenu.library.openLayoutFile(layoutContextMenu.layoutId);
        }
    }

    Style.MenuSeparator {}

    Style.MenuItem {
        id: defaultItem

        readonly property bool isFamilyDefault: {
            if (!layoutContextMenu.layout || !layoutContextMenu.appSettings)
                return false;
            if (layoutContextMenu.isTemplate)
                return layoutContextMenu.layoutId === layoutContextMenu.appSettings.defaultScrollingTemplate;
            if (layoutContextMenu.isAutotile)
                return layoutContextMenu.layoutId === ("autotile:" + layoutContextMenu.appSettings.defaultAutotileAlgorithm);
            return layoutContextMenu.layoutId === layoutContextMenu.appSettings.defaultLayoutId;
        }

        objectName: "contextMenuDefaultItem"
        text: defaultItem.isFamilyDefault ? PlacementI18n.i18n("Clear Default") : PlacementI18n.i18n("Set as Default")
        iconName: defaultItem.isFamilyDefault ? "clear" : "star"
        enabled: Boolean(layoutContextMenu.layout)
        onTriggered: {
            if (!layoutContextMenu.appSettings)
                return;
            if (layoutContextMenu.isTemplate) {
                layoutContextMenu.edits.beginExternal("scrolling-columns");
                layoutContextMenu.appSettings.defaultScrollingTemplate = defaultItem.isFamilyDefault ? "" : layoutContextMenu.layoutId;
                layoutContextMenu.edits.endExternal();
            } else if (layoutContextMenu.isAutotile) {
                layoutContextMenu.edits.beginExternal("tiling-algorithm");
                layoutContextMenu.appSettings.defaultAutotileAlgorithm = defaultItem.isFamilyDefault ? layoutContextMenu.noLayoutToken : layoutContextMenu.layoutId.replace("autotile:", "");
                layoutContextMenu.edits.endExternal();
            } else {
                layoutContextMenu.edits.beginExternal("snapping-window-behavior");
                layoutContextMenu.appSettings.defaultLayoutId = defaultItem.isFamilyDefault ? layoutContextMenu.noLayoutToken : layoutContextMenu.layoutId;
                layoutContextMenu.edits.endExternal();
            }
        }
    }

    Style.MenuItem {
        objectName: "contextMenuVisibilityItem"
        text: layoutContextMenu.layout && layoutContextMenu.layout.hiddenFromSelector ? PlacementI18n.i18n("Show in Zone Selector") : PlacementI18n.i18n("Hide from Zone Selector")
        iconName: layoutContextMenu.layout && layoutContextMenu.layout.hiddenFromSelector ? "eye" : "eyeOff"
        visible: !layoutContextMenu.isTemplate
        height: !layoutContextMenu.isTemplate ? implicitHeight : 0
        onTriggered: layoutContextMenu.library.setHidden(layoutContextMenu.layoutId, !(layoutContextMenu.layout && layoutContextMenu.layout.hiddenFromSelector))
    }

    Style.MenuItem {
        readonly property bool perLayoutAuto: Boolean(layoutContextMenu.layout && layoutContextMenu.layout.autoAssign === true)
        readonly property bool globalAuto: Boolean(layoutContextMenu.appSettings && layoutContextMenu.appSettings.autoAssignAllLayouts === true)

        objectName: "contextMenuAutoAssignItem"
        text: globalAuto ? PlacementI18n.i18n("Auto-assign forced on (global setting)") : (perLayoutAuto ? PlacementI18n.i18n("Disable Auto-assign") : PlacementI18n.i18n("Enable Auto-assign"))
        iconName: (perLayoutAuto || globalAuto) ? "window" : "windowNew"
        visible: !layoutContextMenu.isAutotile && !layoutContextMenu.isTemplate
        height: (!layoutContextMenu.isAutotile && !layoutContextMenu.isTemplate) ? implicitHeight : 0
        enabled: !globalAuto
        onTriggered: layoutContextMenu.library.setAutoAssign(layoutContextMenu.layoutId, !perLayoutAuto)
    }

    Style.MenuSeparator {
        id: aspectRatioMarker

        visible: !layoutContextMenu.isAutotile && layoutContextMenu._aspectRatioMenuKind === "snap"
        height: (!layoutContextMenu.isAutotile && layoutContextMenu._aspectRatioMenuKind === "snap") ? implicitHeight : 0
    }

    Style.MenuSeparator {
        visible: !layoutContextMenu.isAutotile && layoutContextMenu._aspectRatioMenuKind === "snap"
        height: (!layoutContextMenu.isAutotile && layoutContextMenu._aspectRatioMenuKind === "snap") ? implicitHeight : 0
    }

    Style.MenuItem {
        objectName: "contextMenuDuplicateItem"
        text: PlacementI18n.i18n("Duplicate")
        iconName: "copy"
        visible: !layoutContextMenu.isAutotile
        height: !layoutContextMenu.isAutotile ? implicitHeight : 0
        onTriggered: {
            if (layoutContextMenu.isTemplate)
                layoutContextMenu.library.duplicateTemplate(layoutContextMenu.layoutId);
            else
                layoutContextMenu.library.duplicateLayout(layoutContextMenu.layoutId);
        }
    }

    Style.MenuItem {
        objectName: "contextMenuExportItem"
        text: PlacementI18n.i18n("Export")
        iconName: "upload"
        visible: !layoutContextMenu.isAutotile
        height: !layoutContextMenu.isAutotile ? implicitHeight : 0
        onTriggered: {
            const targetId = layoutContextMenu.layoutId;
            const isTmpl = layoutContextMenu.isTemplate;
            Qt.callLater(function () {
                if (typeof layoutContextMenu === "undefined" || !layoutContextMenu)
                    return;
                layoutContextMenu.exportRequested(targetId, isTmpl);
            });
        }
    }

    Style.MenuSeparator {
        visible: Boolean(layoutContextMenu.layout && !layoutContextMenu.layout.isSystem && !layoutContextMenu.isAutotile)
        height: Boolean(layoutContextMenu.layout && !layoutContextMenu.layout.isSystem && !layoutContextMenu.isAutotile) ? implicitHeight : 0
    }

    Style.MenuItem {
        objectName: "contextMenuDeleteItem"
        text: PlacementI18n.i18n("Delete")
        iconName: "trash"
        danger: true
        visible: Boolean(layoutContextMenu.layout && !layoutContextMenu.layout.isSystem && !layoutContextMenu.isAutotile)
        height: Boolean(layoutContextMenu.layout && !layoutContextMenu.layout.isSystem && !layoutContextMenu.isAutotile) ? implicitHeight : 0
        onTriggered: {
            const targetLayout = layoutContextMenu.layout;
            Qt.callLater(function () {
                if (typeof layoutContextMenu === "undefined" || !layoutContextMenu)
                    return;
                layoutContextMenu.deleteRequested(targetLayout);
            });
        }
    }

    Style.MenuSeparator {
        visible: layoutContextMenu.isAutotile
        height: layoutContextMenu.isAutotile ? implicitHeight : 0
    }

    Style.MenuItem {
        text: PlacementI18n.i18n("Duplicate")
        iconName: "copy"
        visible: layoutContextMenu.isAutotile
        height: layoutContextMenu.isAutotile ? implicitHeight : 0
        onTriggered: layoutContextMenu.library.duplicateAlgorithm(layoutContextMenu.library.algorithmIdFromLayoutId(layoutContextMenu.layoutId))
    }

    Style.MenuItem {
        text: PlacementI18n.i18n("Export")
        iconName: "upload"
        visible: layoutContextMenu.isAutotile
        height: layoutContextMenu.isAutotile ? implicitHeight : 0
        onTriggered: {
            const targetId = layoutContextMenu.layoutId;
            Qt.callLater(function () {
                if (typeof layoutContextMenu === "undefined" || !layoutContextMenu)
                    return;
                layoutContextMenu.exportRequested(targetId, false);
            });
        }
    }

    Style.MenuSeparator {
        visible: Boolean(layoutContextMenu.isAutotile && layoutContextMenu.layout && !layoutContextMenu.layout.isSystem)
        height: Boolean(layoutContextMenu.isAutotile && layoutContextMenu.layout && !layoutContextMenu.layout.isSystem) ? implicitHeight : 0
    }

    Style.MenuItem {
        text: PlacementI18n.i18n("Delete")
        iconName: "trash"
        danger: true
        visible: Boolean(layoutContextMenu.isAutotile && layoutContextMenu.layout && !layoutContextMenu.layout.isSystem)
        height: Boolean(layoutContextMenu.isAutotile && layoutContextMenu.layout && !layoutContextMenu.layout.isSystem) ? implicitHeight : 0
        onTriggered: {
            const targetLayout = layoutContextMenu.layout;
            Qt.callLater(function () {
                if (typeof layoutContextMenu === "undefined" || !layoutContextMenu)
                    return;
                layoutContextMenu.deleteRequested(targetLayout);
            });
        }
    }
}
