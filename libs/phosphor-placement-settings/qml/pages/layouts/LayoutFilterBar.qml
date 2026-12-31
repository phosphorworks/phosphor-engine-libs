// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtCore
import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Group, sort, and filter controls for LayoutBrowserPage.
// Options are selected by viewMode (0 = Snapping, 1 = Tiling, 2 = Scrolling
// Templates), fixed for the instance's lifetime.
Item {
    id: root

    readonly property Item _overlay: T.Overlay.overlay

    required property int viewMode
    required property QtObject order
    // Optional button in the host toolbar to anchor the filter popover to.
    property Item filterAnchor: null

    // ── Exposed state: group / sort ─────────────────────────────────────────
    property int groupByIndex: 0
    property int sortByIndex: 0
    property bool sortAscending: true
    property string filterText: ""

    // ── Exposed state: shared filters ───────────────────────────────────────
    property bool showHidden: true

    // ── Exposed state: snapping filters (all ON = show everything) ──────────
    property bool showAspectAny: true
    property bool showAspectStandard: true
    property bool showAspectUltrawide: true
    property bool showAspectSuperUltrawide: true
    property bool showAspectPortrait: true
    property bool showAutoLayouts: true
    property bool showManualLayouts: true
    property bool showBuiltInLayouts: true
    property bool showUserLayouts: true

    // ── Exposed state: template filters ─────────────────────────────────────
    property bool showBuiltInTemplates: true
    property bool showUserTemplates: true

    // ── Exposed state: tiling filters ───────────────────────────────────────
    property bool showBuiltInAlgorithms: true
    property bool showUserAlgorithms: true
    property bool showMasterCount: true
    property bool showSplitRatio: true
    property bool showOverlapping: true
    property bool showPersistent: true
    property bool showCustomParams: true
    property bool showReflowsOnResize: true
    property bool showScriptState: true
    property bool showSingleWindow: true
    property bool showReflowsOnFocus: true

    // ── Group-by index constants (must match model order below) ─────────────
    readonly property int groupAspectRatio: 0
    readonly property int groupZoneCount: 1
    readonly property int groupAutoManual: 2
    readonly property int groupSource: 3
    readonly property int groupVisibility: 4
    readonly property int groupSnappingNone: 5

    readonly property int groupTemplateSource: 0
    readonly property int groupTemplateNone: 1

    readonly property int groupCapability: 0
    readonly property int groupTilingSource: 1
    readonly property int groupTilingVisibility: 2
    readonly property int groupTilingNone: 3

    readonly property var snappingGroupModel: [PlacementI18n.i18n("Aspect Ratio"), PlacementI18n.i18n("Zone Count"), PlacementI18n.i18n("Auto / Manual"), PlacementI18n.i18n("Source"), PlacementI18n.i18n("Visibility"), PlacementI18n.i18nc("@item:inlistbox group-by option, do not group at all", "None")]
    readonly property var tilingGroupModel: [PlacementI18n.i18n("Capability"), PlacementI18n.i18n("Source"), PlacementI18n.i18n("Visibility"), PlacementI18n.i18nc("@item:inlistbox group-by option, do not group at all", "None")]
    readonly property var templateGroupModel: [PlacementI18n.i18n("Source"), PlacementI18n.i18nc("@item:inlistbox group-by option, do not group at all", "None")]

    readonly property var snappingSortModel: [PlacementI18n.i18n("Name"), PlacementI18n.i18n("Zone Count"), PlacementI18n.i18n("Priority")]
    readonly property var tilingSortModel: [PlacementI18n.i18n("Name"), PlacementI18n.i18n("Zone Count"), PlacementI18n.i18n("Priority")]
    readonly property var templateSortModel: [PlacementI18n.i18n("Name"), PlacementI18n.i18n("Width Count"), PlacementI18n.i18n("Priority")]

    readonly property var _activeGroupModel: root.viewMode === 2 ? root.templateGroupModel : (root.viewMode === 0 ? root.snappingGroupModel : root.tilingGroupModel)
    readonly property var _activeSortModel: root.viewMode === 2 ? root.templateSortModel : (root.viewMode === 0 ? root.snappingSortModel : root.tilingSortModel)

    readonly property var _snappingFilterGroups: [[
            {
                "key": "showBuiltInLayouts",
                "label": PlacementI18n.i18n("Built-in")
            },
            {
                "key": "showUserLayouts",
                "label": PlacementI18n.i18n("User Layouts")
            }
        ], [
            {
                "key": "showAspectAny",
                "label": PlacementI18n.i18n("All Monitors")
            },
            {
                "key": "showAspectStandard",
                "label": PlacementI18n.i18n("Standard (16:9)")
            },
            {
                "key": "showAspectUltrawide",
                "label": PlacementI18n.i18n("Ultrawide (21:9)")
            },
            {
                "key": "showAspectSuperUltrawide",
                "label": PlacementI18n.i18n("Super-Ultrawide (32:9)")
            },
            {
                "key": "showAspectPortrait",
                "label": PlacementI18n.i18n("Portrait (9:16)")
            }
        ], [
            {
                "key": "showAutoLayouts",
                "label": PlacementI18n.i18n("Auto")
            },
            {
                "key": "showManualLayouts",
                "label": PlacementI18n.i18n("Manual")
            }
        ], [
            {
                "key": "showHidden",
                "label": PlacementI18n.i18n("Show Hidden Layouts")
            }
        ]]

    readonly property var _templateFilterGroups: [[
            {
                "key": "showBuiltInTemplates",
                "label": PlacementI18n.i18n("Built-in")
            },
            {
                "key": "showUserTemplates",
                "label": PlacementI18n.i18n("Your Templates")
            }
        ]]

    readonly property var _tilingFilterGroups: [[
            {
                "key": "showBuiltInAlgorithms",
                "label": PlacementI18n.i18n("Built-in")
            },
            {
                "key": "showUserAlgorithms",
                "label": PlacementI18n.i18n("User Scripts")
            }
        ], [
            {
                "key": "showMasterCount",
                "label": PlacementI18n.i18n("Master Count")
            },
            {
                "key": "showSplitRatio",
                "label": PlacementI18n.i18n("Split Ratio")
            },
            {
                "key": "showOverlapping",
                "label": PlacementI18n.i18n("Overlapping Zones")
            },
            {
                "key": "showPersistent",
                "label": PlacementI18n.i18n("Persistent (Memory)")
            },
            {
                "key": "showCustomParams",
                "label": PlacementI18n.i18n("Custom Parameters")
            },
            {
                "key": "showReflowsOnResize",
                "label": PlacementI18n.i18n("Reflows")
            },
            {
                "key": "showScriptState",
                "label": PlacementI18n.i18n("Script State")
            },
            {
                "key": "showSingleWindow",
                "label": PlacementI18n.i18n("Single Window")
            },
            {
                "key": "showReflowsOnFocus",
                "label": PlacementI18n.i18n("Follows Focus")
            }
        ], [
            {
                "key": "showHidden",
                "label": PlacementI18n.i18n("Show Hidden Algorithms")
            }
        ]]

    readonly property var _activeFilterGroups: root.viewMode === 2 ? root._templateFilterGroups : (root.viewMode === 0 ? root._snappingFilterGroups : root._tilingFilterGroups)
    readonly property string _filterMenuTitle: root.viewMode === 2 ? PlacementI18n.i18n("Filter Templates") : (root.viewMode === 0 ? PlacementI18n.i18n("Filter Layouts") : PlacementI18n.i18n("Filter Algorithms"))

    property int _filterRev: 0
    readonly property int activeFilterCount: {
        void root._filterRev;
        return root._excludedKeys(root._activeFilterGroups).length;
    }
    readonly property bool hasActiveFilters: root.filterText.length > 0 || root.activeFilterCount > 0

    property bool _resetting: false
    property bool _hasPriorityOrder: false
    property Item _returnFocusTarget: null

    readonly property var _snappingStateMap: [["groupByIndex", "snappingGroupByIndex"], ["sortByIndex", "snappingSortByIndex"], ["sortAscending", "snappingSortAscending"], ["showHidden", "snappingShowHidden"], ["showAspectAny", "snappingShowAspectAny"], ["showAspectStandard", "snappingShowAspectStandard"], ["showAspectUltrawide", "snappingShowAspectUltrawide"], ["showAspectSuperUltrawide", "snappingShowAspectSuperUltrawide"], ["showAspectPortrait", "snappingShowAspectPortrait"], ["showAutoLayouts", "snappingShowAutoLayouts"], ["showManualLayouts", "snappingShowManualLayouts"], ["showBuiltInLayouts", "snappingShowBuiltInLayouts"], ["showUserLayouts", "snappingShowUserLayouts"]]
    readonly property var _templateStateMap: [["groupByIndex", "templateGroupByIndex"], ["sortByIndex", "templateSortByIndex"], ["sortAscending", "templateSortAscending"], ["showBuiltInTemplates", "templateShowBuiltIn"], ["showUserTemplates", "templateShowUser"]]
    readonly property var _tilingStateMap: [["groupByIndex", "tilingGroupByIndex"], ["sortByIndex", "tilingSortByIndex"], ["sortAscending", "tilingSortAscending"], ["showHidden", "tilingShowHidden"], ["showBuiltInAlgorithms", "tilingShowBuiltInAlgorithms"], ["showUserAlgorithms", "tilingShowUserAlgorithms"], ["showMasterCount", "tilingShowMasterCount"], ["showSplitRatio", "tilingShowSplitRatio"], ["showOverlapping", "tilingShowOverlapping"], ["showPersistent", "tilingShowPersistent"], ["showCustomParams", "tilingShowCustomParams"], ["showReflowsOnResize", "tilingShowReflowsOnResize"], ["showScriptState", "tilingShowScriptState"], ["showSingleWindow", "tilingShowSingleWindow"], ["showReflowsOnFocus", "tilingShowReflowsOnFocus"]]
    readonly property var _defaultValues: ({
            "showHidden": true,
            "showAspectAny": true,
            "showAspectStandard": true,
            "showAspectUltrawide": true,
            "showAspectSuperUltrawide": true,
            "showAspectPortrait": true,
            "showAutoLayouts": true,
            "showManualLayouts": true,
            "showBuiltInLayouts": true,
            "showUserLayouts": true,
            "showBuiltInTemplates": true,
            "showUserTemplates": true,
            "showBuiltInAlgorithms": true,
            "showUserAlgorithms": true,
            "showMasterCount": true,
            "showSplitRatio": true,
            "showOverlapping": true,
            "showPersistent": true,
            "showCustomParams": true,
            "showReflowsOnResize": true,
            "showScriptState": true,
            "showSingleWindow": true,
            "showReflowsOnFocus": true
        })

    signal filterSettingsChanged
    signal searchCleared

    function _refreshHasPriorityOrder(): void {
        root._hasPriorityOrder = root.order ? root.order.hasCustomOrder() : false;
        if (!root._hasPriorityOrder && root.sortByIndex === 2) {
            root.sortByIndex = 0;
            root.saveState();
        }
    }

    function _stateMap(): var {
        if (root.viewMode === 2)
            return root._templateStateMap;
        return root.viewMode === 0 ? root._snappingStateMap : root._tilingStateMap;
    }

    function setSearchText(text: string): void {
        if (root._resetting)
            return;
        searchDebounce.pendingText = text;
        searchDebounce.restart();
    }

    function popupFilterMenu(): void {
        if (filterPopup.opened) {
            filterPopup.close();
            return;
        }
        root._returnFocusTarget = root.Window.activeFocusItem ?? root.filterAnchor ?? null;
        filterPopup.open();
    }

    function _excludedKeys(groups: var): var {
        const ex = [];
        for (let g = 0; g < groups.length; ++g) {
            for (let i = 0; i < groups[g].length; ++i) {
                const key = groups[g][i].key;
                if (!root[key])
                    ex.push(key);
            }
        }
        return ex;
    }

    function _applyFilterToggle(key: string, included: bool): void {
        if (root._resetting)
            return;
        root[key] = included;
        root._filterRev = root._filterRev + 1;
        root.filterSettingsChanged();
    }

    function resetFilters(): void {
        root._resetting = true;
        searchDebounce.stop();
        root.searchCleared();
        root.filterText = "";
        const map = root._stateMap();
        for (let i = 0; i < map.length; ++i) {
            const prop = map[i][0];
            if (prop in root._defaultValues)
                root[prop] = root._defaultValues[prop];
        }
        root._filterRev = root._filterRev + 1;
        root._resetting = false;
        root.filterSettingsChanged();
    }

    function saveState(): void {
        const map = root._stateMap();
        for (let i = 0; i < map.length; ++i)
            persistedState[map[i][1]] = root[map[i][0]];
    }

    function loadState(): void {
        root._resetting = true;
        searchDebounce.stop();
        root.searchCleared();
        root.filterText = "";
        const map = root._stateMap();
        const maxGroup = root._activeGroupModel.length - 1;
        const maxSort = root._activeSortModel.length - 1;
        for (let i = 0; i < map.length; ++i) {
            const prop = map[i][0];
            let val = persistedState[map[i][1]];
            if (prop === "groupByIndex")
                val = Math.max(0, Math.min(val, maxGroup));
            else if (prop === "sortByIndex")
                val = Math.max(0, Math.min(val, maxSort));
            root[prop] = val;
        }
        root._filterRev = root._filterRev + 1;
        root._resetting = false;
        root.filterSettingsChanged();
    }

    implicitWidth: controlsFlow.implicitWidth
    implicitHeight: controlsFlow.implicitHeight

    onFilterSettingsChanged: {
        if (!root._resetting)
            root.saveState();
    }

    Component.onCompleted: {
        root.loadState();
        root._refreshHasPriorityOrder();
    }

    Connections {
        target: root.order

        function onOrderChanged() {
            root._refreshHasPriorityOrder();
            root.filterSettingsChanged();
        }
    }

    Timer {
        id: searchDebounce

        property string pendingText: ""

        interval: 150
        onTriggered: {
            root.filterText = pendingText;
            root.filterSettingsChanged();
        }
    }

    Flow {
        id: controlsFlow

        width: root.width
        spacing: Metrics.space8

        Row {
            spacing: Metrics.space6

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: PlacementI18n.i18n("Group:")
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            Style.ComboBox {
                id: groupCombo

                objectName: "layoutFilterGroupCombo"
                width: 156
                model: root._activeGroupModel
                Accessible.name: PlacementI18n.i18n("Group by")
                onModelChanged: {
                    if (!popup.visible && count > 0)
                        currentIndex = Math.max(0, Math.min(root.groupByIndex, count - 1));
                }
                onActivated: index => {
                    if (index < 0 || index >= root._activeGroupModel.length)
                        return;
                    root.groupByIndex = index;
                    root.filterSettingsChanged();
                }

                Binding {
                    target: groupCombo
                    property: "currentIndex"
                    value: root.groupByIndex
                    when: !groupCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: groupCombo.popup
                    property: "leftMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: groupCombo.popup
                    property: "rightMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        Row {
            spacing: Metrics.space6

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: PlacementI18n.i18n("Sort:")
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            Style.ComboBox {
                id: sortCombo

                objectName: "layoutFilterSortCombo"
                width: 148
                model: root._activeSortModel
                Accessible.name: PlacementI18n.i18n("Sort by")
                delegate: Style.ItemDelegate {
                    id: sortDelegate

                    required property var modelData
                    required property int index
                    readonly property bool available: index !== 2 || root._hasPriorityOrder

                    width: sortCombo.popup.availableWidth
                    text: String(modelData || "")
                    enabled: available
                    highlighted: sortCombo.highlightedIndex === index

                    HoverHandler {
                        id: sortDelegateHover
                    }

                    Style.ToolTip {
                        visible: !sortDelegate.available && sortDelegateHover.hovered
                        text: PlacementI18n.i18n("Set a priority order on the Priority page first")
                        delay: 400
                    }
                }
                onModelChanged: {
                    if (!popup.visible && count > 0)
                        currentIndex = Math.max(0, Math.min(root.sortByIndex, count - 1));
                }
                onActivated: index => {
                    if (index < 0 || index >= root._activeSortModel.length)
                        return;
                    if (index === 2 && !root._hasPriorityOrder) {
                        sortCombo.currentIndex = root.sortByIndex;
                        return;
                    }
                    root.sortByIndex = index;
                    root.filterSettingsChanged();
                }

                Binding {
                    target: sortCombo
                    property: "currentIndex"
                    value: root.sortByIndex
                    when: !sortCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: sortCombo.popup
                    property: "leftMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }

                Binding {
                    target: sortCombo.popup
                    property: "rightMargin"
                    value: Metrics.space8
                    restoreMode: Binding.RestoreNone
                }
            }

            IconButton {
                id: sortDirButton

                objectName: "layoutFilterSortDirButton"
                anchors.verticalCenter: parent.verticalCenter
                iconName: root.sortAscending ? "arrowUp" : "arrowDown"
                text: root.sortAscending ? PlacementI18n.i18n("Sort ascending") : PlacementI18n.i18n("Sort descending")
                onClicked: {
                    root.sortAscending = !root.sortAscending;
                    root.filterSettingsChanged();
                }

                Style.ToolTip {
                    visible: sortDirButton.hovered
                    text: root.sortAscending ? PlacementI18n.i18n("Ascending") : PlacementI18n.i18n("Descending")
                    delay: 500
                }
            }
        }
    }

    // Filter popover anchored to the host toolbar's filter button when supplied.
    T.Popup {
        id: filterPopup

        objectName: "layoutFilterPopup"
        parent: root.filterAnchor ?? root._overlay ?? root
        x: root.filterAnchor ? root.filterAnchor.width - width : Metrics.space8
        y: root.filterAnchor ? root.filterAnchor.height + Metrics.space4 : Metrics.space8
        width: root.Window.window ? Math.max(0, Math.min(260, root.Window.window.width - 2 * Metrics.space8)) : 260
        height: {
            const desired = Math.min(filterMenuColumn.implicitHeight + 2 * Metrics.space12, 420);
            return root.Window.window ? Math.max(0, Math.min(desired, root.Window.window.height - 2 * Metrics.space8)) : desired;
        }
        padding: Metrics.space12
        margins: Metrics.space8
        modal: false
        focus: true
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
        onVisibleChanged: PlacementWindow.holdHistoryInput(root, filterPopup, visible)
        onClosed: {
            const restoreTarget = root._returnFocusTarget;
            root._returnFocusTarget = null;
            if (restoreTarget && restoreTarget.parent && restoreTarget.visible && restoreTarget.enabled)
                restoreTarget.forceActiveFocus();
        }
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, filterPopup, false)

        background: Rectangle {
            radius: Metrics.radiusCard
            color: Theme.surface
            border.width: Metrics.lineWidth
            border.color: Theme.line
        }

        contentItem: Style.ScrollView {
            id: filterScroll

            contentWidth: availableWidth
            clip: true

            Column {
                id: filterMenuColumn

                width: filterScroll.availableWidth
                spacing: Metrics.space6

                Text {
                    width: parent.width
                    text: root._filterMenuTitle
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textCaption
                    font.weight: Metrics.weightStrong
                }

                Repeater {
                    model: root._activeFilterGroups

                    Column {
                        id: groupBlock

                        required property int index
                        required property var modelData

                        width: filterMenuColumn.width
                        spacing: Metrics.space4

                        Rectangle {
                            width: parent.width
                            height: Metrics.lineWidth
                            color: Theme.line
                            visible: groupBlock.index > 0
                        }

                        Repeater {
                            model: groupBlock.modelData

                            Style.CheckBox {
                                id: filterOptionCheck

                                required property var modelData

                                objectName: "layoutFilterOption_" + modelData.key
                                width: parent.width
                                text: modelData.label
                                onToggled: root._applyFilterToggle(modelData.key, checked)

                                Binding {
                                    target: filterOptionCheck
                                    property: "checked"
                                    value: {
                                        void root._filterRev;
                                        return Boolean(root[filterOptionCheck.modelData.key]);
                                    }
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    width: parent.width
                    height: Metrics.lineWidth
                    color: Theme.line
                }

                PushButton {
                    objectName: "resetLayoutFiltersButton"
                    width: parent.width
                    flat: true
                    icon.name: "restart"
                    text: PlacementI18n.i18n("Reset Filters")
                    enabled: root.hasActiveFilters
                    onClicked: {
                        root.resetFilters();
                        filterPopup.close();
                    }
                }
            }
        }
    }

    Settings {
        id: persistedState

        property int snappingGroupByIndex: 0
        property int snappingSortByIndex: 0
        property bool snappingSortAscending: true
        property bool snappingShowHidden: true
        property bool snappingShowAspectAny: true
        property bool snappingShowAspectStandard: true
        property bool snappingShowAspectUltrawide: true
        property bool snappingShowAspectSuperUltrawide: true
        property bool snappingShowAspectPortrait: true
        property bool snappingShowAutoLayouts: true
        property bool snappingShowManualLayouts: true
        property bool snappingShowBuiltInLayouts: true
        property bool snappingShowUserLayouts: true

        property int templateGroupByIndex: 0
        property int templateSortByIndex: 0
        property bool templateSortAscending: true
        property bool templateShowBuiltIn: true
        property bool templateShowUser: true

        property int tilingGroupByIndex: 0
        property int tilingSortByIndex: 0
        property bool tilingSortAscending: true
        property bool tilingShowHidden: true
        property bool tilingShowBuiltInAlgorithms: true
        property bool tilingShowUserAlgorithms: true
        property bool tilingShowMasterCount: true
        property bool tilingShowSplitRatio: true
        property bool tilingShowOverlapping: true
        property bool tilingShowPersistent: true
        property bool tilingShowCustomParams: true
        property bool tilingShowReflowsOnResize: true
        property bool tilingShowScriptState: true
        property bool tilingShowSingleWindow: true
        property bool tilingShowReflowsOnFocus: true

        category: "LayoutsPageFilterBar"
    }
}
