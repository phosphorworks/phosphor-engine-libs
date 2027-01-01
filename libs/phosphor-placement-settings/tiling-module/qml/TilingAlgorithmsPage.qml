// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Tiling > Algorithms: gallery of bundled and user Luau tiling algorithms.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    // Filter / group / sort state
    property string searchQuery: ""
    property string sourceFilter: "all" // "all" | "included" | "mine"
    property string groupBy: "none" // "none" | "capability" | "source" | "visibility"
    property string sortBy: "name" // "name" | "windows"
    property bool sortAscending: true
    property bool showHidden: false
    property string capabilityFilter: "all" // "all" | "splitRatio" | "masterCount" | "customParams" | "overlapping"

    // Dialog and menu state
    property string newAlgorithmTemplate: "blank"
    property string newAlgorithmError: ""
    property var pendingDeleteAlgorithm: null
    property string pendingExportAlgorithmId: ""
    property var contextAlgorithm: null

    readonly property var _allAlgorithms: root.controller ? root.controller.algorithms : []
    readonly property list<string> _screens: root.controller ? root.controller.screens : []
    readonly property bool _hasActiveFilters: root.showHidden || root.capabilityFilter !== "all"
    readonly property Item _overlay: T.Overlay.overlay

    readonly property var _groupOptions: [
        {
            "value": "capability",
            "text": qsTr("Capability")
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
            "value": "windows",
            "text": qsTr("Default windows")
        }
    ]
    readonly property var _templateOptions: {
        const list = [
            {
                "value": "blank",
                "text": qsTr("Blank scaffold")
            }
        ];
        for (let i = 0; i < root._allAlgorithms.length; ++i) {
            const algo = root._allAlgorithms[i];
            if (algo.isScripted && algo.id) {
                list.push({
                    "value": String(algo.id),
                    "text": String(algo.name ?? algo.id)
                });
            }
        }
        return list;
    }

    readonly property var _filteredAlgorithms: {
        const query = root.searchQuery.trim().toLowerCase();
        const list = [];
        for (let i = 0; i < root._allAlgorithms.length; ++i) {
            const item = root._allAlgorithms[i];
            if (root.sourceFilter === "included" && item.isUserScript)
                continue;
            if (root.sourceFilter === "mine" && !item.isUserScript)
                continue;
            if (!root.showHidden && item.hiddenFromSelector)
                continue;
            if (root.capabilityFilter === "splitRatio" && !item.supportsSplitRatio)
                continue;
            if (root.capabilityFilter === "masterCount" && !item.supportsMasterCount)
                continue;
            if (root.capabilityFilter === "customParams" && !item.supportsCustomParams)
                continue;
            if (root.capabilityFilter === "overlapping" && !item.producesOverlappingZones)
                continue;
            if (query.length > 0) {
                const name = String(item.name ?? "").toLowerCase();
                const desc = String(item.description ?? "").toLowerCase();
                const id = String(item.id ?? "").toLowerCase();
                if (name.indexOf(query) < 0 && desc.indexOf(query) < 0 && id.indexOf(query) < 0)
                    continue;
            }
            list.push(item);
        }
        const dir = root.sortAscending ? 1 : -1;
        list.sort(function (a, b) {
            if (root.sortBy === "windows") {
                const diff = (Number(a.defaultMaxWindows ?? 0) - Number(b.defaultMaxWindows ?? 0)) * dir;
                if (diff !== 0)
                    return diff;
            }
            return String(a.name ?? "").localeCompare(String(b.name ?? "")) * dir;
        });
        return list;
    }

    readonly property var _groupedSections: {
        const items = root._filteredAlgorithms;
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
            if (root.groupBy === "capability")
                label = String(item.capabilityGroup ?? qsTr("Other"));
            else if (root.groupBy === "source")
                label = item.isUserScript ? qsTr("Mine") : qsTr("Included");
            else if (root.groupBy === "visibility")
                label = item.hiddenFromSelector ? qsTr("Hidden from picker") : qsTr("Shown in picker");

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
        if (anchor.startsWith("algorithm:")) {
            const targetId = anchor.slice("algorithm:".length);
            let targetHidden = false;
            for (let i = 0; i < root._allAlgorithms.length; ++i) {
                if (root._allAlgorithms[i].id === targetId) {
                    targetHidden = Boolean(root._allAlgorithms[i].hiddenFromSelector);
                    break;
                }
            }
            const needsClear = root.searchQuery.trim().length > 0 || root.sourceFilter !== "all" || root.capabilityFilter !== "all";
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
        root.capabilityFilter = "all";
    }

    function _windowCountLabel(count: int): string {
        return count === 1 ? qsTr("1 window") : qsTr("%n windows", "", count);
    }

    function _screenDisplayLabel(screenId: string): string {
        if (!root.controller)
            return screenId;
        void root.controller.screens;
        return root.controller.screenLabel(screenId);
    }

    function _openCardMenu(algoItem: var, anchorItem: Item, localX: real, localY: real): void {
        root.contextAlgorithm = algoItem;
        const pt = anchorItem.mapToItem(root, localX, localY);
        const entries = [];
        if (root._screens.length > 0) {
            const screenSubmenu = [];
            for (let i = 0; i < root._screens.length; ++i) {
                const screenId = root._screens[i];
                const used = Array.isArray(algoItem.inUseScreens) && algoItem.inUseScreens.indexOf(screenId) >= 0;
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
        if (algoItem.sourcePath && String(algoItem.sourcePath).length > 0) {
            entries.push({
                "id": "openText",
                "label": qsTr("Open in text editor"),
                "icon": "file"
            });
            entries.push({
                "separator": true
            });
        }
        const isDefault = root.controller !== null && root.controller.defaultAlgorithmId === algoItem.id;
        entries.push({
            "id": isDefault ? "clearDefault" : "setDefault",
            "label": qsTr("Default algorithm"),
            "icon": "star",
            "checkable": true,
            "checked": isDefault
        });
        entries.push({
            "id": "toggleHidden",
            "label": algoItem.hiddenFromSelector ? qsTr("Show in picker") : qsTr("Hide from picker"),
            "icon": algoItem.hiddenFromSelector ? "eye" : "eyeOff"
        });
        const hasSource = algoItem.sourcePath && String(algoItem.sourcePath).length > 0;
        if (hasSource || algoItem.canDelete) {
            entries.push({
                "separator": true
            });
        }
        if (hasSource) {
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
        }
        if (algoItem.canDelete) {
            entries.push({
                "id": "delete",
                "label": qsTr("Delete"),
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
                "label": qsTr("Capabilities")
            },
            {
                "id": "filterCap:all",
                "label": qsTr("All algorithms"),
                "checkable": true,
                "checked": root.capabilityFilter === "all"
            },
            {
                "id": "filterCap:splitRatio",
                "label": qsTr("Adjustable split ratio"),
                "checkable": true,
                "checked": root.capabilityFilter === "splitRatio"
            },
            {
                "id": "filterCap:masterCount",
                "label": qsTr("Adjustable main area count"),
                "checkable": true,
                "checked": root.capabilityFilter === "masterCount"
            },
            {
                "id": "filterCap:customParams",
                "label": qsTr("Has custom parameters"),
                "checkable": true,
                "checked": root.capabilityFilter === "customParams"
            },
            {
                "id": "filterCap:overlapping",
                "label": qsTr("Overlapping windows"),
                "checkable": true,
                "checked": root.capabilityFilter === "overlapping"
            },
            {
                "separator": true
            },
            {
                "id": "filterHidden",
                "label": qsTr("Show hidden algorithms"),
                "checkable": true,
                "checked": root.showHidden
            }
        ];
        filterMenu.open(pt.x, pt.y, entries);
    }

    Connections {
        target: root.controller

        function onAlgorithmsChanged() {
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

            // ── Primary toolbar: Search + Source + Import / Reload / New ─
            Item {
                id: toolbarAnchor

                width: parent.width
                implicitHeight: Math.max(toolsRow.implicitHeight, actionsRow.implicitHeight)

                Component.onCompleted: scroller.registerSearchAnchor("manageAlgorithms", toolbarAnchor)
                Component.onDestruction: scroller.unregisterSearchAnchor("manageAlgorithms", toolbarAnchor)

                Flow {
                    id: toolsRow

                    anchors.left: parent.left
                    anchors.right: actionsRow.left
                    anchors.rightMargin: Metrics.gap
                    spacing: Metrics.gap

                    SearchField {
                        id: searchField

                        objectName: "algorithmsSearchField"
                        width: Math.min(toolsRow.width, Math.min(240, Math.max(160, pageColumn.width * 0.28)))
                        placeholderText: qsTr("Search algorithms")
                        onTextChanged: {
                            scroller.holdContentHeight();
                            root.searchQuery = text;
                        }
                    }

                    Item {
                        implicitWidth: algorithmsSourceSegmented.implicitWidth
                        implicitHeight: searchField.implicitHeight

                        Segmented {
                            id: algorithmsSourceSegmented

                            objectName: "algorithmsSourceSegmented"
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
                                target: algorithmsSourceSegmented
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

                    IconButton {
                        objectName: "reloadAlgorithmsButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "restart"
                        text: qsTr("Reload algorithms")
                        onClicked: {
                            if (root.controller) {
                                scroller.holdContentHeight();
                                root.controller.refresh();
                            }
                        }
                    }

                    Style.Button {
                        objectName: "importAlgorithmButton"
                        text: qsTr("Import")
                        flat: true
                        onClicked: importDialog.open()
                    }

                    Style.Button {
                        id: newAlgorithmBtn

                        objectName: "newAlgorithmButton"
                        text: qsTr("New algorithm")
                        highlighted: true
                        onClicked: {
                            newAlgorithmPopup._focusReturn = root.Window.activeFocusItem ?? newAlgorithmBtn;
                            newAlgorithmPopup.open();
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
                        text: root.sortBy === "windows" ? (root.sortAscending ? qsTr("Sort from fewest to most windows") : qsTr("Sort from most to fewest windows")) : (root.sortAscending ? qsTr("Sort from A to Z") : qsTr("Sort from Z to A"))
                        onClicked: {
                            scroller.holdContentHeight();
                            root.sortAscending = !root.sortAscending;
                        }
                    }

                    IconButton {
                        id: filterButton

                        objectName: "filterAlgorithmsButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "filter"
                        text: qsTr("Filter algorithms")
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

            // ── Grouped algorithm grid ───────────────────────────────────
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
                                readonly property bool isDefault: root.controller !== null && root.controller.defaultAlgorithmId === modelData.id
                                readonly property var inUseScreens: modelData.inUseScreens ?? []
                                readonly property bool inUse: inUseScreens.length > 0
                                readonly property bool highlighted: isDefault || inUse
                                readonly property real previewHeight: Math.round((width - 2 * Metrics.space12) * 9 / 16)

                                function _toggleDefault(): void {
                                    if (!root.controller)
                                        return;
                                    if (card.isDefault)
                                        root.controller.clearDefaultAlgorithm();
                                    else
                                        root.controller.setDefaultAlgorithm(card.modelData.id);
                                }

                                objectName: "algorithmCard_" + modelData.id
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
                                Accessible.description: isDefault ? qsTr("Default algorithm") : inUse ? qsTr("In use on %1").arg(inUseScreens.map(s => root._screenDisplayLabel(s)).join(", ")) : String(modelData.description ?? "")

                                Component.onCompleted: {
                                    if (modelData.id)
                                        scroller.registerSearchAnchor("algorithm:" + modelData.id, card);
                                }
                                Component.onDestruction: {
                                    if (modelData.id)
                                        scroller.unregisterSearchAnchor("algorithm:" + modelData.id, card);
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

                                MouseArea {
                                    anchors.fill: parent
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    onClicked: mouse => {
                                        if (mouse.button === Qt.RightButton)
                                            root._openCardMenu(card.modelData, card, mouse.x, mouse.y);
                                        else if (mouse.button === Qt.LeftButton)
                                            card._toggleDefault();
                                    }
                                }

                                Rectangle {
                                    id: previewWell

                                    x: Metrics.space12
                                    y: Metrics.space12
                                    width: parent.width - 2 * Metrics.space12
                                    height: card.previewHeight
                                    radius: Metrics.radiusInner
                                    color: Theme.desktop

                                    LayoutPreview {
                                        readonly property bool _sized: width > 0 && height > 0

                                        objectName: "algorithmCardPreview_" + card.modelData.id
                                        x: Metrics.space4
                                        y: Metrics.space4
                                        width: Math.max(0, parent.width - 2 * Metrics.space4)
                                        height: Math.max(0, parent.height - 2 * Metrics.space4)
                                        windowColor: Theme.field
                                        windows: _sized ? (card.modelData.previewZones ?? []).map(function (z, idx) {
                                            return {
                                                "x": z.x,
                                                "y": z.y,
                                                "w": z.w,
                                                "h": z.h,
                                                "label": z.label ?? "",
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

                                            objectName: "algorithmCardMenuButton_" + card.modelData.id
                                            anchors.verticalCenter: parent.verticalCenter
                                            iconName: "more"
                                            text: qsTr("Actions for %1").arg(card.modelData.name)
                                            onClicked: root._openCardMenu(card.modelData, moreBtn, moreBtn.width, moreBtn.height)
                                        }
                                    }
                                }

                                Row {
                                    id: badgesRow

                                    readonly property bool hasChips: card.isDefault || card.inUse || Boolean(card.modelData.isUserScript) || Boolean(card.modelData.hiddenFromSelector)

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
                                        visible: Boolean(card.modelData.isUserScript)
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
                                        text: root._windowCountLabel(Number(card.modelData.defaultMaxWindows ?? 0))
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
                objectName: "algorithmsEmptyState"
                width: parent.width
                height: 220
                visible: root._filteredAlgorithms.length === 0
                iconName: root.searchQuery.trim().length > 0 ? "search" : "tiling"
                text: root.searchQuery.trim().length > 0 ? qsTr("No algorithm matches \"%1\".").arg(root.searchQuery.trim()) : qsTr("No algorithms match the current filters.")

                Style.Button {
                    visible: root.searchQuery.trim().length > 0 || root.sourceFilter !== "all" || root._hasActiveFilters
                    text: qsTr("Clear filters")
                    onClicked: root._clearFilters()
                }
            }

            // ── Drag-and-drop import area ────────────────────────────────
            DropZone {
                width: parent.width
                text: qsTr("Drop an algorithm file to import")
                onDropped: urls => {
                    if (!root.controller || !urls)
                        return;
                    for (let i = 0; i < urls.length; ++i)
                        root.controller.importAlgorithm(String(urls[i]));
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
                                root.controller.openAlgorithmsFolder();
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
        accessibleName: qsTr("Algorithm actions")
        onTriggered: id => {
            const item = root.contextAlgorithm;
            if (!item || !root.controller)
                return;
            if (id.startsWith("assign:")) {
                root.controller.assignToScreen(item.id, id.slice("assign:".length));
            } else if (id === "openText") {
                root.controller.openInTextEditor(item.id);
            } else if (id === "setDefault") {
                root.controller.setDefaultAlgorithm(item.id);
            } else if (id === "clearDefault") {
                root.controller.clearDefaultAlgorithm();
            } else if (id === "toggleHidden") {
                scroller.holdContentHeight();
                root.controller.setAlgorithmHidden(item.id, !item.hiddenFromSelector);
            } else if (id === "duplicate") {
                scroller.holdContentHeight();
                root.controller.duplicateAlgorithm(item.id);
            } else if (id === "export") {
                root.pendingExportAlgorithmId = item.id;
                exportDialog.open();
            } else if (id === "delete") {
                root.pendingDeleteAlgorithm = item;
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
        accessibleName: qsTr("Algorithm filters")
        onTriggered: id => {
            scroller.holdContentHeight();
            if (id.startsWith("filterCap:"))
                root.capabilityFilter = id.slice("filterCap:".length);
            else if (id === "filterHidden")
                root.showHidden = !root.showHidden;
        }
    }

    // ── New algorithm modal dialog ───────────────────────────────────────
    T.Popup {
        id: newAlgorithmPopup

        property Item _focusReturn: null

        objectName: "newAlgorithmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(newAlgorithmCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : newAlgorithmCard.implicitWidth);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(newAlgorithmCard.implicitHeight, host && host.height > 0 ? Math.max(200, host.height - 2 * Metrics.pageMargin) : newAlgorithmCard.implicitHeight);
        }

        onOpened: {
            newAlgorithmNameField.clear();
            root.newAlgorithmTemplate = "blank";
            root.newAlgorithmError = "";
            if (root.controller)
                root.controller.clearError();
            newAlgorithmNameField.forceActiveFocus();
        }
        onClosed: {
            root.newAlgorithmError = "";
            if (root.controller)
                root.controller.clearError();
            const target = (newAlgorithmPopup._focusReturn && newAlgorithmPopup._focusReturn.visible && newAlgorithmPopup._focusReturn.enabled) ? newAlgorithmPopup._focusReturn : newAlgorithmBtn;
            newAlgorithmPopup._focusReturn = null;
            if (target && target.visible && target.enabled)
                target.forceActiveFocus();
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: newAlgorithmCard

            objectName: "newAlgorithmCard"
            width: newAlgorithmPopup.width
            title: qsTr("New algorithm")
            text: qsTr("Choose a name and starting template for the new Luau tiling algorithm.")
            acceptText: qsTr("Create")
            acceptEnabled: newAlgorithmNameField.text.trim().length > 0
            rejectText: qsTr("Cancel")
            onAccepted: {
                if (!newAlgorithmPopup.opened || !root.controller)
                    return;
                scroller.holdContentHeight();
                const created = root.controller.createAlgorithm(newAlgorithmNameField.text.trim(), root.newAlgorithmTemplate);
                if (created.length > 0) {
                    root.newAlgorithmError = "";
                    newAlgorithmPopup.close();
                } else {
                    root.newAlgorithmError = root.controller.lastError || qsTr("Could not create the algorithm.");
                }
            }
            onRejected: newAlgorithmPopup.close()

            Style.TextField {
                id: newAlgorithmNameField

                objectName: "newAlgorithmNameField"
                width: parent.width
                placeholderText: qsTr("Algorithm name")
                Accessible.name: qsTr("Algorithm name")
                errorText: root.newAlgorithmError
                onTextEdited: root.newAlgorithmError = ""
            }

            Style.ComboBox {
                id: templateCombo

                objectName: "newAlgorithmTemplateCombo"
                width: parent.width
                model: root._templateOptions.map(t => t.text)
                Accessible.name: qsTr("Starting template")
                onActivated: index => {
                    if (index >= 0 && index < root._templateOptions.length)
                        root.newAlgorithmTemplate = root._templateOptions[index].value;
                }

                Binding {
                    target: templateCombo
                    property: "currentIndex"
                    value: Math.max(0, root._templateOptions.findIndex(t => t.value === root.newAlgorithmTemplate))
                    when: !templateCombo.popup.visible
                    restoreMode: Binding.RestoreNone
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
            root.pendingDeleteAlgorithm = null;
            const target = (deleteConfirmPopup._focusReturn && deleteConfirmPopup._focusReturn.visible && deleteConfirmPopup._focusReturn.enabled) ? deleteConfirmPopup._focusReturn : newAlgorithmBtn;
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
            title: qsTr("Delete algorithm?")
            text: root.pendingDeleteAlgorithm ? qsTr("This deletes \"%1\" from disk.").arg(root.pendingDeleteAlgorithm.name) : ""
            acceptText: qsTr("Delete")
            rejectText: qsTr("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!deleteConfirmPopup.opened)
                    return;
                if (root.controller && root.pendingDeleteAlgorithm) {
                    scroller.holdContentHeight();
                    root.controller.deleteAlgorithm(root.pendingDeleteAlgorithm.id);
                }
                deleteConfirmPopup.close();
            }
            onRejected: deleteConfirmPopup.close()
        }
    }

    // ── Import / Export file dialogs ─────────────────────────────────────
    FileDialog {
        id: importDialog

        title: qsTr("Import algorithm")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Luau algorithms (*.luau)")]
        onAccepted: {
            if (root.controller) {
                scroller.holdContentHeight();
                root.controller.importAlgorithm(String(selectedFile));
            }
        }
    }

    FileDialog {
        id: exportDialog

        title: qsTr("Export algorithm")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Luau algorithms (*.luau)")]
        onAccepted: {
            if (root.controller && root.pendingExportAlgorithmId.length > 0)
                root.controller.exportAlgorithm(root.pendingExportAlgorithmId, String(selectedFile));
            root.pendingExportAlgorithmId = "";
        }
        onRejected: root.pendingExportAlgorithmId = ""
    }
}
