// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/ExportFileName.js" as ExportFileName
import "../../js/GroupSortLogic.js" as Core
import "../../js/LayoutFilterLogic.js" as Logic
import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings as Settings
import Phosphor.Style as Style
import org.phosphor.control
import org.phosphor.placementsettings

// Shared layout / algorithm / scrolling-template library browser page.
// Instantiated by SnappingLayoutsPage (viewMode 0), TilingLibraryPage (viewMode 1),
// and ScrollingTemplatesPage (viewMode 2).
Settings.SettingsFlickable {
    id: root

    readonly property Item _overlay: T.Overlay.overlay
    readonly property var settingsBridge: PlacementContext.settings

    required property QtObject controller
    required property ApplicationController settingsApp
    readonly property QtObject catalog: controller.parts.catalog
    readonly property QtObject library: controller.parts.library
    readonly property QtObject algorithms: controller.parts.algorithms
    readonly property QtObject order: controller.parts.order
    readonly property QtObject scope: controller.parts.scope
    readonly property QtObject edits: controller.parts.edits
    readonly property QtObject assignments: controller.parts.assignments

    readonly property var _inUseByCard: {
        if (!root.assignments || !root.scope)
            return ({});
        void root.assignments.disableListsRevision;
        return root.assignments.layoutsInUse(root.assignments.screenStates, root.viewMode, root.scope.screens);
    }

    readonly property QtObject _contextMenu: root.Window.window ? LayoutMenus.contextMenu(root.Window.window, root.library, root.scope, root.edits) : null

    readonly property real cardHeight: 192
    readonly property real minCardWidth: 224
    required property int viewMode
    property string selectedLayoutId: ""
    property var groupsModel: []

    property var _layoutToDelete: null
    property Item _deleteReturnFocusTarget: null

    readonly property var tilingCapabilityGroups: [
        {
            "key": "masterCount",
            "label": PlacementI18n.i18n("Master Count"),
            "order": 0,
            "test": a => a.supportsMasterCount === true
        },
        {
            "key": "splitRatio",
            "label": PlacementI18n.i18n("Split Ratio"),
            "order": 1,
            "test": a => a.supportsSplitRatio === true
        },
        {
            "key": "overlapping",
            "label": PlacementI18n.i18n("Overlapping Zones"),
            "order": 2,
            "test": a => a.producesOverlappingZones === true
        },
        {
            "key": "persistent",
            "label": PlacementI18n.i18n("Persistent (Memory)"),
            "order": 3,
            "test": a => a.supportsMemory === true
        },
        {
            "key": "customParams",
            "label": PlacementI18n.i18n("Custom Parameters"),
            "order": 4,
            "test": a => a.supportsCustomParams === true
        },
        {
            "key": "reflowsOnResize",
            "label": PlacementI18n.i18n("Reflows"),
            "order": 5,
            "test": a => a.reflowsOnResize === true
        },
        {
            "key": "scriptState",
            "label": PlacementI18n.i18n("Script State"),
            "order": 6,
            "test": a => a.supportsScriptState === true
        },
        {
            "key": "singleWindow",
            "label": PlacementI18n.i18n("Single Window"),
            "order": 7,
            "test": a => a.supportsSingleWindow === true
        },
        {
            "key": "reflowsOnFocus",
            "label": PlacementI18n.i18n("Follows Focus"),
            "order": 8,
            "test": a => a.reflowsOnFocus === true
        }
    ]

    function filePathFromUrl(url: var): string {
        return FileUrl.toLocalFile(url);
    }

    function exportFileName(layoutId: string, suffix: string): string {
        const all = root.catalog ? (root.catalog.layouts || []) : [];
        let name = "";
        for (let i = 0; i < all.length; ++i) {
            if (String(all[i].id) === String(layoutId)) {
                name = all[i].displayName || "";
                break;
            }
        }
        return ExportFileName.forDisplayName(name, suffix, "export");
    }

    function rebuildModel(): void {
        root.holdContentHeight();
        const allLayouts = root.catalog ? (root.catalog.layouts || []) : [];
        let filtered = [];
        for (let i = 0; i < allLayouts.length; ++i) {
            const isAutotile = allLayouts[i].isAutotile === true;
            const isTemplate = allLayouts[i].isScrollingTemplate === true;
            if (root.viewMode === 0 && !isAutotile && !isTemplate)
                filtered.push(allLayouts[i]);
            else if (root.viewMode === 1 && isAutotile)
                filtered.push(allLayouts[i]);
            else if (root.viewMode === 2 && isTemplate)
                filtered.push(allLayouts[i]);
        }
        const search = filterBar.filterText.toLowerCase();
        if (root.viewMode === 2) {
            filtered = filtered.filter(item => (item.isSystem === true ? filterBar.showBuiltInTemplates : filterBar.showUserTemplates));
            if (search.length > 0)
                filtered = filtered.filter(item => (item.displayName || "").toLowerCase().includes(search) || (item.description || "").toLowerCase().includes(search));
        } else if (root.viewMode === 0) {
            filtered = Logic.applySnappingFilters(filtered, search, filterBar);
        } else {
            filtered = Logic.applyTilingFilters(filtered, search, filterBar);
        }
        const groups = root.buildGroups(filtered, filterBar.groupByIndex);
        const customOrder = root.viewMode === 1 ? root.order.effectiveOrder().map(id => "autotile:" + id) : root.order.effectiveOrder();
        Logic.sortItems(groups, filterBar.sortByIndex, filterBar.sortAscending, customOrder);
        const isNoneGroup = root.viewMode === 2 ? filterBar.groupByIndex === filterBar.groupTemplateNone : (root.viewMode === 0 ? filterBar.groupByIndex === filterBar.groupSnappingNone : filterBar.groupByIndex === filterBar.groupTilingNone);
        root.groupsModel = Core.finalizeGroups(groups, isNoneGroup);
    }

    function selectDefaultLayout(mode: int): void {
        let defaultId = "";
        if (root.settingsBridge) {
            if (mode === 2) {
                defaultId = root.settingsBridge.defaultScrollingTemplate || "";
            } else if (mode === 1) {
                const algo = root.settingsBridge.defaultAutotileAlgorithm || "";
                defaultId = algo.length > 0 ? ("autotile:" + algo) : "";
            } else {
                defaultId = root.settingsBridge.defaultLayoutId || "";
            }
        }
        const inUseId = root._firstCardId(mode, id => root.inUseScreens(id).length > 0);
        if (inUseId) {
            root.selectedLayoutId = inUseId;
            return;
        }
        if (defaultId && root._ownsLayoutId(defaultId)) {
            root.selectedLayoutId = defaultId;
            return;
        }
        const firstId = root._firstCardId(mode, () => true);
        if (firstId)
            root.selectedLayoutId = firstId;
    }

    function inUseScreens(layoutId: string): string {
        if (!root.assignments)
            return "";
        return root._inUseByCard[root.assignments.inUseKey(layoutId)] || "";
    }

    function _firstCardId(mode: int, accept: var): string {
        const sections = root.groupsModel || [];
        for (let i = 0; i < sections.length; ++i) {
            const items = sections[i].items || [];
            for (let j = 0; j < items.length; ++j) {
                const item = items[j];
                const itemIsAutotile = item.isAutotile === true;
                const itemIsTemplate = item.isScrollingTemplate === true;
                const matchesMode = mode === 2 ? itemIsTemplate : ((mode === 1) === itemIsAutotile && !itemIsTemplate);
                if (matchesMode && item.id && accept(String(item.id)))
                    return String(item.id);
            }
        }
        return "";
    }

    function selectLayoutById(layoutId: string): void {
        if (layoutId)
            root.selectedLayoutId = layoutId;
    }

    function buildGroups(filtered: var, groupIdx: int): var {
        if (root.viewMode === 2) {
            if (groupIdx === filterBar.groupTemplateSource)
                return Core.groupByBoolKey(filtered, item => item.isSystem === true, "builtin", PlacementI18n.i18n("Built-in"), "user", PlacementI18n.i18n("Your Templates"));
            return Core.ungrouped(filtered, PlacementI18n.i18n("All templates"));
        }
        if (root.viewMode === 1) {
            if (groupIdx === filterBar.groupCapability)
                return Logic.groupByCapability(filtered, root.tilingCapabilityGroups, PlacementI18n.i18n("Other"));
            if (groupIdx === filterBar.groupTilingSource)
                return Core.groupByBoolKey(filtered, item => Logic.isBuiltIn(item), "builtin", PlacementI18n.i18n("Built-in"), "user", PlacementI18n.i18n("User Scripts"));
            if (groupIdx === filterBar.groupTilingVisibility)
                return Core.groupByBoolKey(filtered, item => item.hiddenFromSelector !== true, "visible", PlacementI18n.i18n("Visible"), "hidden", PlacementI18n.i18n("Hidden"));
            return Core.ungrouped(filtered, PlacementI18n.i18n("All algorithms"));
        }
        if (groupIdx === filterBar.groupAspectRatio)
            return Logic.groupByAspectRatio(filtered);
        if (groupIdx === filterBar.groupZoneCount)
            return Logic.groupByZoneCount(filtered, count => count === 1 ? PlacementI18n.i18n("1 zone") : PlacementI18n.i18n("%1 zones", count), PlacementI18n.i18n("Unknown"));
        if (groupIdx === filterBar.groupAutoManual)
            return Core.groupByBoolKey(filtered, item => item.autoAssign === true, "auto", PlacementI18n.i18n("Auto"), "manual", PlacementI18n.i18n("Manual"));
        if (groupIdx === filterBar.groupSource)
            return Core.groupByBoolKey(filtered, item => Logic.isBuiltIn(item), "builtin", PlacementI18n.i18n("Built-in"), "user", PlacementI18n.i18n("User Layouts"));
        if (groupIdx === filterBar.groupVisibility)
            return Core.groupByBoolKey(filtered, item => item.hiddenFromSelector !== true, "visible", PlacementI18n.i18n("Visible"), "hidden", PlacementI18n.i18n("Hidden"));
        return Core.ungrouped(filtered, PlacementI18n.i18n("All layouts"));
    }

    function _familyViewMode(isAutotile: bool, isTemplate: bool): int {
        return isAutotile ? 1 : (isTemplate ? 2 : 0);
    }

    function _ownsLayoutId(layoutId: string): bool {
        const sections = root.groupsModel || [];
        for (let i = 0; i < sections.length; ++i) {
            const items = sections[i].items || [];
            for (let j = 0; j < items.length; ++j) {
                if (String(items[j].id) === String(layoutId))
                    return true;
            }
        }
        return false;
    }

    function _groupCountLabel(count: int): string {
        if (root.viewMode === 2)
            return count === 1 ? PlacementI18n.i18n("1 template") : PlacementI18n.i18n("%1 templates", count);
        if (root.viewMode === 1)
            return count === 1 ? PlacementI18n.i18n("1 algorithm") : PlacementI18n.i18n("%1 algorithms", count);
        return count === 1 ? PlacementI18n.i18n("1 layout") : PlacementI18n.i18n("%1 layouts", count);
    }

    function _openDeleteConfirm(layout: var): void {
        if (!layout || deleteConfirmPopup.opened)
            return;
        root._deleteReturnFocusTarget = root.Window.activeFocusItem ?? null;
        root._layoutToDelete = layout;
        deleteConfirmPopup.open();
    }

    function _openNewAlgorithmDialog(): void {
        if (!newAlgorithmDialogLoader.item) {
            newAlgorithmDialogLoader.setSource(Qt.resolvedUrl("../tiling/NewAlgorithmDialog.qml"), {
                "library": root.library,
                "algorithms": root.algorithms
            });
        }
        if (newAlgorithmDialogLoader.item)
            newAlgorithmDialogLoader.item.open();
    }

    objectName: "layoutBrowserPage"
    contentWidth: width
    naturalContentHeight: content.implicitHeight + 2 * Metrics.pageMargin
    clip: true

    Component.onCompleted: {
        root.rebuildModel();
        root.selectDefaultLayout(root.viewMode);
    }

    Connections {
        target: root.catalog

        function onLayoutsChanged() {
            root.rebuildModel();
        }
    }

    Connections {
        target: root.library

        function onLayoutAdded(layoutId) {
            Qt.callLater(() => {
                if (typeof root === "undefined" || !root)
                    return;
                if (root._ownsLayoutId(layoutId))
                    root.selectLayoutById(layoutId);
            });
        }

        function onLayoutImportFinished(count, message) {
            if (root.viewMode !== 0)
                return;
            PlacementWindow.showToast(root, message);
        }

        function onAlgorithmCreated(algorithmId) {
            root.rebuildModel();
            if (root.viewMode === 1)
                root.selectedLayoutId = "autotile:" + algorithmId;
        }

        function onAlgorithmOperationFailed(reason) {
            if (root.viewMode !== 1)
                return;
            Qt.callLater(function () {
                if (typeof root === "undefined" || !root)
                    return;
                const dialogOpen = Boolean(newAlgorithmDialogLoader.item && newAlgorithmDialogLoader.item.opened);
                if (!dialogOpen)
                    PlacementWindow.showToast(root, reason);
            });
        }

        function onLayoutOperationFailed(reason) {
            if (!root.visible)
                return;
            Qt.callLater(function () {
                if (typeof root === "undefined" || !root)
                    return;
                if (!newLayoutDialog.opened)
                    PlacementWindow.showToast(root, reason);
            });
        }
    }

    Connections {
        enabled: root._contextMenu !== null
        target: root._contextMenu

        function onDeleteRequested(layout) {
            if (root.viewMode !== root._familyViewMode(Boolean(layout && layout.isAutotile === true), Boolean(layout && layout.isScrollingTemplate === true)))
                return;
            root._openDeleteConfirm(layout);
        }

        function onExportRequested(layoutId, isTemplateExport) {
            if (root.viewMode !== root._familyViewMode(layoutId.startsWith("autotile:"), isTemplateExport))
                return;
            const seededName = root.exportFileName(layoutId, root.viewMode === 1 ? "luau" : "json");
            if (layoutId.startsWith("autotile:")) {
                algorithmExportDialog.algorithmId = root.library.algorithmIdFromLayoutId(layoutId);
                algorithmExportDialog.selectedFile = algorithmExportDialog.currentFolder + "/" + seededName;
                algorithmExportDialog.open();
            } else if (isTemplateExport) {
                templateExportDialog.templateId = layoutId;
                templateExportDialog.selectedFile = templateExportDialog.currentFolder + "/" + seededName;
                templateExportDialog.open();
            } else {
                exportDialog.layoutId = layoutId;
                exportDialog.selectedFile = exportDialog.currentFolder + "/" + seededName;
                exportDialog.open();
            }
        }
    }

    Column {
        id: content

        x: root.centeredContentX
        y: Metrics.space8
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        LayoutManageCard {
            id: manageCard

            width: parent.width
            viewMode: root.viewMode
            library: root.library
            onRequestImportTemplate: templateImportDialog.open()
            onRequestOpenTemplatesFolder: root.library.openTemplatesFolder()
            onRequestImportLayout: importDialog.open()
            onRequestImportFromConfig: sourceId => root.library.importLayoutsFromConfig(sourceId)
            onRequestImportSourceFile: source => {
                sourceFileDialog.sourceId = source.id;
                sourceFileDialog.title = source.fileDialogTitle;
                sourceFileDialog.nameFilters = source.fileNameFilters.length > 0 ? source.fileNameFilters : [PlacementI18n.i18n("All files (*)")];
                sourceFileDialog.open();
            }
            onRequestOpenLayoutsFolder: root.library.openLayoutsFolder()
            onRequestImportAlgorithm: algorithmImportDialog.open()
            onRequestOpenAlgorithmsFolder: root.library.openAlgorithmsFolder()

            Component.onCompleted: root.registerSearchAnchor(manageCard.searchAnchor, manageCard)
            Component.onDestruction: root.unregisterSearchAnchor(manageCard.searchAnchor, manageCard)
        }

        // ── Search, Filter, New, and Group/Sort toolbar ──────────────────
        Column {
            width: parent.width
            spacing: Metrics.space8

            Item {
                width: parent.width
                height: Math.max(searchField.implicitHeight, toolbarActions.implicitHeight)

                SearchField {
                    id: searchField

                    objectName: "layoutBrowserSearchField"
                    anchors.left: parent.left
                    anchors.right: toolbarActions.left
                    anchors.rightMargin: Metrics.gap
                    anchors.verticalCenter: parent.verticalCenter
                    placeholderText: root.viewMode === 2 ? PlacementI18n.i18n("Search templates…") : (root.viewMode === 0 ? PlacementI18n.i18n("Search layouts…") : PlacementI18n.i18n("Search algorithms…"))
                    Accessible.name: root.viewMode === 2 ? PlacementI18n.i18n("Search templates") : (root.viewMode === 0 ? PlacementI18n.i18n("Search layouts") : PlacementI18n.i18n("Search algorithms"))
                    onTextChanged: filterBar.setSearchText(text)

                    Connections {
                        target: filterBar

                        function onSearchCleared() {
                            if (searchField.text.length > 0)
                                searchField.clear();
                        }
                    }
                }

                Row {
                    id: toolbarActions

                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Metrics.gap

                    PushButton {
                        id: filterButton

                        objectName: "layoutBrowserFilterButton"
                        highlighted: filterBar.hasActiveFilters
                        icon.name: "filter"
                        text: filterBar.activeFilterCount > 0 ? PlacementI18n.i18nc("@action:button", "Filter (%1)", filterBar.activeFilterCount) : PlacementI18n.i18nc("@action:button", "Filter")
                        Accessible.name: filterBar.hasActiveFilters ? PlacementI18n.i18nc("@action:button", "Filter (active)") : PlacementI18n.i18nc("@action:button", "Filter")
                        onClicked: filterBar.popupFilterMenu()
                    }

                    PushButton {
                        id: newButton

                        objectName: "layoutBrowserNewButton"
                        highlighted: true
                        icon.name: "plus"
                        text: root.viewMode === 2 ? PlacementI18n.i18n("New Template") : (root.viewMode === 0 ? PlacementI18n.i18n("New Layout") : PlacementI18n.i18n("New Algorithm"))
                        onClicked: {
                            if (root.viewMode === 2)
                                root.library.editTemplate("");
                            else if (root.viewMode === 0)
                                newLayoutDialog.open();
                            else
                                root._openNewAlgorithmDialog();
                        }
                    }
                }
            }

            LayoutFilterBar {
                id: filterBar

                objectName: "layoutFilterBar"
                width: parent.width
                viewMode: root.viewMode
                order: root.order
                filterAnchor: filterButton
                onFilterSettingsChanged: root.rebuildModel()
            }
        }

        // ── Empty state ──────────────────────────────────────────────────
        EmptyState {
            objectName: "layoutBrowserEmptyState"
            width: parent.width
            visible: root.groupsModel.length === 0
            iconName: "grid"
            text: {
                if (root.viewMode === 2)
                    return filterBar.hasActiveFilters ? PlacementI18n.i18n("No matching templates") : PlacementI18n.i18n("No scrolling templates available");
                if (filterBar.hasActiveFilters)
                    return root.viewMode === 1 ? PlacementI18n.i18n("No matching algorithms") : PlacementI18n.i18n("No matching layouts");
                return root.viewMode === 1 ? PlacementI18n.i18n("No autotile algorithms available") : PlacementI18n.i18n("No layouts available");
            }

            Column {
                spacing: Metrics.space8

                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Math.min(implicitWidth, Math.max(200, content.width - 2 * Metrics.pageMargin))
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                    text: {
                        if (filterBar.hasActiveFilters) {
                            const hints = [];
                            if (root.viewMode === 0 && !filterBar.showBuiltInLayouts && !filterBar.showUserLayouts)
                                hints.push(PlacementI18n.i18n("Both Built-in and User layout sources are hidden"));
                            if (root.viewMode === 0 && !filterBar.showAutoLayouts && !filterBar.showManualLayouts)
                                hints.push(PlacementI18n.i18n("Both Auto and Manual layout types are hidden"));
                            if (root.viewMode === 1 && !filterBar.showBuiltInAlgorithms && !filterBar.showUserAlgorithms)
                                hints.push(PlacementI18n.i18n("Both Built-in and User algorithm sources are hidden"));
                            if (root.viewMode === 2 && !filterBar.showBuiltInTemplates && !filterBar.showUserTemplates)
                                hints.push(PlacementI18n.i18n("Both Built-in and Your Templates sources are hidden"));
                            return hints.length > 0 ? hints.join("\n") : PlacementI18n.i18n("Try adjusting your filters or search terms");
                        }
                        if (root.viewMode === 2)
                            return PlacementI18n.i18n("Start the daemon to create a template, or import one");
                        return root.viewMode === 1 ? PlacementI18n.i18n("Start the daemon or add a tiling algorithm") : PlacementI18n.i18n("Start the daemon or create a new layout");
                    }
                }

                PushButton {
                    objectName: "layoutBrowserResetFiltersButton"
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: filterBar.hasActiveFilters
                    flat: true
                    icon.name: "restart"
                    text: PlacementI18n.i18n("Reset Filters")
                    onClicked: filterBar.resetFilters()
                }
            }
        }

        // ── Grouped layout cards ─────────────────────────────────────────
        Repeater {
            model: root.groupsModel

            delegate: Column {
                id: groupContainer

                required property var modelData
                property bool expanded: true
                readonly property bool hasHeader: modelData.label.length > 0
                readonly property int itemCount: modelData.items ? modelData.items.length : 0

                objectName: hasHeader ? ("layoutGroup_" + modelData.label) : "layoutGroup_ungrouped"
                width: content.width
                spacing: Metrics.space8

                Item {
                    width: parent.width
                    height: visible ? Math.max(Metrics.lineHeading, groupTrailing.implicitHeight) : 0
                    visible: groupContainer.hasHeader

                    Text {
                        anchors.left: parent.left
                        anchors.right: groupTrailing.left
                        anchors.rightMargin: Metrics.space12
                        anchors.verticalCenter: parent.verticalCenter
                        text: groupContainer.modelData.label
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.text
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textHeading
                        font.weight: Metrics.weightStrong
                        Accessible.role: Accessible.Heading
                        Accessible.name: text
                    }

                    Row {
                        id: groupTrailing

                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Metrics.space8

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            text: root._groupCountLabel(groupContainer.itemCount)
                            textFormat: Text.PlainText
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textLabel
                            font.weight: Metrics.weightBody
                        }

                        IconButton {
                            anchors.verticalCenter: parent.verticalCenter
                            iconName: groupContainer.expanded ? "chevronDown" : "chevronRight"
                            text: groupContainer.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
                            onClicked: groupContainer.expanded = !groupContainer.expanded
                        }
                    }
                }

                Flow {
                    id: cardFlow

                    readonly property int _columns: Math.max(1, Math.floor((width + spacing) / (root.minCardWidth + spacing)))
                    readonly property real _cardWidth: Math.floor((width - spacing * (_columns - 1)) / _columns)

                    width: parent.width
                    visible: !groupContainer.hasHeader || groupContainer.expanded
                    spacing: Metrics.gap

                    Repeater {
                        model: groupContainer.modelData.items

                        LayoutGridDelegate {
                            appSettings: root.settingsBridge
                            library: root.library
                            cellWidth: cardFlow._cardWidth
                            cellHeight: cardFlow._cardWidth * (root.cardHeight / root.minCardWidth)
                            viewMode: root.viewMode
                            isSelected: String(modelData.id) === root.selectedLayoutId
                            inUseScreens: root.inUseScreens(String(modelData.id))
                            contextMenuEnabled: root._contextMenu !== null
                            onSelected: root.selectedLayoutId = String(modelData.id)
                            onActivated: layoutId => {
                                if (root.viewMode === 2)
                                    root.library.editTemplate(layoutId);
                                else
                                    root.library.editLayout(layoutId);
                            }
                            onDeleteRequested: layout => root._openDeleteConfirm(layout)
                            onContextMenuRequested: layout => {
                                if (root._contextMenu)
                                    root._contextMenu.showForLayout(layout);
                            }
                        }
                    }
                }
            }
        }
    }

    // ── File dialogs ─────────────────────────────────────────────────────
    FileDialog {
        id: importDialog

        title: PlacementI18n.i18n("Import Layout")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: root.library.importLayout(root.filePathFromUrl(selectedFile))
    }

    FileDialog {
        id: exportDialog

        property string layoutId: ""

        title: PlacementI18n.i18n("Export Layout")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)")]
        defaultSuffix: "json"
        fileMode: FileDialog.SaveFile
        onAccepted: root.library.exportLayout(exportDialog.layoutId, root.filePathFromUrl(selectedFile))
    }

    FileDialog {
        id: algorithmImportDialog

        title: PlacementI18n.i18n("Import Tiling Algorithm")
        nameFilters: [PlacementI18n.i18n("Luau files (*.luau)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            if (root.library.importAlgorithm(root.filePathFromUrl(selectedFile)))
                PlacementWindow.showToast(root, PlacementI18n.i18n("Algorithm imported"));
        }
    }

    FileDialog {
        id: algorithmExportDialog

        property string algorithmId: ""

        title: PlacementI18n.i18n("Export Algorithm")
        nameFilters: [PlacementI18n.i18n("Luau files (*.luau)")]
        defaultSuffix: "luau"
        fileMode: FileDialog.SaveFile
        onAccepted: root.library.exportAlgorithm(algorithmExportDialog.algorithmId, root.filePathFromUrl(selectedFile))
    }

    FileDialog {
        id: templateImportDialog

        title: PlacementI18n.i18n("Import Scrolling Template")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: root.library.importTemplate(root.filePathFromUrl(selectedFile))
    }

    FileDialog {
        id: templateExportDialog

        property string templateId: ""

        title: PlacementI18n.i18n("Export Scrolling Template")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)")]
        defaultSuffix: "json"
        fileMode: FileDialog.SaveFile
        onAccepted: root.library.exportTemplate(templateExportDialog.templateId, root.filePathFromUrl(selectedFile))
    }

    FileDialog {
        id: sourceFileDialog

        property string sourceId: ""

        fileMode: FileDialog.OpenFile
        onAccepted: root.library.importLayoutsFromFile(sourceFileDialog.sourceId, root.filePathFromUrl(selectedFile))
    }

    // ── Creation wizards ─────────────────────────────────────────────────
    NewLayoutDialog {
        id: newLayoutDialog

        objectName: "newLayoutDialog"
        library: root.library
    }

    // Loaded on demand for tiling mode only so snapping and scrolling views
    // avoid instantiating the tiling wizard until requested. It has no source
    // until _openNewAlgorithmDialog() sets one. It stays active, because
    // setSource() loads nothing in a Loader that is not active.
    Loader {
        id: newAlgorithmDialogLoader
    }

    // ── Delete confirmation modal ────────────────────────────────────────
    T.Popup {
        id: deleteConfirmPopup

        readonly property bool isAlgorithm: Boolean(root._layoutToDelete && root._layoutToDelete.isAutotile === true)
        readonly property bool isTemplate: Boolean(root._layoutToDelete && root._layoutToDelete.isScrollingTemplate === true)

        objectName: "deleteConfirmDialogPopup"
        parent: root._overlay ?? root
        x: parent ? Math.round((parent.width - width) / 2) : 0
        y: parent ? Math.round((parent.height - height) / 2) : 0
        width: parent ? Math.max(0, Math.min(440, parent.width - 2 * Metrics.space24)) : 440
        height: parent ? Math.min(deleteConfirmCard.implicitHeight, Math.max(0, parent.height - 2 * Metrics.space24)) : deleteConfirmCard.implicitHeight
        padding: 0
        margins: Metrics.space8
        modal: true
        dim: true
        focus: true
        closePolicy: T.Popup.CloseOnEscape

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        background: Item {}

        onVisibleChanged: PlacementWindow.holdHistoryInput(root, deleteConfirmPopup, visible)
        onOpened: deleteConfirmCard.forceActiveFocus()
        onClosed: {
            root._layoutToDelete = null;
            const restoreTarget = root._deleteReturnFocusTarget;
            root._deleteReturnFocusTarget = null;
            if (restoreTarget && restoreTarget.parent && restoreTarget.visible && restoreTarget.enabled)
                restoreTarget.forceActiveFocus();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, deleteConfirmPopup, false)

        contentItem: DialogCard {
            id: deleteConfirmCard

            objectName: "deleteConfirmDialogCard"
            width: deleteConfirmPopup.availableWidth
            title: deleteConfirmPopup.isTemplate ? PlacementI18n.i18n("Delete Template") : (deleteConfirmPopup.isAlgorithm ? PlacementI18n.i18n("Delete Algorithm") : PlacementI18n.i18n("Delete Layout"))
            text: root._layoutToDelete ? PlacementI18n.i18n("Are you sure you want to delete “%1”?", root._layoutToDelete.displayName || "") : ""
            acceptText: PlacementI18n.i18n("Delete")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"

            onAccepted: {
                if (!deleteConfirmPopup.opened)
                    return;
                if (root._layoutToDelete) {
                    if (deleteConfirmPopup.isTemplate) {
                        root.library.deleteTemplate(root._layoutToDelete.id);
                    } else if (deleteConfirmPopup.isAlgorithm) {
                        const algoId = root.library.algorithmIdFromLayoutId(root._layoutToDelete.id);
                        root.library.deleteAlgorithm(algoId);
                    } else {
                        root.library.deleteLayout(root._layoutToDelete.id);
                    }
                    root._layoutToDelete = null;
                }
                deleteConfirmPopup.close();
            }
            onRejected: deleteConfirmPopup.close()
        }
    }
}
