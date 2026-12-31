// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/GroupSortLogic.js" as Core
import QtCore
import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Pack-agnostic shader browser page.
 *
 * Listing with drop-zone install card, search and filter toolbar, group/sort
 * controls, grouped card grid, and detail dialog. Drives the Animations,
 * Overlays, and Decoration shader browser pages.
 */
SettingsFlickable {
    id: root

    readonly property Item _overlay: T.Overlay.overlay

    required property var bridge
    /// The preset bridge (ShaderPresetBridge) of the family that the detail
    /// dialog previews.
    required property QtObject presets
    /// The preset bridge of the pointer packs (decoration browser only).
    property QtObject pointerPresets: null
    /// Distinct QtCore.Settings category so each host page remembers its own
    /// group/sort choice independently.
    property string settingsCategory: "ShaderBrowserPage"

    // ── Domain-tuned copy ────────────────────────────────────────────────
    property string infoBannerText: ""
    property string userShadersDescription: PlacementI18n.i18n("User-installed shader packs live under your data directory. Drop a shader pack folder here to make it available.")
    property string dropZoneIdleText: PlacementI18n.i18nc("@info drop-zone idle label", "Drop a shader pack folder here")
    property string dropZoneHoverText: PlacementI18n.i18nc("@info drop-zone hover label", "Release to install shader pack")
    property string emptyCatalogueText: PlacementI18n.i18n("No shader effects installed.")
    property var usageHeaderTextFn: function (count) {
        return count === 1 ? PlacementI18n.i18nc("@info shader usage section header", "Used in 1 event") : PlacementI18n.i18nc("@info shader usage section header", "Used in %1 events", count);
    }
    property var usageChipTextFn: function (count) {
        return count === 1 ? PlacementI18n.i18nc("@info shader usage count", "1 use") : PlacementI18n.i18nc("@info shader usage count", "%1 uses", count);
    }
    property var usageCountFn: function (effectId, usages) {
        return usages.length;
    }

    // Loaded from a Q_INVOKABLE; refreshed on shaderEffectsChanged.
    property var effectList: bridge ? bridge.availableShaderEffects() : []

    // ── Filter state ────────────────────────────────────────────────────
    property string filterText: ""
    property var _excludedFilters: []
    readonly property bool showBuiltIn: !root._isFilterExcluded("src:builtin")
    readonly property bool showUser: !root._isFilterExcluded("src:user")
    readonly property bool _hasActiveFilters: root._excludedFilters.length > 0

    // ── Type axis (`appliesTo` capability) ──────────────────────────────
    property var typeCatalog: [
        {
            "key": "geometry",
            "label": PlacementI18n.i18nc("@item shader capability", "Geometry"),
            "order": 1
        },
        {
            "key": "move",
            "label": PlacementI18n.i18nc("@item shader capability (held interactive window drag)", "Drag motion"),
            "order": 2
        },
        {
            "key": "appearance",
            "label": PlacementI18n.i18nc("@item shader capability", "Appearance"),
            "order": 3
        },
        {
            "key": "desktop",
            "label": PlacementI18n.i18nc("@item shader capability", "Desktop"),
            "order": 4
        },
        {
            "key": "strip",
            "label": PlacementI18n.i18nc("@item shader capability (the scrolling strip's view motion)", "Scrolling strip"),
            "order": 5
        },
        {
            "key": "tab",
            "label": PlacementI18n.i18nc("@item shader capability (switching tabs in a scrolling column)", "Tab switch"),
            "order": 6
        }
    ]
    readonly property string _universalKey: "universal"

    readonly property var _allTypes: {
        const counts = {};
        for (let i = 0; i < effectList.length; ++i) {
            if (!effectList[i])
                continue;
            const key = root._effectTypeKey(effectList[i]);
            counts[key] = (counts[key] || 0) + 1;
        }
        const keys = Object.keys(counts);
        keys.sort((a, b) => root._typeOrder(a) - root._typeOrder(b));
        const result = [];
        for (let k = 0; k < keys.length; ++k) {
            result.push({
                "key": keys[k],
                "label": root._typeLabel(keys[k]),
                "count": counts[keys[k]]
            });
        }
        return result;
    }
    readonly property bool _hasTypeAxis: _allTypes.length > 1

    readonly property var _groupOptions: {
        const opts = [
            {
                "id": "category",
                "label": PlacementI18n.i18nc("@item:inlistbox group shaders by", "Category")
            }
        ];
        if (root._hasTypeAxis) {
            opts.push({
                "id": "type",
                "label": PlacementI18n.i18nc("@item:inlistbox group shaders by", "Type")
            });
        }
        opts.push({
            "id": "source",
            "label": PlacementI18n.i18nc("@item:inlistbox group shaders by", "Source")
        });
        opts.push({
            "id": "none",
            "label": PlacementI18n.i18nc("@item:inlistbox group shaders by", "None")
        });
        return opts;
    }

    readonly property var _sortOptions: {
        const opts = [
            {
                "id": "name",
                "label": PlacementI18n.i18nc("@item:inlistbox sort shaders by", "Name")
            },
            {
                "id": "category",
                "label": PlacementI18n.i18nc("@item:inlistbox sort shaders by", "Category")
            }
        ];
        if (root._hasTypeAxis) {
            opts.push({
                "id": "type",
                "label": PlacementI18n.i18nc("@item:inlistbox sort shaders by", "Type")
            });
        }
        return opts;
    }

    property string _preferredGroupId: "category"
    property string _preferredSortId: "name"
    property bool sortAscending: true
    readonly property int groupByIndex: root._indexOfOption(root._groupOptions, root._preferredGroupId)
    readonly property int sortByIndex: root._indexOfOption(root._sortOptions, root._preferredSortId)
    readonly property string _groupId: (_groupOptions[groupByIndex] || _groupOptions[0]).id
    readonly property string _sortId: (_sortOptions[sortByIndex] || _sortOptions[0]).id

    readonly property var _allCategories: {
        const counts = {};
        for (let i = 0; i < effectList.length; ++i) {
            const cat = (effectList[i] && effectList[i].category) ? effectList[i].category : "";
            if (cat.length === 0)
                continue;
            counts[cat] = (counts[cat] || 0) + 1;
        }
        const keys = Object.keys(counts);
        keys.sort((a, b) => a.localeCompare(b));
        const result = [];
        for (let k = 0; k < keys.length; ++k) {
            result.push({
                "name": keys[k],
                "count": counts[keys[k]]
            });
        }
        return result;
    }

    readonly property var _filterSourceOptions: [
        {
            "key": "src:builtin",
            "label": PlacementI18n.i18nc("@option:check", "Built-in")
        },
        {
            "key": "src:user",
            "label": PlacementI18n.i18nc("@option:check", "User-installed")
        }
    ]

    readonly property var _filteredEffects: {
        const needle = root.filterText.trim().toLowerCase();
        const out = [];
        for (let i = 0; i < effectList.length; ++i) {
            const e = effectList[i];
            if (!e)
                continue;

            const isUser = !!e.isUserEffect;
            if (isUser && !root.showUser)
                continue;
            if (!isUser && !root.showBuiltIn)
                continue;

            const cat = e.category || "";
            if (cat.length > 0 && root._isFilterExcluded("cat:" + cat))
                continue;

            if (root._hasTypeAxis && root._isFilterExcluded("type:" + root._effectTypeKey(e)))
                continue;

            if (needle.length > 0) {
                const hay = (String(e.name || "") + " " + String(e.id || "") + " " + String(e.description || "") + " " + String(e.category || "") + " " + String(e.author || "")).toLowerCase();
                if (hay.indexOf(needle) === -1)
                    continue;
            }
            out.push(e);
        }
        return out;
    }

    readonly property var _displayGroups: {
        const groups = root._buildGroups(root._filteredEffects, root._groupId);
        Core.applySort(groups, root._comparatorFor(root._sortId), root.sortAscending);
        return Core.finalizeGroups(groups, root._groupId !== "none");
    }

    property int _usagesRev: 0

    // ── Filter helpers ──────────────────────────────────────────────────
    function _isFilterExcluded(key: string): bool {
        return root._excludedFilters.indexOf(key) >= 0;
    }

    function _setFilterIncluded(key: string, included: bool): void {
        const next = root._excludedFilters.slice();
        const idx = next.indexOf(key);
        if (included && idx >= 0)
            next.splice(idx, 1);
        else if (!included && idx < 0)
            next.push(key);
        root._excludedFilters = next;
    }

    function _pruneExcludedFilters(): void {
        if (root._excludedFilters.length === 0)
            return;
        const live = ["src:builtin", "src:user"];
        if (root._hasTypeAxis) {
            for (let t = 0; t < root._allTypes.length; ++t)
                live.push("type:" + root._allTypes[t].key);
        }
        for (let c = 0; c < root._allCategories.length; ++c)
            live.push("cat:" + root._allCategories[c].name);
        const next = root._excludedFilters.filter(k => live.indexOf(k) >= 0);
        if (next.length !== root._excludedFilters.length)
            root._excludedFilters = next;
    }

    function _clearAllFilters(): void {
        root._excludedFilters = [];
        searchDebounce.stop();
        searchField.clear();
        root.filterText = "";
    }

    // ── Type-axis helpers ───────────────────────────────────────────────
    function _effectTypeKey(e: var): string {
        if (!e || !e.appliesTo || e.appliesTo.length === 0)
            return root._universalKey;

        for (let i = 0; i < root.typeCatalog.length; ++i) {
            const key = root.typeCatalog[i].key;
            for (let j = 0; j < e.appliesTo.length; ++j) {
                if (String(e.appliesTo[j]) === key)
                    return key;
            }
        }
        return String(e.appliesTo[0]);
    }

    function _typeLabel(key: string): string {
        if (key === root._universalKey)
            return PlacementI18n.i18nc("@item shader capability (applies to every event)", "Universal");

        for (let i = 0; i < root.typeCatalog.length; ++i) {
            if (root.typeCatalog[i].key === key)
                return root.typeCatalog[i].label;
        }
        return key.length > 0 ? key.charAt(0).toUpperCase() + key.slice(1) : key;
    }

    function _typeOrder(key: string): int {
        if (key === root._universalKey)
            return 0;

        for (let i = 0; i < root.typeCatalog.length; ++i) {
            if (root.typeCatalog[i].key === key)
                return root.typeCatalog[i].order;
        }
        return 99;
    }

    function _typeBadgeLabel(e: var): string {
        const key = root._effectTypeKey(e);
        return key === root._universalKey ? "" : root._typeLabel(key);
    }

    // ── Grouping / sorting ──────────────────────────────────────────────
    function _buildGroups(effects: var, groupId: string): var {
        if (groupId === "none")
            return Core.ungrouped(effects, "");

        if (groupId === "source") {
            return Core.groupByBoolKey(effects, e => !e.isUserEffect, "builtin", PlacementI18n.i18nc("@title:group built-in shaders", "Built-in"), "user", PlacementI18n.i18nc("@title:group user-installed shaders", "User"));
        }

        if (groupId === "type") {
            return Core.groupByKeyed(effects, e => {
                const key = root._effectTypeKey(e);
                return {
                    "key": key,
                    "order": root._typeOrder(key),
                    "label": root._typeLabel(key)
                };
            });
        }

        const uncategorised = PlacementI18n.i18nc("@title:group fallback for shaders without a category", "Uncategorized");
        const orderOf = {};
        for (let i = 0; i < root._allCategories.length; ++i)
            orderOf[root._allCategories[i].name] = i;

        return Core.groupByKeyed(effects, e => {
            const cat = (e.category && e.category.length > 0) ? e.category : "";
            if (cat.length === 0) {
                return {
                    "key": uncategorised,
                    "order": 1000000,
                    "label": uncategorised
                };
            }
            return {
                "key": cat,
                "order": orderOf[cat] !== undefined ? orderOf[cat] : 999999,
                "label": cat
            };
        });
    }

    function _nameOf(e: var): string {
        return String((e && (e.name || e.id)) || "");
    }

    function _comparatorFor(sortId: string): var {
        if (sortId === "category") {
            return (a, b) => {
                const c = String(a.category || "").localeCompare(String(b.category || ""));
                return c !== 0 ? c : root._nameOf(a).localeCompare(root._nameOf(b));
            };
        }

        if (sortId === "type") {
            return (a, b) => {
                const d = root._typeOrder(root._effectTypeKey(a)) - root._typeOrder(root._effectTypeKey(b));
                return d !== 0 ? d : root._nameOf(a).localeCompare(root._nameOf(b));
            };
        }

        return (a, b) => root._nameOf(a).localeCompare(root._nameOf(b));
    }

    function _indexOfOption(options: var, id: string): int {
        for (let i = 0; i < options.length; ++i) {
            if (options[i].id === id)
                return i;
        }
        return 0;
    }

    function _savePrefs(): void {
        prefs.groupId = root._preferredGroupId;
        prefs.sortId = root._preferredSortId;
        prefs.sortAscending = root.sortAscending;
    }

    objectName: "shaderBrowserPage"
    contentWidth: width
    naturalContentHeight: content.implicitHeight + 2 * Metrics.pageMargin
    clip: true

    on_DisplayGroupsChanged: root.holdContentHeight()
    onEffectListChanged: root._pruneExcludedFilters()

    Connections {
        target: root.bridge
        ignoreUnknownSignals: true

        function onShaderEffectsChanged() {
            root.effectList = root.bridge ? root.bridge.availableShaderEffects() : [];
            if (!detailDialog.opened || !detailDialog.effect)
                return;
            let fresh = null;
            for (let i = 0; i < root.effectList.length; ++i) {
                if (root.effectList[i] && root.effectList[i].id === detailDialog.effect.id) {
                    fresh = root.effectList[i];
                    break;
                }
            }
            if (fresh)
                detailDialog.effect = fresh;
            else
                detailDialog.close();
        }

        function onShaderProfileChanged(path) {
            ++root._usagesRev;
        }
    }

    Timer {
        id: searchDebounce

        interval: 150
        onTriggered: root.filterText = searchField.text
    }

    Column {
        id: content

        x: root.centeredContentX
        y: Metrics.space8
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        InlineMessage {
            objectName: "shaderBrowserInfoBanner"
            width: parent.width
            kind: "info"
            visible: root.infoBannerText.length > 0
            text: root.infoBannerText
        }

        ImportDropCard {
            id: userShadersCard

            objectName: "userShadersImportCard"
            width: parent.width
            headerText: PlacementI18n.i18n("User shaders")
            searchAnchor: "userShaders"
            description: root.userShadersDescription
            idleText: root.dropZoneIdleText
            hoverText: root.dropZoneHoverText
            idleIcon: "folder"
            hoverIcon: "download"
            importFn: url => root.bridge ? root.bridge.installShaderPack(url) : false
            openFolderFn: root.bridge ? () => root.bridge.openUserShaderDirectory() : null
            openFolderAccessibleName: PlacementI18n.i18n("Open user shader directory")
            successTextFn: name => PlacementI18n.i18nc("@info shader install success", "Installed shader pack “%1”.", name)
            failureTextFn: name => PlacementI18n.i18nc("@info shader install failure", "Could not install “%1”. The folder must contain a metadata.json and not collide with an existing pack.", name)

            Component.onCompleted: root.registerSearchAnchor(searchAnchor, userShadersCard)
            Component.onDestruction: root.unregisterSearchAnchor(searchAnchor, userShadersCard)
        }

        // ── Search, Filter, Group & Sort toolbar ────────────────────────
        Column {
            width: parent.width
            spacing: Metrics.space8

            Item {
                width: parent.width
                height: Math.max(searchField.implicitHeight, filterButton.implicitHeight)

                SearchField {
                    id: searchField

                    objectName: "shaderBrowserSearchField"
                    anchors.left: parent.left
                    anchors.right: filterButton.left
                    anchors.rightMargin: Metrics.gap
                    anchors.verticalCenter: parent.verticalCenter
                    placeholderText: PlacementI18n.i18nc("@info:placeholder shader search", "Search shaders…")
                    Accessible.name: PlacementI18n.i18n("Search shaders")
                    onTextChanged: searchDebounce.restart()
                }

                PushButton {
                    id: filterButton

                    objectName: "shaderBrowserFilterButton"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    highlighted: root._hasActiveFilters
                    icon.name: "filter"
                    text: root._hasActiveFilters ? PlacementI18n.i18nc("@action:button", "Filter (%1)", root._excludedFilters.length) : PlacementI18n.i18nc("@action:button", "Filter")
                    Accessible.name: root._hasActiveFilters ? PlacementI18n.i18nc("@action:button", "Filter (active)") : PlacementI18n.i18nc("@action:button", "Filter")
                    onClicked: {
                        if (filterPopup.opened)
                            filterPopup.close();
                        else
                            filterPopup.open();
                    }

                    T.Popup {
                        id: filterPopup

                        objectName: "shaderBrowserFilterPopup"
                        parent: filterButton
                        x: Math.max(-filterButton.x + Metrics.space8, filterButton.width - width)
                        y: filterButton.height + Metrics.space4
                        width: 240
                        height: Math.min(filterMenuColumn.implicitHeight + 2 * Metrics.space12, 360)
                        padding: Metrics.space12
                        margins: Metrics.space8
                        modal: false
                        focus: true
                        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent
                        onVisibleChanged: PlacementWindow.holdHistoryInput(root, filterPopup, visible)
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
                                    text: PlacementI18n.i18nc("@title:menu", "Filter Shaders")
                                    textFormat: Text.PlainText
                                    color: Theme.muted
                                    font.family: Metrics.fontUi
                                    font.pixelSize: Metrics.textCaption
                                    font.weight: Metrics.weightStrong
                                }

                                Repeater {
                                    model: root._filterSourceOptions

                                    Style.CheckBox {
                                        id: srcCheck

                                        required property var modelData

                                        objectName: "filterOption_" + modelData.key
                                        width: parent.width
                                        text: modelData.label
                                        onToggled: root._setFilterIncluded(modelData.key, checked)

                                        Binding {
                                            target: srcCheck
                                            property: "checked"
                                            value: !root._isFilterExcluded(srcCheck.modelData.key)
                                            restoreMode: Binding.RestoreNone
                                        }
                                    }
                                }

                                Rectangle {
                                    width: parent.width
                                    height: Metrics.lineWidth
                                    color: Theme.line
                                    visible: root._hasTypeAxis
                                }

                                Repeater {
                                    model: root._hasTypeAxis ? root._allTypes : []

                                    Style.CheckBox {
                                        id: typeCheck

                                        required property var modelData

                                        objectName: "filterOption_type:" + modelData.key
                                        width: parent.width
                                        text: PlacementI18n.i18nc("@option:check filter item with item count", "%1 (%2)", modelData.label, modelData.count)
                                        onToggled: root._setFilterIncluded("type:" + modelData.key, checked)

                                        Binding {
                                            target: typeCheck
                                            property: "checked"
                                            value: !root._isFilterExcluded("type:" + typeCheck.modelData.key)
                                            restoreMode: Binding.RestoreNone
                                        }
                                    }
                                }

                                Rectangle {
                                    width: parent.width
                                    height: Metrics.lineWidth
                                    color: Theme.line
                                    visible: root._allCategories.length > 0
                                }

                                Repeater {
                                    model: root._allCategories

                                    Style.CheckBox {
                                        id: catCheck

                                        required property var modelData

                                        objectName: "filterOption_cat:" + modelData.name
                                        width: parent.width
                                        text: PlacementI18n.i18nc("@option:check filter item with item count", "%1 (%2)", modelData.name, modelData.count)
                                        onToggled: root._setFilterIncluded("cat:" + modelData.name, checked)

                                        Binding {
                                            target: catCheck
                                            property: "checked"
                                            value: !root._isFilterExcluded("cat:" + catCheck.modelData.name)
                                            restoreMode: Binding.RestoreNone
                                        }
                                    }
                                }

                                Rectangle {
                                    width: parent.width
                                    height: Metrics.lineWidth
                                    color: Theme.line
                                }

                                PushButton {
                                    objectName: "resetShaderFiltersButton"
                                    width: parent.width
                                    flat: true
                                    icon.name: "restart"
                                    text: PlacementI18n.i18nc("@action reset all filter checkboxes", "Reset Filters")
                                    enabled: root._hasActiveFilters
                                    onClicked: {
                                        root._excludedFilters = [];
                                        filterPopup.close();
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ── Group / sort controls ───────────────────────────────────
            Flow {
                width: parent.width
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

                        objectName: "shaderBrowserGroupCombo"
                        width: 140
                        model: root._groupOptions.map(o => o.label)
                        Accessible.name: PlacementI18n.i18n("Group by")
                        onModelChanged: {
                            if (!popup.visible && count > 0)
                                currentIndex = root.groupByIndex;
                        }
                        onActivated: index => {
                            if (index < 0 || index >= root._groupOptions.length)
                                return;
                            root._preferredGroupId = root._groupOptions[index].id;
                            root._savePrefs();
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

                        objectName: "shaderBrowserSortCombo"
                        width: 140
                        model: root._sortOptions.map(o => o.label)
                        Accessible.name: PlacementI18n.i18n("Sort by")
                        onModelChanged: {
                            if (!popup.visible && count > 0)
                                currentIndex = root.sortByIndex;
                        }
                        onActivated: index => {
                            if (index < 0 || index >= root._sortOptions.length)
                                return;
                            root._preferredSortId = root._sortOptions[index].id;
                            root._savePrefs();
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

                        objectName: "shaderBrowserSortDirButton"
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: root.sortAscending ? "arrowUp" : "arrowDown"
                        text: root.sortAscending ? PlacementI18n.i18n("Sort ascending") : PlacementI18n.i18n("Sort descending")
                        onClicked: {
                            root.sortAscending = !root.sortAscending;
                            root._savePrefs();
                        }

                        Style.ToolTip {
                            visible: sortDirButton.hovered
                            text: root.sortAscending ? PlacementI18n.i18n("Ascending") : PlacementI18n.i18n("Descending")
                            delay: 500
                        }
                    }
                }
            }
        }

        // ── Empty states ────────────────────────────────────────────────
        EmptyState {
            objectName: "emptyCatalogueState"
            width: parent.width
            visible: root.effectList.length === 0
            iconName: "package"
            text: root.emptyCatalogueText
        }

        EmptyState {
            objectName: "emptyFilterState"
            width: parent.width
            visible: root.effectList.length > 0 && root._filteredEffects.length === 0
            iconName: "filter"
            text: PlacementI18n.i18n("No shaders match the current filter")

            PushButton {
                objectName: "clearFilterEmptyStateButton"
                flat: true
                icon.name: "restart"
                text: PlacementI18n.i18n("Clear filters")
                onClicked: root._clearAllFilters()
            }
        }

        // ── Grouped shader catalog ──────────────────────────────────────
        Repeater {
            model: root._displayGroups

            delegate: Column {
                id: groupContainer

                required property var modelData
                property bool expanded: true
                readonly property bool hasHeader: modelData.label.length > 0
                readonly property int itemCount: modelData.items ? modelData.items.length : 0

                objectName: hasHeader ? ("shaderGroup_" + modelData.label) : "shaderGroup_ungrouped"
                width: content.width
                spacing: Metrics.space8

                // Section header (hidden for "None" grouping).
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
                            text: groupContainer.itemCount === 1 ? PlacementI18n.i18n("1 shader") : PlacementI18n.i18n("%1 shaders", groupContainer.itemCount)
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
                    id: shaderFlow

                    readonly property real _minCardWidth: 240
                    readonly property int _columns: Math.max(1, Math.floor((width + spacing) / (_minCardWidth + spacing)))
                    readonly property real _cardWidth: Math.floor((width - spacing * (_columns - 1)) / _columns)

                    width: parent.width
                    visible: !groupContainer.hasHeader || groupContainer.expanded
                    spacing: Metrics.gap

                    Repeater {
                        model: groupContainer.modelData.items

                        delegate: ShaderBrowserCard {
                            id: browserCard

                            required property var modelData

                            width: shaderFlow._cardWidth
                            effect: modelData
                            bridge: root.bridge
                            usagesRev: root._usagesRev
                            usageChipTextFn: root.usageChipTextFn
                            usageCountFn: root.usageCountFn
                            typeBadgeFn: e => root._hasTypeAxis ? root._typeBadgeLabel(e) : ""
                            onShowDetails: e => {
                                detailDialog.effect = e;
                                detailDialog.focusReturnItem = browserCard;
                                detailDialog.open();
                            }
                        }
                    }
                }
            }
        }
    }

    Settings {
        id: prefs

        category: root.settingsCategory
        property string groupId: "category"
        property string sortId: "name"
        property bool sortAscending: true
    }

    Component.onCompleted: {
        root._preferredGroupId = prefs.groupId;
        root._preferredSortId = prefs.sortId;
        root.sortAscending = prefs.sortAscending;
    }

    ShaderBrowserDetailDialog {
        id: detailDialog

        overlayParent: root._overlay ?? root
        hostItem: root
        bridge: root.bridge
        presets: root.presets
        pointerPresets: root.pointerPresets
        usagesRev: root._usagesRev
        usageHeaderTextFn: root.usageHeaderTextFn
        usageCountFn: root.usageCountFn
    }
}
