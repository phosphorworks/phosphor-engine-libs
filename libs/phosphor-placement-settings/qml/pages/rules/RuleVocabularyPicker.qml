// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Searchable two-column grouped picker for rule conditions and actions.
 *
 * Groups items by their `category` (ordered by `categoryOrder`), renders each
 * group under a muted subject heading with a two-column grid of selectable
 * rows, and filters live as the user types in the search field.
 */
T.Popup {
    id: picker

    /// Array of `{ id, name, category, categoryOrder, description?, dimmed?, dimReason? }`.
    property var items: []
    /// Currently selected item id, shown with accent color and a check mark.
    property string selectedId: ""
    /// Placeholder text for the search field.
    property string searchPlaceholder: PlacementI18n.i18n("Search…")
    /// Message shown when no item matches the current search query.
    property string emptyText: PlacementI18n.i18n("No matching items")
    /// Anchor item used to position the popup inside the window overlay.
    property Item anchorItem: null
    /// Preferred popup width before clamping to the host window.
    property real preferredWidth: 540
    /// Live search query text.
    property string searchText: ""
    /// Return-focus target restored when the popup closes without picking.
    property Item _focusReturn: null

    /// Grouped, filtered sections: `[{ text, order, rows }]`.
    readonly property var filteredGroups: {
        const list = picker.items || [];
        const query = picker.searchText.trim().toLowerCase();
        const byCat = Object.create(null);
        const orderList = [];

        for (let i = 0; i < list.length; ++i) {
            const entry = list[i];
            if (!entry || !entry.id)
                continue;
            const name = String(entry.name || entry.id);
            const rawCat = String(entry.category || "");
            const displayCat = rawCat.replace(/\//g, ", ");
            const desc = String(entry.description || "");
            if (query.length > 0) {
                const hay = (name + " " + displayCat + " " + String(entry.id) + " " + desc).toLowerCase();
                if (hay.indexOf(query) < 0)
                    continue;
            }
            const catKey = rawCat.length > 0 ? rawCat : PlacementI18n.i18n("Other");
            const ord = (entry.categoryOrder !== undefined && entry.categoryOrder !== null && isFinite(Number(entry.categoryOrder))) ? Number(entry.categoryOrder) : 999;
            if (!byCat[catKey]) {
                byCat[catKey] = {
                    "text": displayCat.length > 0 ? displayCat : catKey,
                    "order": ord,
                    "rows": []
                };
                orderList.push(catKey);
            } else if (ord < byCat[catKey].order) {
                byCat[catKey].order = ord;
            }
            byCat[catKey].rows.push(entry);
        }

        const groups = [];
        for (let j = 0; j < orderList.length; ++j) {
            const g = byCat[orderList[j]];
            g.rows.sort((a, b) => String(a.name || a.id).localeCompare(String(b.name || b.id)));
            groups.push(g);
        }
        groups.sort((a, b) => {
            if (a.order !== b.order)
                return a.order - b.order;
            return a.text.localeCompare(b.text);
        });
        return groups;
    }

    /// Total count of visible items matching the current query.
    readonly property int filteredCount: {
        let total = 0;
        const groups = picker.filteredGroups;
        for (let i = 0; i < groups.length; ++i)
            total += groups[i].rows.length;
        return total;
    }

    readonly property Item _overlay: picker.anchorItem ? (picker.anchorItem.T.Overlay.overlay ?? picker.anchorItem.Window.contentItem) : (picker.parent ? (picker.parent.T.Overlay.overlay ?? picker.parent.Window.contentItem) : null)
    readonly property real _hostWidth: picker._overlay ? picker._overlay.width : 0
    readonly property real _hostHeight: picker._overlay ? picker._overlay.height : 0
    readonly property real _popupWidth: {
        const avail = Math.max(240, picker._hostWidth - 2 * Metrics.space12);
        return picker._hostWidth > 0 ? Math.min(picker.preferredWidth, avail) : picker.preferredWidth;
    }
    readonly property real _maxListHeight: {
        const maxPopup = picker._hostHeight > 0 ? Math.max(180, picker._hostHeight - 2 * Metrics.space16) : 520;
        const header = searchBox.implicitHeight + Metrics.space12 * 3;
        return Math.max(120, Math.min(460, maxPopup - header));
    }

    /// Emitted when the user picks an item id.
    signal picked(string itemId)

    function _reposition(): void {
        const anchor = picker.anchorItem;
        const overlay = picker._overlay;
        if (!anchor || !overlay)
            return;
        const w = picker._popupWidth;
        const h = picker.implicitHeight;
        const pt = anchor.mapToItem(overlay, 0, anchor.height + Metrics.space4);
        const minX = Metrics.space12;
        const maxX = Math.max(minX, overlay.width - w - Metrics.space12);
        const targetX = Math.max(minX, Math.min(maxX, pt.x));

        const spaceBelow = overlay.height - pt.y - Metrics.space12;
        const aboveTop = anchor.mapToItem(overlay, 0, 0).y;
        const spaceAbove = aboveTop - Metrics.space4 - Metrics.space12;
        let targetY = pt.y;
        if (h > spaceBelow && spaceAbove > spaceBelow)
            targetY = Math.max(Metrics.space12, aboveTop - h - Metrics.space4);
        const maxY = Math.max(Metrics.space12, overlay.height - h - Metrics.space12);
        targetY = Math.max(Metrics.space12, Math.min(maxY, targetY));

        const localPt = overlay.mapToItem(anchor, targetX, targetY);
        picker.x = localPt.x;
        picker.y = localPt.y;
    }

    function openAt(anchor: Item): void {
        if (anchor) {
            picker.anchorItem = anchor;
            if (picker.parent !== anchor)
                picker.parent = anchor;
        }
        picker.open();
    }

    function _focusFirstItem(): bool {
        for (let i = 0; i < groupRepeater.count; ++i) {
            const block = groupRepeater.itemAt(i);
            if (!block)
                continue;
            const first = block.firstItem();
            if (first && first.visible && first.enabled) {
                first.forceActiveFocus(Qt.TabFocusReason);
                return true;
            }
        }
        return false;
    }

    function _pickFirstMatch(): void {
        const groups = picker.filteredGroups;
        if (groups.length === 1 && groups[0].rows.length === 1) {
            const id = String(groups[0].rows[0].id || "");
            if (id.length > 0) {
                picker.picked(id);
                picker.close();
            }
        }
    }

    objectName: "ruleVocabularyPicker"
    z: 10
    modal: false
    dim: false
    focus: true
    padding: 0
    margins: Metrics.space12
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
    width: picker._popupWidth
    implicitHeight: Math.min(picker._maxListHeight, Math.max(groupsColumn.implicitHeight, emptyLabel.visible ? emptyLabel.implicitHeight + Metrics.space16 : 0)) + searchBox.implicitHeight + 3 * Metrics.space12

    Binding {
        target: picker
        property: "parent"
        value: picker.anchorItem
        when: picker.anchorItem !== null
        restoreMode: Binding.RestoreNone
    }

    onVisibleChanged: PlacementWindow.holdHistoryInput(picker.anchorItem ?? picker.parent, picker, visible)
    Component.onDestruction: PlacementWindow.holdHistoryInput(picker.anchorItem ?? picker.parent, picker, false)

    onAboutToShow: {
        picker._focusReturn = picker.anchorItem ? (picker.anchorItem.Window.activeFocusItem ?? picker.anchorItem) : null;
        picker.searchText = "";
        searchBox.text = "";
        listFlick.contentY = 0;
        picker._reposition();
    }

    onOpened: {
        picker._reposition();
        searchBox.forceActiveFocus();
    }

    onImplicitHeightChanged: {
        if (picker.visible)
            picker._reposition();
    }

    onClosed: {
        const target = picker._focusReturn;
        picker._focusReturn = null;
        if (target && target.parent && target.Window.window !== null && target.visible && target.enabled)
            target.forceActiveFocus(Qt.OtherFocusReason);
    }

    background: Rectangle {
        radius: Metrics.radiusCard
        color: Theme.surface
        border.width: Metrics.lineWidth
        border.color: Theme.line
    }

    contentItem: Column {
        id: rootCol

        width: picker.width
        padding: Metrics.space12
        spacing: Metrics.space12

        SearchField {
            id: searchBox

            objectName: "vocabularyPickerSearchField"
            width: rootCol.width - 2 * Metrics.space12
            placeholderText: picker.searchPlaceholder
            Accessible.name: picker.searchPlaceholder
            onTextChanged: {
                picker.searchText = text;
                listFlick.contentY = 0;
            }
            Keys.onDownPressed: event => {
                if (picker._focusFirstItem())
                    event.accepted = true;
            }
            Keys.onReturnPressed: event => {
                if (picker.filteredCount === 1) {
                    event.accepted = true;
                    picker._pickFirstMatch();
                }
            }
            Keys.onEnterPressed: event => {
                if (picker.filteredCount === 1) {
                    event.accepted = true;
                    picker._pickFirstMatch();
                }
            }
        }

        Flickable {
            id: listFlick

            objectName: "vocabularyPickerFlickable"
            width: rootCol.width - 2 * Metrics.space12
            height: Math.min(picker._maxListHeight, Math.max(groupsColumn.implicitHeight, emptyLabel.visible ? emptyLabel.implicitHeight + Metrics.space16 : 0))
            contentWidth: width
            contentHeight: groupsColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height

            T.ScrollBar.vertical: Style.ScrollBar {}

            Text {
                id: emptyLabel

                objectName: "vocabularyPickerEmptyLabel"
                anchors.centerIn: parent
                width: parent.width - 2 * Metrics.space12
                visible: picker.filteredGroups.length === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                textFormat: Text.PlainText
                text: picker.emptyText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textBody
                font.weight: Metrics.weightBody
            }

            Column {
                id: groupsColumn

                width: listFlick.width - (listFlick.contentHeight > listFlick.height ? Metrics.space12 : 0)
                spacing: Metrics.space12

                Repeater {
                    id: groupRepeater

                    model: picker.filteredGroups

                    Column {
                        id: groupBlock

                        required property var modelData

                        function firstItem(): Item {
                            return itemRepeater.count > 0 ? itemRepeater.itemAt(0) : null;
                        }

                        width: groupsColumn.width
                        spacing: Metrics.space4

                        Text {
                            objectName: "vocabPickerGroupHeading"
                            width: parent.width
                            text: String(groupBlock.modelData.text || "")
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textLabel
                            font.weight: Metrics.weightStrong
                        }

                        Grid {
                            id: itemGrid

                            readonly property int _cols: width >= 360 ? 2 : 1
                            readonly property real _cellWidth: _cols === 2 ? Math.floor((width - Metrics.space8) / 2) : width

                            width: parent.width
                            columns: _cols
                            columnSpacing: Metrics.space8
                            rowSpacing: Metrics.space2

                            Repeater {
                                id: itemRepeater

                                model: groupBlock.modelData.rows

                                T.AbstractButton {
                                    id: itemButton

                                    required property var modelData
                                    readonly property string _id: String(modelData.id || "")
                                    readonly property bool _selected: _id.length > 0 && _id === picker.selectedId
                                    readonly property bool _dimmed: modelData.dimmed === true
                                    readonly property string _tipText: _dimmed && modelData.dimReason ? String(modelData.dimReason) : String(modelData.description || "")

                                    objectName: "vocabPickerItem_" + _id
                                    width: itemGrid._cellWidth
                                    implicitHeight: Metrics.listRowHeight
                                    height: implicitHeight
                                    hoverEnabled: true
                                    activeFocusOnTab: true
                                    focusPolicy: Qt.StrongFocus
                                    opacity: _dimmed ? Theme.disabled : 1
                                    text: String(modelData.name || _id)

                                    Accessible.role: Accessible.ListItem
                                    Accessible.name: text
                                    Accessible.selected: _selected
                                    Accessible.description: _tipText

                                    onActiveFocusChanged: {
                                        if (!activeFocus || !listFlick.contentItem || listFlick.contentHeight <= listFlick.height)
                                            return;
                                        const pt = itemButton.mapToItem(listFlick.contentItem, 0, 0);
                                        const maxContentY = Math.max(0, listFlick.contentHeight - listFlick.height);
                                        if (pt.y < listFlick.contentY)
                                            listFlick.contentY = Math.max(0, Math.min(maxContentY, pt.y));
                                        else if (pt.y + itemButton.height > listFlick.contentY + listFlick.height)
                                            listFlick.contentY = Math.max(0, Math.min(maxContentY, pt.y + itemButton.height - listFlick.height));
                                    }

                                    Keys.onReturnPressed: event => {
                                        if (event.isAutoRepeat)
                                            return;
                                        event.accepted = true;
                                        itemButton.clicked();
                                    }
                                    Keys.onEnterPressed: event => {
                                        if (event.isAutoRepeat)
                                            return;
                                        event.accepted = true;
                                        itemButton.clicked();
                                    }

                                    onClicked: {
                                        picker.picked(itemButton._id);
                                        picker.close();
                                    }

                                    background: Rectangle {
                                        radius: Metrics.radiusControl
                                        color: itemButton._selected ? Theme.selected : itemButton.hovered ? Theme.hover : "transparent"

                                        Behavior on color {
                                            Tint {}
                                        }

                                        FocusRing {
                                            target: itemButton
                                            around: parent.radius
                                        }
                                    }

                                    contentItem: RowLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: Metrics.space10
                                        anchors.rightMargin: Metrics.space10
                                        spacing: Metrics.space6

                                        Icon {
                                            visible: itemButton._dimmed
                                            name: "warning"
                                            size: Metrics.iconSmall
                                            color: Theme.warning
                                            Layout.alignment: Qt.AlignVCenter
                                        }

                                        Text {
                                            Layout.fillWidth: true
                                            Layout.alignment: Qt.AlignVCenter
                                            text: itemButton.text
                                            textFormat: Text.PlainText
                                            elide: Text.ElideRight
                                            color: itemButton._selected ? Theme.accent : Theme.text
                                            font.family: Metrics.fontUi
                                            font.pixelSize: Metrics.textRow
                                            font.weight: itemButton._selected ? Metrics.weightStrong : Metrics.weightBody
                                        }

                                        Icon {
                                            visible: itemButton._selected
                                            name: "check"
                                            size: Metrics.iconSmall
                                            color: Theme.accent
                                            Layout.alignment: Qt.AlignVCenter
                                        }
                                    }

                                    Style.ToolTip {
                                        visible: picker.visible && itemButton.visible && itemButton._tipText.length > 0 && (itemButton.hovered || itemButton.activeFocus)
                                        delay: 500
                                        text: itemButton._tipText
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
