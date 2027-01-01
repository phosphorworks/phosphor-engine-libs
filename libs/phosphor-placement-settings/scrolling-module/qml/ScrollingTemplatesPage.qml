// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style

// Scrolling > Templates: gallery of built-in and user scrolling templates.
// Built directly on Phosphor.Design, Phosphor.Settings, and Phosphor.Style.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    // Filter / group / sort state
    property string searchQuery: ""
    property string sourceFilter: "all" // "all" | "included" | "mine"
    property string groupBy: "none" // "none" | "source"
    property string sortBy: "name" // "name" | "widths"
    property bool sortAscending: true

    // Dialog and menu state
    property string newTemplateStarter: "thirds"
    property string newTemplateError: ""
    property var pendingRenameTemplate: null
    property string renameTemplateError: ""
    property var pendingDeleteTemplate: null
    property string pendingExportTemplateId: ""
    property var contextTemplate: null

    readonly property var _allTemplates: root.controller ? root.controller.templates : []
    readonly property list<string> _screens: root.controller ? root.controller.screens : []
    readonly property string _previewAxis: root.controller ? root.controller.previewAxis : "horizontal"
    readonly property Item _overlay: T.Overlay.overlay

    readonly property var _groupOptions: [
        {
            "value": "source",
            "text": qsTr("Source")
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
            "value": "widths",
            "text": qsTr("Number of widths")
        }
    ]
    readonly property var _starterOptions: [
        {
            "value": "thirds",
            "text": qsTr("Thirds"),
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
            "value": "halves",
            "text": qsTr("Halves"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 0.5,
                    "h": 1,
                    "label": "1"
                },
                {
                    "x": 0.5,
                    "y": 0,
                    "w": 0.5,
                    "h": 1,
                    "label": "2"
                }
            ]
        },
        {
            "value": "sixtyForty",
            "text": qsTr("Sixty forty"),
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
                    "h": 1,
                    "label": "2"
                }
            ]
        },
        {
            "value": "tabbedHalves",
            "text": qsTr("Tabbed halves"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 0.5,
                    "h": 1,
                    "label": "1"
                },
                {
                    "x": 0.5,
                    "y": 0,
                    "w": 0.5,
                    "h": 1,
                    "label": "2"
                }
            ]
        },
        {
            "value": "blank",
            "text": qsTr("Single column"),
            "zones": [
                {
                    "x": 0,
                    "y": 0,
                    "w": 0.5,
                    "h": 1,
                    "label": "1"
                }
            ]
        }
    ]

    readonly property var _filteredTemplates: {
        const query = root.searchQuery.trim().toLowerCase();
        const list = [];
        for (let i = 0; i < root._allTemplates.length; ++i) {
            const item = root._allTemplates[i];
            if (root.sourceFilter === "included" && !item.isSystemTemplate)
                continue;
            if (root.sourceFilter === "mine" && item.isSystemTemplate)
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
            if (root.sortBy === "widths") {
                const diff = (a.widthCount - b.widthCount) * dir;
                if (diff !== 0)
                    return diff;
            }
            return String(a.name ?? "").localeCompare(String(b.name ?? "")) * dir;
        });
        return list;
    }

    readonly property var _groupedSections: {
        const items = root._filteredTemplates;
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
            const label = item.isSystemTemplate ? qsTr("Included") : qsTr("Mine");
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
        if (anchor.startsWith("template:")) {
            const needsClear = root.searchQuery.trim().length > 0 || root.sourceFilter !== "all";
            if (needsClear)
                root._clearFilters();
        }
        scroller.revealAnchor(anchor);
    }

    function _clearFilters(): void {
        scroller.holdContentHeight();
        searchField.clear();
        root.searchQuery = "";
        root.sourceFilter = "all";
    }

    function _summaryLabel(item: var): string {
        const cols = Number(item.columnCount ?? 0);
        if (cols > 0)
            return cols === 1 ? qsTr("1 column") : qsTr("%n columns", "", cols);
        const widths = Number(item.widthCount ?? 0);
        return widths === 1 ? qsTr("1 width") : qsTr("%n widths", "", widths);
    }

    function _screenDisplayLabel(screenId: string): string {
        if (!root.controller)
            return screenId;
        void root.controller.screens;
        return root.controller.screenLabel(screenId);
    }

    function _starterPreviewZones(kind: string): var {
        let zones = root._starterOptions[0].zones;
        for (let i = 0; i < root._starterOptions.length; ++i) {
            if (root._starterOptions[i].value === kind) {
                zones = root._starterOptions[i].zones;
                break;
            }
        }
        if (root._previewAxis !== "vertical")
            return zones;
        return zones.map(function (z) {
            return {
                "x": z.y,
                "y": z.x,
                "w": z.h,
                "h": z.w,
                "label": z.label
            };
        });
    }

    function _openCardMenu(templateItem: var, anchorItem: Item, localX: real, localY: real): void {
        root.contextTemplate = templateItem;
        const pt = anchorItem.mapToItem(root, localX, localY);
        const entries = [];
        if (root.controller && root.controller.editorAvailable) {
            entries.push({
                "id": "edit",
                "label": qsTr("Edit template"),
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
                const used = Array.isArray(templateItem.inUseScreens) && templateItem.inUseScreens.indexOf(screenId) >= 0;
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
        if (templateItem.sourcePath && String(templateItem.sourcePath).length > 0) {
            entries.push({
                "id": "openText",
                "label": qsTr("Open in text editor"),
                "icon": "file"
            });
            entries.push({
                "separator": true
            });
        }
        const isDefault = root.controller !== null && root.controller.defaultTemplateId === templateItem.id;
        entries.push({
            "id": isDefault ? "clearDefault" : "setDefault",
            "label": qsTr("Default template"),
            "icon": "star",
            "checkable": true,
            "checked": isDefault
        });
        entries.push({
            "separator": true
        });
        entries.push({
            "id": "rename",
            "label": qsTr("Rename"),
            "icon": "edit"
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
        if (templateItem.canDelete) {
            entries.push({
                "id": "delete",
                "label": templateItem.hasUserOverride ? qsTr("Restore original") : qsTr("Delete"),
                "icon": "trash",
                "danger": true
            });
        }
        cardMenu.open(pt.x, pt.y, entries);
    }

    Connections {
        target: root.controller

        function onTemplatesChanged() {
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

                Component.onCompleted: scroller.registerSearchAnchor("manageTemplates", toolbarAnchor)
                Component.onDestruction: scroller.unregisterSearchAnchor("manageTemplates", toolbarAnchor)

                Flow {
                    id: toolsRow

                    anchors.left: parent.left
                    anchors.right: actionsRow.left
                    anchors.rightMargin: Metrics.gap
                    spacing: Metrics.gap

                    SearchField {
                        id: searchField

                        objectName: "templatesSearchField"
                        width: Math.min(toolsRow.width, Math.min(240, Math.max(160, pageColumn.width * 0.3)))
                        placeholderText: qsTr("Search templates")
                        onTextChanged: {
                            scroller.holdContentHeight();
                            root.searchQuery = text;
                        }
                    }

                    Item {
                        implicitWidth: templatesSourceSegmented.implicitWidth
                        implicitHeight: searchField.implicitHeight

                        Segmented {
                            id: templatesSourceSegmented

                            objectName: "templatesSourceSegmented"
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
                                target: templatesSourceSegmented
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
                        objectName: "importTemplateButton"
                        text: qsTr("Import")
                        flat: true
                        onClicked: importDialog.open()
                    }

                    Style.Button {
                        id: newTemplateBtn

                        objectName: "newTemplateButton"
                        text: qsTr("New template")
                        highlighted: true
                        onClicked: {
                            newTemplatePopup._focusReturn = root.Window.activeFocusItem ?? newTemplateBtn;
                            newTemplatePopup.open();
                        }
                    }
                }
            }

            // ── Arrange bar: Group + Sort + Direction ────────────────────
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
                        implicitWidth: 150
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
                        implicitWidth: 168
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
                        text: root.sortBy === "widths" ? (root.sortAscending ? qsTr("Sort from fewest to most widths") : qsTr("Sort from most to fewest widths")) : (root.sortAscending ? qsTr("Sort from A to Z") : qsTr("Sort from Z to A"))
                        onClicked: {
                            scroller.holdContentHeight();
                            root.sortAscending = !root.sortAscending;
                        }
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

            // ── Grouped template grid ────────────────────────────────────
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
                                readonly property bool isDefault: root.controller !== null && root.controller.defaultTemplateId === modelData.id
                                readonly property var inUseScreens: modelData.inUseScreens ?? []
                                readonly property bool inUse: inUseScreens.length > 0
                                readonly property bool highlighted: isDefault || inUse
                                readonly property real previewHeight: Math.max(0, Math.round((width - 2 * Metrics.space12) * 9 / 16))

                                function _toggleDefault(): void {
                                    if (!root.controller)
                                        return;
                                    if (card.isDefault)
                                        root.controller.clearDefaultTemplate();
                                    else
                                        root.controller.setDefaultTemplate(card.modelData.id);
                                }

                                objectName: "templateCard_" + modelData.id
                                width: groupBlock.cardWidth
                                height: Metrics.space12 + previewHeight + Metrics.space8 + titleRow.height + Metrics.space6 + badgesRow.height + Metrics.space12
                                radius: Metrics.radiusCard
                                color: Theme.card
                                border.width: highlighted ? Metrics.markEdge : Metrics.lineWidth
                                border.color: highlighted ? Theme.accent : Theme.line
                                activeFocusOnTab: true

                                Accessible.role: Accessible.Button
                                Accessible.name: modelData.name
                                Accessible.description: isDefault ? qsTr("Default template") : inUse ? qsTr("In use on %1").arg(inUseScreens.map(s => root._screenDisplayLabel(s)).join(", ")) : ""

                                Component.onCompleted: {
                                    if (modelData.id)
                                        scroller.registerSearchAnchor("template:" + modelData.id, card);
                                }
                                Component.onDestruction: {
                                    if (modelData.id)
                                        scroller.unregisterSearchAnchor("template:" + modelData.id, card);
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
                                            root.controller.openTemplateEditor(card.modelData.id);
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
                                        readonly property bool _vertical: axis === "vertical"
                                        readonly property real _padX: _vertical ? Metrics.space6 : Metrics.space10
                                        readonly property real _padY: _vertical ? Metrics.space10 : Metrics.space6

                                        objectName: "templateCardPreview"
                                        x: _padX
                                        y: _padY
                                        width: Math.max(0, previewWell.width - 2 * _padX)
                                        height: Math.max(0, previewWell.height - 2 * _padY)
                                        axis: card.modelData.previewAxis ?? "horizontal"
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

                                            objectName: "templateCardMenuButton_" + card.modelData.id
                                            anchors.verticalCenter: parent.verticalCenter
                                            iconName: "more"
                                            text: qsTr("Actions for %1").arg(card.modelData.name)
                                            onClicked: root._openCardMenu(card.modelData, moreBtn, moreBtn.width, moreBtn.height)
                                        }
                                    }
                                }

                                Row {
                                    id: badgesRow

                                    readonly property bool hasChips: card.isDefault || card.inUse || !card.modelData.isSystemTemplate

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
                                        visible: !card.modelData.isSystemTemplate
                                        text: qsTr("Mine")
                                    }

                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: !badgesRow.hasChips
                                        text: root._summaryLabel(card.modelData)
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
                objectName: "templatesEmptyState"
                width: parent.width
                height: 220
                visible: root._filteredTemplates.length === 0
                iconName: root.searchQuery.trim().length > 0 ? "search" : "scrolling"
                text: root.searchQuery.trim().length > 0 ? qsTr("No template matches \"%1\".").arg(root.searchQuery.trim()) : qsTr("No templates match the current filters.")

                Style.Button {
                    visible: root.searchQuery.trim().length > 0 || root.sourceFilter !== "all"
                    text: qsTr("Clear filters")
                    onClicked: root._clearFilters()
                }
            }

            // ── Drag-and-drop import area ────────────────────────────────
            DropZone {
                width: parent.width
                text: qsTr("Drop a template file to import")
                onDropped: urls => {
                    if (!root.controller || !urls)
                        return;
                    for (let i = 0; i < urls.length; ++i)
                        root.controller.importTemplate(String(urls[i]));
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
                                root.controller.openTemplatesFolder();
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
        accessibleName: qsTr("Template actions")
        onTriggered: id => {
            const item = root.contextTemplate;
            if (!item || !root.controller)
                return;
            if (id === "edit") {
                root.controller.openTemplateEditor(item.id);
            } else if (id.startsWith("editScreen:")) {
                root.controller.openTemplateEditor(item.id, id.slice("editScreen:".length));
            } else if (id.startsWith("assign:")) {
                root.controller.assignToScreen(item.id, id.slice("assign:".length));
            } else if (id === "openText") {
                root.controller.openInTextEditor(item.id);
            } else if (id === "setDefault") {
                root.controller.setDefaultTemplate(item.id);
            } else if (id === "clearDefault") {
                root.controller.clearDefaultTemplate();
            } else if (id === "rename") {
                root.pendingRenameTemplate = item;
                renameTemplatePopup._focusReturn = root.Window.activeFocusItem;
                renameTemplatePopup.open();
            } else if (id === "duplicate") {
                scroller.holdContentHeight();
                root.controller.duplicateTemplate(item.id);
            } else if (id === "export") {
                root.pendingExportTemplateId = item.id;
                exportDialog.open();
            } else if (id === "delete") {
                root.pendingDeleteTemplate = item;
                deleteConfirmPopup._focusReturn = root.Window.activeFocusItem;
                deleteConfirmPopup.open();
            }
        }
    }

    // ── New template modal dialog ────────────────────────────────────────
    T.Popup {
        id: newTemplatePopup

        property Item _focusReturn: null

        objectName: "newTemplatePopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(newTemplateCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : newTemplateCard.implicitWidth);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(newTemplateCard.implicitHeight, host && host.height > 0 ? Math.max(200, host.height - 2 * Metrics.pageMargin) : newTemplateCard.implicitHeight);
        }

        onOpened: {
            newTemplateNameField.clear();
            root.newTemplateStarter = "thirds";
            root.newTemplateError = "";
            if (root.controller)
                root.controller.clearError();
            newTemplateNameField.forceActiveFocus();
        }
        onClosed: {
            root.newTemplateError = "";
            if (root.controller)
                root.controller.clearError();
            const target = (newTemplatePopup._focusReturn && newTemplatePopup._focusReturn.visible && newTemplatePopup._focusReturn.enabled) ? newTemplatePopup._focusReturn : newTemplateBtn;
            newTemplatePopup._focusReturn = null;
            if (target && target.visible && target.enabled)
                target.forceActiveFocus();
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: newTemplateCard

            objectName: "newTemplateCard"
            width: newTemplatePopup.width
            title: qsTr("New template")
            text: qsTr("Choose a name and starting arrangement for the scrolling template.")
            acceptText: qsTr("Create")
            acceptEnabled: newTemplateNameField.text.trim().length > 0
            rejectText: qsTr("Cancel")
            onAccepted: {
                if (!newTemplatePopup.opened || !root.controller)
                    return;
                scroller.holdContentHeight();
                const created = root.controller.createTemplate(newTemplateNameField.text.trim(), root.newTemplateStarter);
                if (created.length > 0) {
                    root.newTemplateError = "";
                    newTemplatePopup.close();
                } else {
                    root.newTemplateError = root.controller.lastError || qsTr("Could not create the template.");
                }
            }
            onRejected: newTemplatePopup.close()

            Style.TextField {
                id: newTemplateNameField

                objectName: "newTemplateNameField"
                width: parent.width
                placeholderText: qsTr("Template name")
                Accessible.name: qsTr("Template name")
                errorText: root.newTemplateError
                onTextEdited: root.newTemplateError = ""
            }

            Style.ComboBox {
                id: starterCombo

                objectName: "newTemplateStarterCombo"
                width: parent.width
                model: root._starterOptions.map(s => s.text)
                Accessible.name: qsTr("Starting arrangement")
                onActivated: index => {
                    if (index >= 0 && index < root._starterOptions.length)
                        root.newTemplateStarter = root._starterOptions[index].value;
                }

                Binding {
                    target: starterCombo
                    property: "currentIndex"
                    value: Math.max(0, root._starterOptions.findIndex(s => s.value === root.newTemplateStarter))
                    when: !starterCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }
            }

            Rectangle {
                id: starterPreviewWell

                width: parent.width
                height: 120
                radius: Metrics.radiusInner
                color: Theme.desktop

                LayoutPreview {
                    readonly property bool _sized: width > 0 && height > 0
                    readonly property bool _vertical: axis === "vertical"
                    readonly property real _padX: _vertical ? Metrics.space6 : Metrics.space10
                    readonly property real _padY: _vertical ? Metrics.space10 : Metrics.space6

                    x: _padX
                    y: _padY
                    width: Math.max(0, starterPreviewWell.width - 2 * _padX)
                    height: Math.max(0, starterPreviewWell.height - 2 * _padY)
                    axis: root._previewAxis
                    windowColor: Theme.field
                    windows: _sized ? root._starterPreviewZones(root.newTemplateStarter) : []
                }
            }
        }
    }

    // ── Rename template modal dialog ─────────────────────────────────────
    T.Popup {
        id: renameTemplatePopup

        property Item _focusReturn: null

        objectName: "renameTemplatePopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(renameTemplateCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : renameTemplateCard.implicitWidth);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(renameTemplateCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : renameTemplateCard.implicitHeight);
        }

        onOpened: {
            renameTemplateNameField.text = root.pendingRenameTemplate ? String(root.pendingRenameTemplate.name ?? "") : "";
            root.renameTemplateError = "";
            if (root.controller)
                root.controller.clearError();
            renameTemplateNameField.forceActiveFocus();
            renameTemplateNameField.selectAll();
        }
        onClosed: {
            root.pendingRenameTemplate = null;
            root.renameTemplateError = "";
            if (root.controller)
                root.controller.clearError();
            const target = (renameTemplatePopup._focusReturn && renameTemplatePopup._focusReturn.visible && renameTemplatePopup._focusReturn.enabled) ? renameTemplatePopup._focusReturn : newTemplateBtn;
            renameTemplatePopup._focusReturn = null;
            if (target && target.visible && target.enabled)
                target.forceActiveFocus();
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: renameTemplateCard

            objectName: "renameTemplateCard"
            width: renameTemplatePopup.width
            title: qsTr("Rename template")
            text: qsTr("Enter a new name for this scrolling template.")
            acceptText: qsTr("Rename")
            acceptEnabled: renameTemplateNameField.text.trim().length > 0
            rejectText: qsTr("Cancel")
            onAccepted: {
                if (!renameTemplatePopup.opened || !root.controller || !root.pendingRenameTemplate)
                    return;
                scroller.holdContentHeight();
                if (root.controller.renameTemplate(root.pendingRenameTemplate.id, renameTemplateNameField.text.trim())) {
                    root.renameTemplateError = "";
                    renameTemplatePopup.close();
                } else {
                    root.renameTemplateError = root.controller.lastError || qsTr("Could not rename the template.");
                }
            }
            onRejected: renameTemplatePopup.close()

            Style.TextField {
                id: renameTemplateNameField

                objectName: "renameTemplateNameField"
                width: parent.width
                placeholderText: qsTr("Template name")
                Accessible.name: qsTr("Template name")
                errorText: root.renameTemplateError
                onTextEdited: root.renameTemplateError = ""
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
            root.pendingDeleteTemplate = null;
            const target = (deleteConfirmPopup._focusReturn && deleteConfirmPopup._focusReturn.visible && deleteConfirmPopup._focusReturn.enabled) ? deleteConfirmPopup._focusReturn : newTemplateBtn;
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
            title: root.pendingDeleteTemplate && root.pendingDeleteTemplate.hasUserOverride ? qsTr("Restore original template?") : qsTr("Delete template?")
            text: root.pendingDeleteTemplate ? (root.pendingDeleteTemplate.hasUserOverride ? qsTr("This removes your edits to \"%1\" and restores the included template.").arg(root.pendingDeleteTemplate.name) : qsTr("This deletes \"%1\" from disk.").arg(root.pendingDeleteTemplate.name)) : ""
            acceptText: root.pendingDeleteTemplate && root.pendingDeleteTemplate.hasUserOverride ? qsTr("Restore") : qsTr("Delete")
            rejectText: qsTr("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!deleteConfirmPopup.opened)
                    return;
                if (root.controller && root.pendingDeleteTemplate) {
                    scroller.holdContentHeight();
                    root.controller.deleteTemplate(root.pendingDeleteTemplate.id);
                }
                deleteConfirmPopup.close();
            }
            onRejected: deleteConfirmPopup.close()
        }
    }

    // ── Import / Export file dialogs ─────────────────────────────────────
    FileDialog {
        id: importDialog

        title: qsTr("Import template")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Template files (*.json)")]
        onAccepted: {
            if (root.controller) {
                scroller.holdContentHeight();
                root.controller.importTemplate(String(selectedFile));
            }
        }
    }

    FileDialog {
        id: exportDialog

        title: qsTr("Export template")
        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("Template files (*.json)")]
        onAccepted: {
            if (root.controller && root.pendingExportTemplateId.length > 0)
                root.controller.exportTemplate(root.pendingExportTemplateId, String(selectedFile));
            root.pendingExportTemplateId = "";
        }
        onRejected: root.pendingExportTemplateId = ""
    }
}
