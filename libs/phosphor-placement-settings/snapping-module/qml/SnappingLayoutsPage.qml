// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Snapping > Layouts: gallery of built-in and user snapping layouts.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    // Filter / group / sort state
    property string searchQuery: ""
    property string sourceFilter: "all" // "all" | "included" | "mine"
    property string groupBy: "none" // "none" | "aspect" | "zones" | "autoAssign" | "source" | "visibility"
    property string sortBy: "name" // "name" | "zones"
    property bool sortAscending: true
    property bool showHidden: false
    property int aspectFilter: -1 // -1 = all, else AspectRatioClass int
    property int autoAssignFilter: -1 // -1 = all, 1 = automatic, 0 = manual

    // Dialog and menu state
    property string newLayoutTemplate: "columns"
    property string newLayoutError: ""
    property var pendingDeleteLayout: null
    property string pendingExportLayoutId: ""
    property var contextLayout: null

    readonly property var _allLayouts: root.controller ? root.controller.layouts : []
    readonly property list<string> _screens: root.controller ? root.controller.screens : []
    readonly property bool _hasActiveFilters: root.showHidden || root.aspectFilter >= 0 || root.autoAssignFilter >= 0
    readonly property Item _overlay: T.Overlay.overlay

    readonly property var _groupOptions: [
        {
            "value": "aspect",
            "text": qsTr("Screen shape")
        },
        {
            "value": "zones",
            "text": qsTr("Number of zones")
        },
        {
            "value": "autoAssign",
            "text": qsTr("Automatic or manual")
        },
        {
            "value": "source",
            "text": qsTr("Source")
        },
        {
            "value": "visibility",
            "text": qsTr("Visibility")
        },
        {
            "value": "none",
            "text": qsTr("None")
        }
    ]
    readonly property var _sortOptions: [
        {
            "value": "name",
            "text": qsTr("Name")
        },
        {
            "value": "zones",
            "text": qsTr("Number of zones")
        }
    ]
    readonly property var _templateOptions: [
        {
            "value": "columns",
            "text": qsTr("Columns"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 0.333,
                    "h": 1,
                    "label": "1"
                },
                {
                    "x": 0.333,
                    "y": 0,
                    "w": 0.334,
                    "h": 1,
                    "label": "2"
                },
                {
                    "x": 0.667,
                    "y": 0,
                    "w": 0.333,
                    "h": 1,
                    "label": "3"
                }
            ]
        },
        {
            "value": "rows",
            "text": qsTr("Rows"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 1,
                    "h": 0.5,
                    "label": "1"
                },
                {
                    "x": 0,
                    "y": 0.5,
                    "w": 1,
                    "h": 0.5,
                    "label": "2"
                }
            ]
        },
        {
            "value": "grid",
            "text": qsTr("Grid"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 0.5,
                    "h": 0.5,
                    "label": "1"
                },
                {
                    "x": 0.5,
                    "y": 0,
                    "w": 0.5,
                    "h": 0.5,
                    "label": "2"
                },
                {
                    "x": 0,
                    "y": 0.5,
                    "w": 0.5,
                    "h": 0.5,
                    "label": "3"
                },
                {
                    "x": 0.5,
                    "y": 0.5,
                    "w": 0.5,
                    "h": 0.5,
                    "label": "4"
                }
            ]
        },
        {
            "value": "priority",
            "text": qsTr("Priority"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 0.6,
                    "h": 1,
                    "label": "1"
                },
                {
                    "x": 0.6,
                    "y": 0,
                    "w": 0.4,
                    "h": 0.5,
                    "label": "2"
                },
                {
                    "x": 0.6,
                    "y": 0.5,
                    "w": 0.4,
                    "h": 0.5,
                    "label": "3"
                }
            ]
        },
        {
            "value": "focus",
            "text": qsTr("Focus"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 0.2,
                    "h": 1,
                    "label": "1"
                },
                {
                    "x": 0.2,
                    "y": 0,
                    "w": 0.6,
                    "h": 1,
                    "label": "2"
                },
                {
                    "x": 0.8,
                    "y": 0,
                    "w": 0.2,
                    "h": 1,
                    "label": "3"
                }
            ]
        }
    ]

    readonly property var _filteredLayouts: {
        const query = root.searchQuery.trim().toLowerCase();
        const list = [];
        for (let i = 0; i < root._allLayouts.length; ++i) {
            const item = root._allLayouts[i];
            if (root.sourceFilter === "included" && !item.isSystemLayout)
                continue;
            if (root.sourceFilter === "mine" && item.isSystemLayout)
                continue;
            if (!root.showHidden && item.hiddenFromSelector)
                continue;
            if (root.aspectFilter >= 0 && item.aspectRatioClass !== root.aspectFilter)
                continue;
            if (root.autoAssignFilter === 1 && !item.autoAssign)
                continue;
            if (root.autoAssignFilter === 0 && item.autoAssign)
                continue;
            if (query.length > 0) {
                const name = String(item.name ?? "").toLowerCase();
                const desc = String(item.description ?? "").toLowerCase();
                if (name.indexOf(query) < 0 && desc.indexOf(query) < 0)
                    continue;
            }
            list.push(item);
        }
        const dir = root.sortAscending ? 1 : -1;
        list.sort(function (a, b) {
            if (root.sortBy === "zones") {
                const diff = (a.zoneCount - b.zoneCount) * dir;
                if (diff !== 0)
                    return diff;
            }
            return String(a.name ?? "").localeCompare(String(b.name ?? "")) * dir;
        });
        return list;
    }

    readonly property var _groupedSections: {
        const items = root._filteredLayouts;
        if (items.length === 0)
            return [];
        if (root.groupBy === "none") {
            return [
                {
                    "title": "",
                    "items": items
                }
            ];
        }
        const buckets = {};
        const order = [];
        for (let i = 0; i < items.length; ++i) {
            const item = items[i];
            let label = "";
            if (root.groupBy === "aspect")
                label = item.aspectRatioLabel || qsTr("All screens");
            else if (root.groupBy === "zones")
                label = root._zoneCountLabel(item.zoneCount);
            else if (root.groupBy === "autoAssign")
                label = item.autoAssign ? qsTr("Automatic placement") : qsTr("Manual placement");
            else if (root.groupBy === "source")
                label = item.isSystemLayout ? qsTr("Included") : qsTr("Mine");
            else if (root.groupBy === "visibility")
                label = item.hiddenFromSelector ? qsTr("Hidden from drag selector") : qsTr("Shown in drag selector");

            if (!buckets[label]) {
                buckets[label] = [];
                order.push(label);
            }
            buckets[label].push(item);
        }
        return order.map(function (title) {
            return {
                "title": title,
                "items": buckets[title]
            };
        });
    }

    function revealAnchor(anchor: string): void {
        if (anchor.startsWith("layout:")) {
            const targetId = anchor.slice("layout:".length);
            let targetHidden = false;
            for (let i = 0; i < root._allLayouts.length; ++i) {
                if (root._allLayouts[i].id === targetId) {
                    targetHidden = Boolean(root._allLayouts[i].hiddenFromSelector);
                    break;
                }
            }
            const needsClear = root.searchQuery.trim().length > 0 || root.sourceFilter !== "all" || root.aspectFilter >= 0 || root.autoAssignFilter >= 0;
            if (needsClear)
                root._clearFilters();
            if (targetHidden && !root.showHidden) {
                scroller.holdContentHeight();
                root.showHidden = true;
            }
        }
        scroller.revealAnchor(anchor);
    }

    function _clearFilters(): void {
        scroller.holdContentHeight();
        searchField.clear();
        root.searchQuery = "";
        root.sourceFilter = "all";
        root.showHidden = false;
        root.aspectFilter = -1;
        root.autoAssignFilter = -1;
    }

    function _zoneCountLabel(count: int): string {
        return count === 1 ? qsTr("1 zone") : qsTr("%1 zones").arg(count);
    }

    function _screenDisplayLabel(screenId: string): string {
        return root.controller ? root.controller.screenLabel(screenId) : screenId;
    }

    function _templatePreviewZones(kind: string): var {
        for (let i = 0; i < root._templateOptions.length; ++i) {
            if (root._templateOptions[i].value === kind)
                return root._templateOptions[i].zones;
        }
        return root._templateOptions[0].zones;
    }

    function _openCardMenu(layoutItem: var, anchorItem: Item, localX: real, localY: real): void {
        root.contextLayout = layoutItem;
        const pt = anchorItem.mapToItem(root, localX, localY);
        const entries = [];
        if (root.controller && root.controller.editorAvailable) {
            entries.push({
                "id": "edit",
                "label": qsTr("Edit layout"),
                "icon": "edit"
            });
            for (let s = 0; s < root._screens.length; ++s) {
                const screenId = root._screens[s];
                entries.push({
                    "id": "editScreen:" + screenId,
                    "label": qsTr("Edit on %1").arg(root._screenDisplayLabel(screenId))
                });
            }
            entries.push({
                "separator": true
            });
        }
        if (root._screens.length > 0) {
            const screenSubmenu = [];
            for (let i = 0; i < root._screens.length; ++i) {
                const screenId = root._screens[i];
                const used = Array.isArray(layoutItem.inUseScreens) && layoutItem.inUseScreens.indexOf(screenId) >= 0;
                screenSubmenu.push({
                    "id": "assign:" + screenId,
                    "label": root._screenDisplayLabel(screenId),
                    "checkable": true,
                    "checked": used
                });
            }
            entries.push({
                "id": "assignMenu",
                "label": qsTr("Use on screen"),
                "icon": "screen",
                "submenu": screenSubmenu
            });
            entries.push({
                "separator": true
            });
        }
        if (layoutItem.sourcePath && String(layoutItem.sourcePath).length > 0) {
            entries.push({
                "id": "openText",
                "label": qsTr("Open in text editor"),
                "icon": "file"
            });
            entries.push({
                "separator": true
            });
        }
        const isDefault = root.controller !== null && root.controller.defaultLayoutId === layoutItem.id;
        entries.push({
            "id": isDefault ? "clearDefault" : "setDefault",
            "label": qsTr("Default layout"),
            "icon": "star",
            "checkable": true,
            "checked": isDefault
        });
        entries.push({
            "id": "toggleHidden",
            "label": layoutItem.hiddenFromSelector ? qsTr("Show in drag selector") : qsTr("Hide from drag selector"),
            "icon": layoutItem.hiddenFromSelector ? "eye" : "eyeOff"
        });
        entries.push({
            "id": "toggleAutoAssign",
            "label": qsTr("Open new windows in empty zones"),
            "checkable": true,
            "checked": Boolean(layoutItem.autoAssign)
        });
        entries.push({
            "id": "aspectMenu",
            "label": qsTr("Screen shape"),
            "submenu": [
                {
                    "id": "aspect:0",
                    "label": qsTr("All screens"),
                    "checkable": true,
                    "checked": layoutItem.aspectRatioClass === 0
                },
                {
                    "id": "aspect:1",
                    "label": qsTr("Standard (16:9)"),
                    "checkable": true,
                    "checked": layoutItem.aspectRatioClass === 1
                },
                {
                    "id": "aspect:2",
                    "label": qsTr("Ultrawide (21:9)"),
                    "checkable": true,
                    "checked": layoutItem.aspectRatioClass === 2
                },
                {
                    "id": "aspect:3",
                    "label": qsTr("Super ultrawide (32:9)"),
                    "checkable": true,
                    "checked": layoutItem.aspectRatioClass === 3
                },
                {
                    "id": "aspect:4",
                    "label": qsTr("Portrait (9:16)"),
                    "checkable": true,
                    "checked": layoutItem.aspectRatioClass === 4
                }
            ]
        });
        entries.push({
            "separator": true
        });
        entries.push({
            "id": "duplicate",
            "label": qsTr("Duplicate"),
            "icon": "copy"
        });
        entries.push({
            "id": "export",
            "label": qsTr("Export"),
            "icon": "download"
        });
        if (layoutItem.canDelete) {
            entries.push({
                "id": "delete",
                "label": layoutItem.hasUserOverride ? qsTr("Restore original") : qsTr("Delete"),
                "icon": "trash",
                "danger": true
            });
        }
        cardMenu.open(pt.x, pt.y, entries);
    }

    function _openFilterMenu(anchorItem: Item): void {
        const pt = anchorItem.mapToItem(root, 0, anchorItem.height + Metrics.space6);
        const entries = [
            {
                "section": true,
                "label": qsTr("Screen shape")
            },
            {
                "id": "filterAspect:-1",
                "label": qsTr("All shapes"),
                "checkable": true,
                "checked": root.aspectFilter === -1
            },
            {
                "id": "filterAspect:0",
                "label": qsTr("All screens"),
                "checkable": true,
                "checked": root.aspectFilter === 0
            },
            {
                "id": "filterAspect:1",
                "label": qsTr("Standard (16:9)"),
                "checkable": true,
                "checked": root.aspectFilter === 1
            },
            {
                "id": "filterAspect:2",
                "label": qsTr("Ultrawide (21:9)"),
                "checkable": true,
                "checked": root.aspectFilter === 2
            },
            {
                "id": "filterAspect:3",
                "label": qsTr("Super ultrawide (32:9)"),
                "checkable": true,
                "checked": root.aspectFilter === 3
            },
            {
                "id": "filterAspect:4",
                "label": qsTr("Portrait (9:16)"),
                "checkable": true,
                "checked": root.aspectFilter === 4
            },
            {
                "separator": true
            },
            {
                "section": true,
                "label": qsTr("Window placement")
            },
            {
                "id": "filterAuto:-1",
                "label": qsTr("Automatic and manual"),
                "checkable": true,
                "checked": root.autoAssignFilter === -1
            },
            {
                "id": "filterAuto:1",
                "label": qsTr("Automatic"),
                "checkable": true,
                "checked": root.autoAssignFilter === 1
            },
            {
                "id": "filterAuto:0",
                "label": qsTr("Manual"),
                "checkable": true,
                "checked": root.autoAssignFilter === 0
            },
            {
                "separator": true
            },
            {
                "id": "filterHidden",
                "label": qsTr("Show hidden layouts"),
                "checkable": true,
                "checked": root.showHidden
            }
        ];
        filterMenu.open(pt.x, pt.y, entries);
    }

    Connections {
        target: root.controller

        function onLayoutsChanged() {
            scroller.holdContentHeight();
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        maxContentWidth: 920
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.space16

            // ── Primary toolbar: Search + Source filter + Import / New ───
            Item {
                id: toolbarAnchor

                width: parent.width
                implicitHeight: Math.max(toolsRow.implicitHeight, actionsRow.implicitHeight)

                Component.onCompleted: scroller.registerSearchAnchor("manageLayouts", toolbarAnchor)
                Component.onDestruction: scroller.unregisterSearchAnchor("manageLayouts", toolbarAnchor)

                Flow {
                    id: toolsRow

                    anchors.left: parent.left
                    anchors.right: actionsRow.left
                    anchors.rightMargin: Metrics.gap
                    spacing: Metrics.gap

                    SearchField {
                        id: searchField

                        objectName: "layoutsSearchField"
                        width: Math.min(toolsRow.width, Math.min(240, Math.max(160, pageColumn.width * 0.3)))
                        placeholderText: qsTr("Search layouts")
                        onTextChanged: {
                            scroller.holdContentHeight();
                            root.searchQuery = text;
                        }
                    }

                    Item {
                        implicitWidth: layoutsSourceSegmented.implicitWidth
                        implicitHeight: searchField.implicitHeight

                        Segmented {
                            id: layoutsSourceSegmented

                            objectName: "layoutsSourceSegmented"
                            anchors.verticalCenter: parent.verticalCenter
                            label: qsTr("Show")
                            options: [
                                {
                                    "value": "all",
                                    "text": qsTr("All")
                                },
                                {
                                    "value": "included",
                                    "text": qsTr("Included")
                                },
                                {
                                    "value": "mine",
                                    "text": qsTr("Mine")
                                }
                            ]
                            onPicked: value => {
                                scroller.holdContentHeight();
                                root.sourceFilter = value;
                            }

                            Binding {
                                target: layoutsSourceSegmented
                                property: "value"
                                value: root.sourceFilter
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }

                Row {
                    id: actionsRow

                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Metrics.gap

                    Style.Button {
                        objectName: "importLayoutButton"
                        text: qsTr("Import")
                        flat: true
                        onClicked: importDialog.open()
                    }

                    Style.Button {
                        id: newLayoutBtn

                        objectName: "newLayoutButton"
                        text: qsTr("New layout")
                        highlighted: true
                        onClicked: {
                            newLayoutPopup._focusReturn = root.Window.activeFocusItem ?? newLayoutBtn;
                            newLayoutPopup.open();
                        }
                    }
                }
            }

            // ── Arrange bar: Group + Sort + Direction + Filter ───────────
            Flow {
                id: arrangeBar

                width: parent.width
                spacing: Metrics.gap

                Row {
                    spacing: Metrics.gap

                    Style.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: qsTr("Group")
                        color: Theme.muted
                    }

                    Style.ComboBox {
                        id: groupCombo

                        objectName: "groupByCombo"
                        implicitWidth: 168
                        model: root._groupOptions.map(o => o.text)
                        Accessible.name: qsTr("Group by")
                        onActivated: index => {
                            if (index >= 0 && index < root._groupOptions.length) {
                                scroller.holdContentHeight();
                                root.groupBy = root._groupOptions[index].value;
                            }
                        }

                        Binding {
                            target: groupCombo
                            property: "currentIndex"
                            value: Math.max(0, root._groupOptions.findIndex(o => o.value === root.groupBy))
                            when: !groupCombo.popup.visible
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                Row {
                    spacing: Metrics.gap

                    Style.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        leftPadding: Metrics.space8
                        text: qsTr("Sort")
                        color: Theme.muted
                    }

                    Style.ComboBox {
                        id: sortCombo

                        objectName: "sortByCombo"
                        implicitWidth: 156
                        model: root._sortOptions.map(o => o.text)
                        Accessible.name: qsTr("Sort by")
                        onActivated: index => {
                            if (index >= 0 && index < root._sortOptions.length) {
                                scroller.holdContentHeight();
                                root.sortBy = root._sortOptions[index].value;
                            }
                        }

                        Binding {
                            target: sortCombo
                            property: "currentIndex"
                            value: Math.max(0, root._sortOptions.findIndex(o => o.value === root.sortBy))
                            when: !sortCombo.popup.visible
                            restoreMode: Binding.RestoreNone
                        }
                    }

                    IconButton {
                        objectName: "sortDirectionButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: root.sortAscending ? "arrowUp" : "arrowDown"
                        text: root.sortBy === "zones" ? (root.sortAscending ? qsTr("Sort from fewest to most zones") : qsTr("Sort from most to fewest zones")) : (root.sortAscending ? qsTr("Sort from A to Z") : qsTr("Sort from Z to A"))
                        onClicked: {
                            scroller.holdContentHeight();
                            root.sortAscending = !root.sortAscending;
                        }
                    }

                    IconButton {
                        id: filterButton

                        objectName: "filterLayoutsButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "filter"
                        text: qsTr("Filter layouts")
                        color: root._hasActiveFilters ? Theme.accent : Theme.muted
                        onClicked: root._openFilterMenu(filterButton)
                    }
                }
            }

            // ── Passive error message when an operation fails ────────────
            InlineMessage {
                width: parent.width
                visible: root.controller && root.controller.lastError.length > 0
                kind: "error"
                text: root.controller ? root.controller.lastError : ""
                dismissable: true
                onDismissed: {
                    if (root.controller)
                        root.controller.clearError();
                }
            }

            // ── Grouped layout grid ──────────────────────────────────────
            Repeater {
                model: root._groupedSections

                Column {
                    id: groupBlock

                    required property var modelData
                    readonly property int columns: pageColumn.width >= 620 ? 3 : pageColumn.width >= 380 ? 2 : 1
                    readonly property real cardWidth: Math.floor((width - (columns - 1) * Metrics.gapLoose) / columns)

                    width: pageColumn.width
                    spacing: Metrics.space10

                    Text {
                        visible: groupBlock.modelData.title !== ""
                        text: groupBlock.modelData.title
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightStrong

                        Accessible.role: Accessible.Heading
                        Accessible.name: text
                    }

                    Grid {
                        width: parent.width
                        columns: groupBlock.columns
                        spacing: Metrics.gapLoose

                        Repeater {
                            model: groupBlock.modelData.items

                            Rectangle {
                                id: card

                                required property var modelData
                                readonly property bool isDefault: root.controller !== null && root.controller.defaultLayoutId === modelData.id
                                readonly property var inUseScreens: modelData.inUseScreens ?? []
                                readonly property bool inUse: inUseScreens.length > 0
                                readonly property bool highlighted: isDefault || inUse
                                readonly property real previewHeight: Math.max(0, Math.round((width - 2 * Metrics.space12) * 9 / 16))

                                function _toggleDefault(): void {
                                    if (!root.controller)
                                        return;
                                    if (card.isDefault)
                                        root.controller.clearDefaultLayout();
                                    else
                                        root.controller.setDefaultLayout(card.modelData.id);
                                }

                                objectName: "layoutCard_" + modelData.id
                                width: groupBlock.cardWidth
                                height: Metrics.space12 + previewHeight + Metrics.space8 + titleRow.height + Metrics.space6 + badgesRow.height + Metrics.space12
                                radius: Metrics.radiusCard
                                color: Theme.card
                                border.width: highlighted ? Metrics.markEdge : Metrics.lineWidth
                                border.color: highlighted ? Theme.accent : Theme.line
                                opacity: modelData.hiddenFromSelector ? 0.65 : 1.0
                                activeFocusOnTab: true

                                Accessible.role: Accessible.Button
                                Accessible.name: modelData.name
                                Accessible.description: isDefault ? qsTr("Default layout") : inUse ? qsTr("In use on %1").arg(inUseScreens.map(s => root._screenDisplayLabel(s)).join(", ")) : ""

                                Component.onCompleted: {
                                    if (modelData.id)
                                        scroller.registerSearchAnchor("layout:" + modelData.id, card);
                                }
                                Component.onDestruction: {
                                    if (modelData.id)
                                        scroller.unregisterSearchAnchor("layout:" + modelData.id, card);
                                }

                                Keys.onPressed: event => {
                                    if (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                        if (!event.isAutoRepeat)
                                            card._toggleDefault();
                                        event.accepted = true;
                                    } else if (event.key === Qt.Key_Menu) {
                                        root._openCardMenu(card.modelData, card, card.width / 2, card.height / 2);
                                        event.accepted = true;
                                    }
                                }

                                Rectangle {
                                    anchors.fill: parent
                                    radius: parent.radius
                                    color: cardHover.hovered ? Theme.hover : "transparent"

                                    Behavior on color {
                                        Tint {}
                                    }
                                }

                                FocusRing {
                                    target: card
                                    around: card.radius
                                    visible: card.activeFocus
                                }

                                HoverHandler {
                                    id: cardHover
                                }

                                Timer {
                                    id: clickToggleTimer

                                    interval: Qt.styleHints.mouseDoubleClickInterval
                                    repeat: false
                                    onTriggered: card._toggleDefault()
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onClicked: mouse => {
                                        if (mouse.button === Qt.RightButton) {
                                            clickToggleTimer.stop();
                                            root._openCardMenu(card.modelData, card, mouse.x, mouse.y);
                                        } else if (mouse.button === Qt.LeftButton && root.controller) {
                                            if (root.controller.editorAvailable)
                                                clickToggleTimer.restart();
                                            else
                                                card._toggleDefault();
                                        }
                                    }
                                    onDoubleClicked: mouse => {
                                        if (mouse.button !== Qt.LeftButton)
                                            return;
                                        clickToggleTimer.stop();
                                        if (root.controller && root.controller.editorAvailable)
                                            root.controller.openLayoutEditor(card.modelData.id);
                                    }
                                }

                                Rectangle {
                                    id: previewWell

                                    x: Metrics.space12
                                    y: Metrics.space12
                                    width: Math.max(0, parent.width - 2 * Metrics.space12)
                                    height: card.previewHeight
                                    radius: Metrics.radiusInner
                                    color: Theme.desktop

                                    LayoutPreview {
                                        id: cardPreview

                                        readonly property bool _sized: width > 0 && height > 0

                                        objectName: "layoutCardPreview"
                                        x: Metrics.space4
                                        y: Metrics.space4
                                        width: Math.max(0, previewWell.width - 2 * Metrics.space4)
                                        height: Math.max(0, previewWell.height - 2 * Metrics.space4)
                                        windowColor: Theme.field
                                        windows: _sized ? (card.modelData.previewZones ?? []).map(function (z, idx) {
                                            return {
                                                "x": z.x,
                                                "y": z.y,
                                                "w": z.w,
                                                "h": z.h,
                                                "label": z.label,
                                                "focused": card.highlighted && idx === 0
                                            };
                                        }) : []
                                    }
                                }

                                Item {
                                    id: titleRow

                                    x: Metrics.space12
                                    y: previewWell.y + previewWell.height + Metrics.space8
                                    width: parent.width - 2 * Metrics.space12
                                    height: Math.max(Metrics.lineRow, trailingIcons.implicitHeight)

                                    Text {
                                        anchors.left: parent.left
                                        anchors.right: trailingIcons.left
                                        anchors.rightMargin: Metrics.space6
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: card.modelData.name
                                        textFormat: Text.PlainText
                                        elide: Text.ElideRight
                                        color: Theme.text
                                        font.family: Metrics.fontUi
                                        font.pixelSize: Metrics.textRow
                                        font.weight: card.highlighted ? Metrics.weightStrong : Metrics.weightBody
                                    }

                                    Row {
                                        id: trailingIcons

                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: Metrics.space4

                                        Icon {
                                            anchors.verticalCenter: parent.verticalCenter
                                            visible: card.highlighted
                                            name: "check"
                                            size: Metrics.iconSmall
                                            color: Theme.accent
                                        }

                                        IconButton {
                                            id: moreBtn

                                            objectName: "layoutCardMenuButton_" + card.modelData.id
                                            anchors.verticalCenter: parent.verticalCenter
                                            iconName: "more"
                                            text: qsTr("Actions for %1").arg(card.modelData.name)
                                            onClicked: root._openCardMenu(card.modelData, moreBtn, moreBtn.width, moreBtn.height)
                                        }
                                    }
                                }

                                Row {
                                    id: badgesRow

                                    readonly property bool hasChips: card.isDefault || card.inUse || !card.modelData.isSystemLayout || Boolean(card.modelData.hiddenFromSelector)

                                    x: Metrics.space12
                                    y: titleRow.y + titleRow.height + Metrics.space6
                                    width: parent.width - 2 * Metrics.space12
                                    height: Math.max(22, Metrics.lineCaption)
                                    spacing: Metrics.space4
                                    clip: true

                                    Chip {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: card.isDefault
                                        text: qsTr("Default")
                                    }

                                    Chip {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: card.inUse
                                        text: card.inUseScreens.map(s => root._screenDisplayLabel(s)).join(", ")
                                    }

                                    Chip {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: !card.modelData.isSystemLayout
                                        text: qsTr("Mine")
                                    }

                                    Chip {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: Boolean(card.modelData.hiddenFromSelector)
                                        text: qsTr("Hidden")
                                    }

                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: !badgesRow.hasChips
                                        text: root._zoneCountLabel(card.modelData.zoneCount)
                                        textFormat: Text.PlainText
                                        color: Theme.muted
                                        font.family: Metrics.fontUi
                                        font.pixelSize: Metrics.textCaption
                                        font.weight: Metrics.weightBody
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ── Empty state ──────────────────────────────────────────────
            EmptyState {
                objectName: "layoutsEmptyState"
                width: parent.width
                height: 220
                visible: root._filteredLayouts.length === 0
                iconName: root.searchQuery.trim().length > 0 ? "search" : "zones"
                text: root.searchQuery.trim().length > 0 ? qsTr("No layout matches \"%1\".").arg(root.searchQuery.trim()) : qsTr("No layouts match the current filters.")

                Style.Button {
                    visible: root.searchQuery.trim().length > 0 || root.sourceFilter !== "all" || root._hasActiveFilters
                    text: qsTr("Clear filters")
                    onClicked: root._clearFilters()
                }
            }

            // ── Drag-and-drop import area ────────────────────────────────
            DropZone {
                width: parent.width
                text: qsTr("Drop a layout file to import")
                onDropped: urls => {
                    if (!root.controller || !urls)
                        return;
                    for (let i = 0; i < urls.length; ++i)
                        root.controller.importLayout(String(urls[i]));
                }

                Row {
                    spacing: Metrics.gap

                    Style.Button {
                        text: qsTr("Import")
                        onClicked: importDialog.open()
                    }

                    Style.Button {
                        text: qsTr("Open folder")
                        flat: true
                        onClicked: {
                            if (root.controller)
                                root.controller.openLayoutsFolder();
                        }
                    }
                }
            }
        }
    }

    // ── Card action menu ─────────────────────────────────────────────────
    ContextMenu {
        id: cardMenu

        anchors.fill: parent
        z: 50
        accessibleName: qsTr("Layout actions")
        onTriggered: id => {
            const item = root.contextLayout;
            if (!item || !root.controller)
                return;
            if (id === "edit") {
                root.controller.openLayoutEditor(item.id);
            } else if (id.startsWith("editScreen:")) {
                root.controller.openLayoutEditor(item.id, id.slice("editScreen:".length));
            } else if (id.startsWith("assign:")) {
                root.controller.assignToScreen(item.id, id.slice("assign:".length));
            } else if (id === "openText") {
                root.controller.openInTextEditor(item.id);
            } else if (id === "setDefault") {
                root.controller.setDefaultLayout(item.id);
            } else if (id === "clearDefault") {
                root.controller.clearDefaultLayout();
            } else if (id === "toggleHidden") {
                scroller.holdContentHeight();
                root.controller.setLayoutHidden(item.id, !item.hiddenFromSelector);
            } else if (id === "toggleAutoAssign") {
                scroller.holdContentHeight();
                root.controller.setLayoutAutoAssign(item.id, !item.autoAssign);
            } else if (id.startsWith("aspect:")) {
                scroller.holdContentHeight();
                root.controller.setLayoutAspectRatioClass(item.id, Number(id.slice("aspect:".length)));
            } else if (id === "duplicate") {
                scroller.holdContentHeight();
                root.controller.duplicateLayout(item.id);
            } else if (id === "export") {
                root.pendingExportLayoutId = item.id;
                exportDialog.open();
            } else if (id === "delete") {
                root.pendingDeleteLayout = item;
                deleteConfirmPopup._focusReturn = root.Window.activeFocusItem;
                deleteConfirmPopup.open();
            }
        }
    }

    // ── Filter menu ──────────────────────────────────────────────────────
    ContextMenu {
        id: filterMenu

        anchors.fill: parent
        z: 50
        accessibleName: qsTr("Layout filters")
        onTriggered: id => {
            scroller.holdContentHeight();
            if (id.startsWith("filterAspect:"))
                root.aspectFilter = Number(id.slice("filterAspect:".length));
            else if (id.startsWith("filterAuto:"))
                root.autoAssignFilter = Number(id.slice("filterAuto:".length));
            else if (id === "filterHidden")
                root.showHidden = !root.showHidden;
        }
    }

    // ── New layout modal dialog ──────────────────────────────────────────
    T.Popup {
        id: newLayoutPopup

        property Item _focusReturn: null

        objectName: "newLayoutPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(newLayoutCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : newLayoutCard.implicitWidth);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(newLayoutCard.implicitHeight, host && host.height > 0 ? Math.max(200, host.height - 2 * Metrics.pageMargin) : newLayoutCard.implicitHeight);
        }

        onOpened: {
            newLayoutNameField.clear();
            root.newLayoutTemplate = "columns";
            root.newLayoutError = "";
            if (root.controller)
                root.controller.clearError();
            newLayoutNameField.forceActiveFocus();
        }
        onClosed: {
            root.newLayoutError = "";
            if (root.controller)
                root.controller.clearError();
            const target = (newLayoutPopup._focusReturn && newLayoutPopup._focusReturn.visible && newLayoutPopup._focusReturn.enabled) ? newLayoutPopup._focusReturn : newLayoutBtn;
            newLayoutPopup._focusReturn = null;
            if (target && target.visible && target.enabled)
                target.forceActiveFocus();
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: newLayoutCard

            objectName: "newLayoutCard"
            width: newLayoutPopup.width
            title: qsTr("New layout")
            text: qsTr("Choose a name and starting template for the new snapping layout.")
            acceptText: qsTr("Create")
            acceptEnabled: newLayoutNameField.text.trim().length > 0
            rejectText: qsTr("Cancel")
            onAccepted: {
                if (!newLayoutPopup.opened || !root.controller)
                    return;
                scroller.holdContentHeight();
                const created = root.controller.createLayout(newLayoutNameField.text.trim(), root.newLayoutTemplate);
                if (created.length > 0) {
                    root.newLayoutError = "";
                    newLayoutPopup.close();
                } else {
                    root.newLayoutError = root.controller.lastError || qsTr("Could not create the layout.");
                }
            }
            onRejected: newLayoutPopup.close()

            Style.TextField {
                id: newLayoutNameField

                objectName: "newLayoutNameField"
                width: parent.width
                placeholderText: qsTr("Layout name")
                Accessible.name: qsTr("Layout name")
                errorText: root.newLayoutError
                onTextEdited: root.newLayoutError = ""
            }

            Style.ComboBox {
                id: templateCombo

                objectName: "newLayoutTemplateCombo"
                width: parent.width
                model: root._templateOptions.map(t => t.text)
                Accessible.name: qsTr("Starting template")
                onActivated: index => {
                    if (index >= 0 && index < root._templateOptions.length)
                        root.newLayoutTemplate = root._templateOptions[index].value;
                }

                Binding {
                    target: templateCombo
                    property: "currentIndex"
                    value: Math.max(0, root._templateOptions.findIndex(t => t.value === root.newLayoutTemplate))
                    when: !templateCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }
            }

            Rectangle {
                id: templatePreviewWell

                width: parent.width
                height: 120
                radius: Metrics.radiusInner
                color: Theme.desktop

                LayoutPreview {
                    readonly property bool _sized: width > 0 && height > 0

                    x: Metrics.space6
                    y: Metrics.space6
                    width: Math.max(0, templatePreviewWell.width - 2 * Metrics.space6)
                    height: Math.max(0, templatePreviewWell.height - 2 * Metrics.space6)
                    windowColor: Theme.field
                    windows: _sized ? root._templatePreviewZones(root.newLayoutTemplate) : []
                }
            }
        }
    }

    // ── Delete confirmation modal dialog ─────────────────────────────────
    T.Popup {
        id: deleteConfirmPopup

        property Item _focusReturn: null

        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(deleteConfirmCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : deleteConfirmCard.implicitWidth);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(deleteConfirmCard.implicitHeight, host && host.height > 0 ? Math.max(200, host.height - 2 * Metrics.pageMargin) : deleteConfirmCard.implicitHeight);
        }

        onOpened: deleteConfirmCard.forceActiveFocus()
        onClosed: {
            root.pendingDeleteLayout = null;
            const target = (deleteConfirmPopup._focusReturn && deleteConfirmPopup._focusReturn.visible && deleteConfirmPopup._focusReturn.enabled) ? deleteConfirmPopup._focusReturn : newLayoutBtn;
            deleteConfirmPopup._focusReturn = null;
            if (target && target.visible && target.enabled)
                target.forceActiveFocus();
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: deleteConfirmCard

            width: deleteConfirmPopup.width
            title: root.pendingDeleteLayout && root.pendingDeleteLayout.hasUserOverride ? qsTr("Restore original layout?") : qsTr("Delete layout?")
            text: root.pendingDeleteLayout ? (root.pendingDeleteLayout.hasUserOverride ? qsTr("This removes your edits to \"%1\" and restores the included layout.").arg(root.pendingDeleteLayout.name) : qsTr("This deletes \"%1\" from disk.").arg(root.pendingDeleteLayout.name)) : ""
            acceptText: root.pendingDeleteLayout && root.pendingDeleteLayout.hasUserOverride ? qsTr("Restore") : qsTr("Delete")
            rejectText: qsTr("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!deleteConfirmPopup.opened)
                    return;
                if (root.controller && root.pendingDeleteLayout) {
                    scroller.holdContentHeight();
                    root.controller.deleteLayout(root.pendingDeleteLayout.id);
                }
                deleteConfirmPopup.close();
            }
            onRejected: deleteConfirmPopup.close()
        }
    }

    // ── Import / Export file dialogs ─────────────────────────────────────
    FileDialog {
        id: importDialog

        title: qsTr("Import layout")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Layout files (*.json)")]
        onAccepted: {
            if (root.controller) {
                scroller.holdContentHeight();
                root.controller.importLayout(String(selectedFile));
            }
        }
    }

    FileDialog {
        id: exportDialog

        title: qsTr("Export layout")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Layout files (*.json)")]
        onAccepted: {
            if (root.controller && root.pendingExportLayoutId.length > 0)
                root.controller.exportLayout(root.pendingExportLayoutId, String(selectedFile));
            root.pendingExportLayoutId = "";
        }
        onRejected: root.pendingExportLayoutId = ""
    }
}
