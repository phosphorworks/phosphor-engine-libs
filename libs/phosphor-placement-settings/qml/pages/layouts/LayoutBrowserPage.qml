// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import "../../js/ExportFileName.js" as ExportFileName
import "../../js/GroupSortLogic.js" as Core
import "../../js/LayoutFilterLogic.js" as Logic
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Shared layout/algorithm/template library browser.
 *
 * The body of the per-mode library pages: Snapping → Layouts, Tiling →
 * Library, and Scrolling → Templates each instantiate this with their
 * fixed `viewMode`. Uses the standardized card-container pattern (see
 * ShaderBrowserPage / RulesPage): a SettingsFlickable root whose content is
 * the import card, the search row, the filter/group/sort bar, and one
 * collapsible SettingsCard per group, each hosting a responsive Flow of
 * LayoutGridDelegate cards. Rooting on
 * SettingsFlickable + per-layout reveal anchors (LayoutGridDelegate registers
 * "layout:<id>") gives the page global-search reveal + deep-linking parity with
 * the other listing pages.
 */
SettingsFlickable {
    id: root

    // Capture the context property so child components can access it via root.settingsBridge
    readonly property var settingsBridge: PlacementContext.settings
    // The page object (a ConfigPage with no settings) and its parts: the
    // layout list, the actions on the stores, the algorithm list, the order
    // of this page's mode, the per-monitor scope and the edit actions that
    // the layout context menu uses, and the live screen states. The
    // composition gives every layout page all seven parts.
    required property QtObject controller
    required property ApplicationController settingsApp
    readonly property QtObject catalog: controller.parts.catalog
    readonly property QtObject library: controller.parts.library
    readonly property QtObject algorithms: controller.parts.algorithms
    readonly property QtObject order: controller.parts.order
    readonly property QtObject scope: controller.parts.scope
    readonly property QtObject edits: controller.parts.edits
    readonly property QtObject assignments: controller.parts.assignments
    // The cards of this page in use on a screen, each with the labels of its
    // screens: built once for each change of the screen states or the screen
    // list, and read by every card through inUseScreens().
    // The binding reads disableListsRevision so it runs again when a list of
    // the monitors, desktops or activities where placement is off changes.
    readonly property var _inUseByCard: {
        if (!root.assignments || !root.scope)
            return {};
        void root.assignments.disableListsRevision;
        return root.assignments.layoutsInUse(root.assignments.screenStates, root.viewMode, root.scope.screens);
    }
    // The layout context menu of the window of this page, shared with the
    // other layout pages of the window (LayoutMenus).
    readonly property QtObject _contextMenu: root.Window.window ? LayoutMenus.contextMenu(root.Window.window, root.library, root.scope, root.edits) : null
    // Minimum card size. The grid fits as many columns as minCardWidth allows
    // and stretches the cards to fill the row; each card's height then scales
    // with its stretched width at the cardHeight:minCardWidth ratio, so these
    // two set the minimum size AND the fixed aspect of every card.
    readonly property real cardHeight: Kirigami.Units.gridUnit * 12
    readonly property real minCardWidth: Kirigami.Units.gridUnit * 14
    // View mode: 0 = Snapping Layouts, 1 = Auto Tile Algorithms,
    // 2 = Scrolling Templates. Fixed for the page instance's lifetime,
    // because each hosting page passes its own constant.
    required property int viewMode
    // Selected layout id (tracked across group cards).
    property string selectedLayoutId: ""
    // Grouped, filtered, sorted layouts, as `[{ label, items: [...] }]` from
    // GroupSortLogic.finalizeGroups (Core). Rebuilt by rebuildModel().
    property var groupsModel: []

    // Capability group definitions for tiling view. Hoisted to avoid
    // recreating on every rebuildModel() call. NOTE: items matching multiple
    // capabilities appear in multiple groups; the same card is highlighted in
    // both sections simultaneously.
    readonly property var tilingCapabilityGroups: [
        {
            "key": "masterCount",
            "label": PlacementI18n.i18n("Master Count"),
            "order": 0,
            "test": a => {
                return a.supportsMasterCount === true;
            }
        },
        {
            "key": "splitRatio",
            "label": PlacementI18n.i18n("Split Ratio"),
            "order": 1,
            "test": a => {
                return a.supportsSplitRatio === true;
            }
        },
        {
            "key": "overlapping",
            "label": PlacementI18n.i18n("Overlapping Zones"),
            "order": 2,
            "test": a => {
                return a.producesOverlappingZones === true;
            }
        },
        {
            "key": "persistent",
            "label": PlacementI18n.i18n("Persistent (Memory)"),
            "order": 3,
            "test": a => {
                return a.supportsMemory === true;
            }
        },
        {
            "key": "customParams",
            "label": PlacementI18n.i18n("Custom Parameters"),
            "order": 4,
            "test": a => {
                return a.supportsCustomParams === true;
            }
        },
        {
            "key": "reflowsOnResize",
            "label": PlacementI18n.i18n("Reflows"),
            "order": 5,
            "test": a => {
                return a.reflowsOnResize === true;
            }
        },
        {
            "key": "scriptState",
            "label": PlacementI18n.i18n("Script State"),
            "order": 6,
            "test": a => {
                return a.supportsScriptState === true;
            }
        },
        {
            "key": "singleWindow",
            "label": PlacementI18n.i18n("Single Window"),
            "order": 7,
            "test": a => {
                return a.supportsSingleWindow === true;
            }
        },
        {
            "key": "reflowsOnFocus",
            "label": PlacementI18n.i18n("Follows Focus"),
            "order": 8,
            "test": a => {
                return a.reflowsOnFocus === true;
            }
        }
    ]

    // Qt's FileDialog returns selectedFile as a percent-encoded QUrl.
    // A folder named "My Layouts" comes back as
    // file:///home/user/My%20Layouts. Delegate to FileUrl.toLocalFile()
    // (which calls QUrl::toLocalFile()) so percent-
    // decoding, embedded query/fragment, and non-trivial schemes are
    // all handled by Qt's canonical path.
    function filePathFromUrl(url) {
        return FileUrl.toLocalFile(url);
    }

    // Seed "<display name>.<suffix>" into a save dialog so an export does
    // not open with an empty filename the user has to type from scratch.
    // The sanitizing is shared with the Profiles page (ExportFileName.js).
    function exportFileName(layoutId, suffix) {
        const all = root.catalog.layouts || [];
        let name = "";
        for (let i = 0; i < all.length; i++) {
            if (String(all[i].id) === String(layoutId)) {
                name = all[i].displayName || "";
                break;
            }
        }
        return ExportFileName.forDisplayName(name, suffix, "export");
    }

    function rebuildModel() {
        // Hold the current height across the delegate teardown the model swap
        // below causes, or the page snaps to the top whenever a layout is
        // edited while scrolled down.
        root.holdContentHeight();
        let allLayouts = root.catalog.layouts;
        let filtered = [];
        for (let i = 0; i < allLayouts.length; i++) {
            let isAutotile = allLayouts[i].isAutotile === true;
            let isTemplate = allLayouts[i].isScrollingTemplate === true;
            if (root.viewMode === 0 && !isAutotile && !isTemplate)
                filtered.push(allLayouts[i]);
            else if (root.viewMode === 1 && isAutotile)
                filtered.push(allLayouts[i]);
            else if (root.viewMode === 2 && isTemplate)
                filtered.push(allLayouts[i]);
        }
        let search = filterBar.filterText.toLowerCase();
        if (root.viewMode === 2) {
            filtered = filtered.filter(item => (item.isSystem === true ? filterBar.showBuiltInTemplates : filterBar.showUserTemplates));
            if (search.length > 0)
                filtered = filtered.filter(item => (item.displayName || "").toLowerCase().includes(search) || (item.description || "").toLowerCase().includes(search));
        } else if (root.viewMode === 0)
            filtered = Logic.applySnappingFilters(filtered, search, filterBar);
        else
            filtered = Logic.applyTilingFilters(filtered, search, filterBar);
        let groups = root.buildGroups(filtered, filterBar.groupByIndex);
        // The priority order stores ids in each mode's own namespace: snapping
        // layouts and scrolling templates by bare UUID (matches the cards),
        // tiling algorithms by bare algorithm id ("bsp"). The tiling cards are
        // keyed "autotile:<id>", so prefix the tiling order to the card
        // namespace before matching, or the Priority sort silently no-ops for
        // the tiling view.
        // Template sort indexes deliberately alias the shared comparators:
        // 0 = Name, 1 = zoneCount (a template's width count), 2 = Priority.
        let customOrder = root.viewMode === 1 ? root.order.effectiveOrder().map(id => "autotile:" + id) : root.order.effectiveOrder();
        Logic.sortItems(groups, filterBar.sortByIndex, filterBar.sortAscending, customOrder);
        // "None" is the one grouping that should still show its (single) card
        // header, because the user wants the title + count even with no grouping. Every
        // other grouping keeps the legacy "drop the header when it collapses to a
        // single group" behavior (a lone "Built-in" card needs no redundant
        // header).
        let isNoneGroup = root.viewMode === 2 ? filterBar.groupByIndex === filterBar.groupTemplateNone : (root.viewMode === 0 ? filterBar.groupByIndex === filterBar.groupSnappingNone : filterBar.groupByIndex === filterBar.groupTilingNone);
        root.groupsModel = Core.finalizeGroups(groups, isNoneGroup);
    }

    function selectDefaultLayout(mode) {
        let defaultId;
        if (mode === 2) {
            defaultId = root.settingsBridge.defaultScrollingTemplate;
        } else if (mode === 1) {
            const algo = root.settingsBridge.defaultAutotileAlgorithm;
            // Empty algo would produce a truthy "autotile:" sentinel that
            // sails through the `if (defaultId)` guard below and selects a
            // nonsense layout id. Treat empty algo as "no default".
            defaultId = algo.length > 0 ? ("autotile:" + algo) : "";
        } else {
            defaultId = root.settingsBridge.defaultLayoutId;
        }
        // The card a screen runs comes first, so the page opens on what is in
        // use rather than on a card that only sorts first.
        const inUseId = root._firstCardId(mode, id => root.inUseScreens(id).length > 0);
        if (inUseId) {
            root.selectedLayoutId = inUseId;
            return;
        }
        // A configured default only wins when its card is actually in the
        // rebuilt view: a default hidden by the persisted filter state (or
        // deleted) would otherwise leave no card highlighted and a dead
        // Return key. That is the exact failure the fallback below exists to
        // prevent.
        if (defaultId && root._ownsLayoutId(defaultId)) {
            root.selectedLayoutId = defaultId;
            return;
        }
        // Fall back to the first available layout id in the current view.
        // Without this, a fresh install with no default set leaves no card
        // highlighted and the keyboard-driven edit shortcut (Return) silently
        // does nothing.
        const firstId = root._firstCardId(mode, () => true);
        if (firstId)
            root.selectedLayoutId = firstId;
    }

    // The labels of the screens that run card @p layoutId of this page, as
    // one list of the current locale. Empty when no screen runs it, and while
    // the daemon has not answered.
    function inUseScreens(layoutId: string): string {
        if (!root.assignments)
            return "";

        return root._inUseByCard[root.assignments.inUseKey(layoutId)] || "";
    }

    // The id of the first card of mode @p mode in the rebuilt view for which
    // @p accept is true, or "". Walks the rebuilt groups so it honors the
    // current filter state, and splits snap from autotile cards so the
    // autotile mode does not select a bare snap layout.
    function _firstCardId(mode, accept): string {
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

    // Empty-string layoutId is treated as "no-op, keep current selection" so
    // the post-add Qt.callLater path can pass through unrejected when the
    // newly-added layout has no id yet.
    function selectLayoutById(layoutId) {
        if (layoutId)
            root.selectedLayoutId = layoutId;
    }

    // Grouping. Kept in QML because group labels require i18n/i18np.
    function buildGroups(filtered, groupIdx) {
        if (root.viewMode === 2) {
            if (groupIdx === filterBar.groupTemplateSource)
                // Built-in first, matching the snapping and tiling Source
                // groupings and the filter menu's own entry order.
                return Core.groupByBoolKey(filtered, item => {
                    return item.isSystem === true;
                }, "builtin", PlacementI18n.i18n("Built-in"), "user", PlacementI18n.i18n("Your Templates"));
            return Core.ungrouped(filtered, PlacementI18n.i18n("All templates"));
        }
        if (root.viewMode === 1) {
            if (groupIdx === filterBar.groupCapability)
                return Logic.groupByCapability(filtered, root.tilingCapabilityGroups, PlacementI18n.i18n("Other"));
            else if (groupIdx === filterBar.groupTilingSource)
                return Core.groupByBoolKey(filtered, item => {
                    return Logic.isBuiltIn(item);
                }, "builtin", PlacementI18n.i18n("Built-in"), "user", PlacementI18n.i18n("User Scripts"));
            else if (groupIdx === filterBar.groupTilingVisibility)
                return Core.groupByBoolKey(filtered, item => {
                    return item.hiddenFromSelector !== true;
                }, "visible", PlacementI18n.i18n("Visible"), "hidden", PlacementI18n.i18n("Hidden"));
            return Core.ungrouped(filtered, PlacementI18n.i18n("All algorithms"));
        }
        // Snapping grouping
        if (groupIdx === filterBar.groupAspectRatio)
            return Logic.groupByAspectRatio(filtered);
        else if (groupIdx === filterBar.groupZoneCount)
            return Logic.groupByZoneCount(filtered, count => {
                return PlacementI18n.i18np("%n zone", "%n zones", count);
            }, PlacementI18n.i18n("Unknown"));
        else if (groupIdx === filterBar.groupAutoManual)
            return Core.groupByBoolKey(filtered, item => {
                return item.autoAssign === true;
            }, "auto", PlacementI18n.i18n("Auto"), "manual", PlacementI18n.i18n("Manual"));
        else if (groupIdx === filterBar.groupSource)
            return Core.groupByBoolKey(filtered, item => {
                return Logic.isBuiltIn(item);
            }, "builtin", PlacementI18n.i18n("Built-in"), "user", PlacementI18n.i18n("User Layouts"));
        else if (groupIdx === filterBar.groupVisibility)
            return Core.groupByBoolKey(filtered, item => {
                return item.hiddenFromSelector !== true;
            }, "visible", PlacementI18n.i18n("Visible"), "hidden", PlacementI18n.i18n("Hidden"));
        return Core.ungrouped(filtered, PlacementI18n.i18n("All layouts"));
    }

    // `naturalContentHeight`, not `contentHeight`: rebuildModel() swaps the
    // whole group model, which tears every card down for a few frames. See the
    // model-swap scroll guard in SettingsFlickable.
    naturalContentHeight: content.implicitHeight
    clip: true

    Component.onCompleted: {
        rebuildModel();
        selectDefaultLayout(root.viewMode);
    }

    // Whether this instance's current group model contains the card for
    // `layoutId`. The three per-mode library pages stay alive together once
    // visited (PageHost keeps built pages cached), so every cross-page signal
    // handler below must decide whether THIS instance owns the item. The id
    // alone cannot say for the UUID-shaped families (snapping layouts and
    // templates share the namespace), but the rebuilt model can.
    // The viewMode an item's family belongs to, derived from the same flags
    // rebuildModel and the context menu branch on.
    function _familyViewMode(isAutotile, isTemplate) {
        return isAutotile ? 1 : (isTemplate ? 2 : 0);
    }

    function _ownsLayoutId(layoutId) {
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

    Connections {
        function onLayoutsChanged() {
            // Deliberately ungated: hidden sibling instances rebuild too.
            // Nothing re-runs this when a cached page becomes current again,
            // so gating on visibility would show a stale list on revisit.
            root.rebuildModel();
        }

        target: root.catalog
    }

    Connections {
        function onLayoutAdded(layoutId) {
            Qt.callLater(() => {
                // Only the instance whose view actually shows the new card may
                // take the selection. The other library pages hear the same
                // signal, and stealing their selection would point it at an id
                // no card there carries. When the list actually changed,
                // layoutsChanged has already rebuilt the model before this
                // deferred call runs; an identical-payload reload skips the
                // rebuild, but then the row was already present. A card the
                // current filter or search hides is skipped on purpose: a
                // selection no visible card carries is the state this guard
                // exists to avoid.
                if (root._ownsLayoutId(layoutId))
                    root.selectLayoutById(layoutId);
            });
        }

        target: root.library
    }

    ColumnLayout {
        id: content

        width: parent.width
        // Uniform large spacing between the toolbar, filter bar, and group cards.
        // It matches the ShaderBrowserPage / RulesPage content rhythm so the
        // filter-row → first-section gap lines up with the other listing pages.
        spacing: Kirigami.Units.largeSpacing

        // ─── Import / Open Folder card (shader-style, drop-zone) ───
        LayoutManageCard {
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
        }

        // ─── Search row (search + filter + New) ────────────
        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Kirigami.SearchField {
                id: searchField

                Layout.fillWidth: true
                placeholderText: root.viewMode === 2 ? PlacementI18n.i18n("Search templates…") : (root.viewMode === 0 ? PlacementI18n.i18n("Search layouts…") : PlacementI18n.i18n("Search algorithms…"))
                onTextChanged: filterBar.setSearchText(text)

                Connections {
                    function onSearchCleared() {
                        if (searchField.text.length > 0)
                            searchField.text = "";
                    }

                    target: filterBar
                }
            }

            ToolButton {
                icon.name: "view-filter"
                // Active state is binding-driven, not a user toggle, so checkable is omitted.
                checked: filterBar.hasActiveFilters
                onClicked: filterBar.popupFilterMenu()
                Accessible.name: filterBar.hasActiveFilters ? PlacementI18n.i18nc("@action:button", "Filter (active)") : PlacementI18n.i18nc("@action:button", "Filter")
                ToolTip.visible: hovered
                ToolTip.delay: Kirigami.Units.toolTipDelay
                ToolTip.text: filterBar.hasActiveFilters ? PlacementI18n.i18nc("@info:tooltip", "Filters active. Click to change") : PlacementI18n.i18nc("@info:tooltip", "Filter")
            }

            Button {
                text: root.viewMode === 2 ? PlacementI18n.i18n("New Template") : (root.viewMode === 0 ? PlacementI18n.i18n("New Layout") : PlacementI18n.i18n("New Algorithm"))
                icon.name: "list-add"
                onClicked: {
                    if (root.viewMode === 2)
                        root.library.editTemplate("");
                    else if (root.viewMode === 0)
                        newLayoutDialog.open();
                    else
                        newAlgorithmDialog.open();
                }
            }
        }

        // ─── Group / Sort row ────────────────────
        LayoutFilterBar {
            id: filterBar

            Layout.fillWidth: true
            viewMode: root.viewMode
            order: root.order
            onFilterSettingsChanged: root.rebuildModel()
        }

        // ─── Empty state ───────────────────────────────────────────────────
        Kirigami.PlaceholderMessage {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.gridUnit * 2
            visible: root.groupsModel.length === 0
            icon.name: "view-grid-symbolic"
            text: {
                if (root.viewMode === 2)
                    return filterBar.hasActiveFilters ? PlacementI18n.i18n("No matching templates") : PlacementI18n.i18n("No scrolling templates available");
                if (filterBar.hasActiveFilters)
                    return root.viewMode === 1 ? PlacementI18n.i18n("No matching algorithms") : PlacementI18n.i18n("No matching layouts");

                return root.viewMode === 1 ? PlacementI18n.i18n("No autotile algorithms available") : PlacementI18n.i18n("No layouts available");
            }
            explanation: {
                if (filterBar.hasActiveFilters) {
                    let hints = [];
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
                // Importing a template goes through this app's own store, but
                // CREATING one launches the editor through the daemon, so the
                // empty state names the daemon like its sibling arms do.
                if (root.viewMode === 2)
                    return PlacementI18n.i18n("Start the daemon to create a template, or import one");
                // An empty tiling list means the same thing it means for
                // snapping: nothing has been loaded yet (the bundled algorithms
                // arrive with the daemon's layout list).
                return root.viewMode === 1 ? PlacementI18n.i18n("Start the daemon or add a tiling algorithm") : PlacementI18n.i18n("Start the daemon or create a new layout");
            }

            helpfulAction: Kirigami.Action {
                visible: filterBar.hasActiveFilters
                text: PlacementI18n.i18n("Reset Filters")
                icon.name: "edit-reset"
                onTriggered: filterBar.resetFilters()
            }
        }

        // ─── Grouped layout cards ──────────────────────────────────────────
        // One collapsible SettingsCard per group, each hosting a responsive
        // Flow of layout cards. This is the same grouped-catalog treatment as the
        // shader listing page. Groups with no label (ungrouped) render a
        // single header-less card.
        Repeater {
            model: root.groupsModel

            delegate: SettingsCard {
                id: groupCard

                required property var modelData

                Layout.fillWidth: true
                headerText: modelData.label
                headerTrailingText: root.viewMode === 2 ? PlacementI18n.i18np("%n template", "%n templates", modelData.items.length) : (root.viewMode === 1 ? PlacementI18n.i18np("%n algorithm", "%n algorithms", modelData.items.length) : PlacementI18n.i18np("%n layout", "%n layouts", modelData.items.length))
                // Only labeled groups get a collapse affordance. A header-less
                // ungrouped card has nothing to click to toggle.
                collapsible: modelData.label.length > 0

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    Flow {
                        id: cardFlow

                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.largeSpacing
                        Layout.rightMargin: Kirigami.Units.largeSpacing
                        spacing: Kirigami.Units.smallSpacing

                        // Responsive columns: fit as many cards as the minimum
                        // card width allows, then stretch each to fill the row
                        // evenly so there's no dead gap on the right edge.
                        // The width must be floored: a fractional card width
                        // accumulates float error in Flow's x positions, and a
                        // sub-pixel overshoot wraps the last card of every row,
                        // leaving a full empty slot on the right.
                        readonly property int _columns: Math.max(1, Math.floor((width + spacing) / (root.minCardWidth + spacing)))
                        readonly property real _cardWidth: Math.floor((width - spacing * (_columns - 1)) / _columns)

                        Repeater {
                            model: groupCard.modelData.items

                            LayoutGridDelegate {
                                appSettings: root.settingsBridge
                                library: root.library
                                cellWidth: cardFlow._cardWidth
                                // Height tracks the stretched width so cards keep
                                // the same proportions at every window size and
                                // the fit-sized preview grows with them, instead
                                // of a fixed height capping the preview no matter
                                // how wide the card gets.
                                cellHeight: cardFlow._cardWidth * (root.cardHeight / root.minCardWidth)
                                viewMode: root.viewMode
                                isSelected: String(modelData.id) === root.selectedLayoutId
                                inUseScreens: root.inUseScreens(String(modelData.id))
                                // Without a menu (the page is not in a window yet),
                                // suppress the right-button mask so a missing menu
                                // does not pretend to exist.
                                contextMenuEnabled: root._contextMenu !== null
                                onSelected: {
                                    root.selectedLayoutId = String(modelData.id);
                                }
                                onActivated: layoutId => {
                                    if (root.viewMode === 2)
                                        root.library.editTemplate(layoutId);
                                    else
                                        root.library.editLayout(layoutId);
                                }
                                onDeleteRequested: layout => {
                                    deleteConfirmDialog.layoutToDelete = layout;
                                    deleteConfirmDialog.open();
                                }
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
    }

    // Import file dialog
    FileDialog {
        id: importDialog

        title: PlacementI18n.i18n("Import Layout")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            root.library.importLayout(root.filePathFromUrl(selectedFile));
        }
    }

    // Export file dialog
    FileDialog {
        id: exportDialog

        property string layoutId: ""

        title: PlacementI18n.i18n("Export Layout")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)")]
        defaultSuffix: "json"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            root.library.exportLayout(exportDialog.layoutId, root.filePathFromUrl(selectedFile));
        }
    }

    // Algorithm import dialog
    FileDialog {
        id: algorithmImportDialog

        title: PlacementI18n.i18n("Import Tiling Algorithm")
        nameFilters: [PlacementI18n.i18n("Luau files (*.luau)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            // Success only. A failure already toasts through
            // algorithmOperationFailed below, with the reason this could not
            // know, and reporting it here too gave the user two messages.
            if (root.library.importAlgorithm(root.filePathFromUrl(selectedFile)))
                PlacementWindow.showToast(root, PlacementI18n.i18n("Algorithm imported"));
        }
    }

    // Template import / export dialogs
    FileDialog {
        id: templateImportDialog

        title: PlacementI18n.i18n("Import Scrolling Template")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            root.library.importTemplate(root.filePathFromUrl(selectedFile));
        }
    }

    FileDialog {
        id: templateExportDialog

        property string templateId: ""

        title: PlacementI18n.i18n("Export Scrolling Template")
        nameFilters: [PlacementI18n.i18n("JSON files (*.json)")]
        defaultSuffix: "json"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            root.library.exportTemplate(templateExportDialog.templateId, root.filePathFromUrl(selectedFile));
        }
    }

    // The file dialog of an import source of the host. The source sets the
    // title and the filters before the dialog opens.
    FileDialog {
        id: sourceFileDialog

        property string sourceId

        fileMode: FileDialog.OpenFile
        onAccepted: {
            root.library.importLayoutsFromFile(sourceFileDialog.sourceId, root.filePathFromUrl(selectedFile));
        }
    }

    // The result of a layout import from a source, as a notification of the
    // window. The message already holds the count.
    Connections {
        function onLayoutImportFinished(count, message) {
            // A source import is snapping-only, and every live library instance
            // hears this signal. Each notification shows and is announced to
            // the screen reader, so only the snapping instance may report.
            if (root.viewMode !== 0)
                return;
            PlacementWindow.showToast(root, message);
        }

        target: root.library
    }

    // Connect the signals of the layout context menu to local dialogs. The
    // menu is shared by the window, and every live library instance hears its signals, so each
    // handler first checks the item's family against this instance's viewMode
    // (the same 0/1/2 split rebuildModel applies). Without the gate one menu
    // action opened the same dialog once per live instance, stacking three
    // FileDialogs or three modal editors the user had to dismiss one by one.
    Connections {
        function onDeleteRequested(layout) {
            if (root.viewMode !== root._familyViewMode(layout && layout.isAutotile === true, layout && layout.isScrollingTemplate === true))
                return;
            deleteConfirmDialog.layoutToDelete = layout;
            deleteConfirmDialog.open();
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
                // Template ids are UUID-shaped like layouts, so the menu
                // carries the kind rather than this page inferring it.
                templateExportDialog.templateId = layoutId;
                templateExportDialog.selectedFile = templateExportDialog.currentFolder + "/" + seededName;
                templateExportDialog.open();
            } else {
                exportDialog.layoutId = layoutId;
                exportDialog.selectedFile = exportDialog.currentFolder + "/" + seededName;
                exportDialog.open();
            }
        }

        enabled: root._contextMenu !== null
        target: root._contextMenu
    }

    // New Layout wizard dialog
    NewLayoutDialog {
        id: newLayoutDialog

        library: root.library
    }

    // New Algorithm wizard dialog
    NewAlgorithmDialog {
        id: newAlgorithmDialog

        library: root.library
        algorithms: root.algorithms
    }

    // Algorithm created/failed signals from C++ (fires after AlgorithmRegistry picks up the new file)
    Connections {
        function onAlgorithmCreated(algorithmId) {
            // Always rebuild so every live instance stays current; only the
            // tiling instance auto-selects. The guard used to distinguish the
            // old tabbed page's views and now distinguishes sibling instances,
            // which each carry their own selection.
            root.rebuildModel();
            if (root.viewMode === 1)
                root.selectedLayoutId = "autotile:" + algorithmId;
        }

        function onAlgorithmOperationFailed(reason) {
            // Only the tiling instance reports: every live library instance
            // hears this signal, and the "dialog is closed → toast" guard below
            // reads each instance's OWN wizard copy, so a sibling instance
            // would toast while the owning instance shows the error inline.
            // That is the double report the guard exists to prevent.
            if (root.viewMode !== 1)
                return;
            // Only show toast when the wizard dialog is closed. If the dialog
            // is open, it shows the error inline via its own Connections block.
            // The routing decision is deferred: create can emit this
            // synchronously for a created-but-degraded result and still return
            // true, and the wizard only close()s after that return. Checking
            // `opened` at emit time would see the dialog still open and swallow
            // the toast even though the dialog is about to close and take its
            // inline error with it. A plain validation failure keeps the dialog
            // open, so the deferred check still routes it inline.
            Qt.callLater(function () {
                if (!newAlgorithmDialog.opened)
                    PlacementWindow.showToast(root, reason);
            });
        }

        function onLayoutOperationFailed(reason) {
            // Gated on VISIBILITY, not on a fixed viewMode: unlike
            // algorithmOperationFailed this signal is emitted for all three
            // families (template import/export/save/delete/duplicate, plus
            // hide/auto-assign/aspect on layout and algorithm cards), so a
            // family gate would route a template failure to an instance that
            // may not even be built yet. Every emitting operation starts from
            // the page the user is on, so the current instance is the one
            // whose wizard the inline-vs-toast guard below should consult,
            // which is exactly the pre-split semantics. `visible` reads
            // EFFECTIVE visibility, so a cached hidden page (PageHost keeps
            // its Loader visible: isCurrent) bows out here. Failures emitted
            // while NO library page is current (save()'s assignment-apply
            // failure fires from any page) are reported by the composition
            // of the module, whose gate is the exact complement of this one.
            if (!root.visible)
                return;
            // Deferred for the same emit-before-close ordering as
            // onAlgorithmOperationFailed above.
            Qt.callLater(function () {
                if (!newLayoutDialog.opened)
                    PlacementWindow.showToast(root, reason);
            });
        }

        target: root.library
    }

    // Algorithm export file dialog
    FileDialog {
        id: algorithmExportDialog

        property string algorithmId: ""

        title: PlacementI18n.i18n("Export Algorithm")
        nameFilters: [PlacementI18n.i18n("Luau files (*.luau)")]
        defaultSuffix: "luau"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            root.library.exportAlgorithm(algorithmExportDialog.algorithmId, root.filePathFromUrl(selectedFile));
        }
    }

    // Delete confirmation dialog (handles both layouts and algorithms)
    Kirigami.PromptDialog {
        id: deleteConfirmDialog

        property var layoutToDelete: null
        readonly property bool isAlgorithm: layoutToDelete && layoutToDelete.isAutotile === true
        readonly property bool isTemplate: layoutToDelete && layoutToDelete.isScrollingTemplate === true

        title: isTemplate ? PlacementI18n.i18n("Delete Template") : (isAlgorithm ? PlacementI18n.i18n("Delete Algorithm") : PlacementI18n.i18n("Delete Layout"))
        subtitle: layoutToDelete ? PlacementI18n.i18n("Are you sure you want to delete “%1”?", layoutToDelete.displayName || "") : ""
        standardButtons: Kirigami.Dialog.NoButton
        onRejected: layoutToDelete = null
        onClosed: layoutToDelete = null
        customFooterActions: [
            Kirigami.Action {
                text: PlacementI18n.i18n("Delete")
                icon.name: "edit-delete"
                onTriggered: {
                    if (deleteConfirmDialog.layoutToDelete) {
                        if (deleteConfirmDialog.isTemplate) {
                            root.library.deleteTemplate(deleteConfirmDialog.layoutToDelete.id);
                        } else if (deleteConfirmDialog.isAlgorithm) {
                            let algoId = root.library.algorithmIdFromLayoutId(deleteConfirmDialog.layoutToDelete.id);
                            root.library.deleteAlgorithm(algoId);
                        } else {
                            root.library.deleteLayout(deleteConfirmDialog.layoutToDelete.id);
                        }
                        deleteConfirmDialog.layoutToDelete = null;
                    }
                    deleteConfirmDialog.close();
                }
            },
            Kirigami.Action {
                text: PlacementI18n.i18n("Cancel")
                icon.name: "dialog-cancel"
                onTriggered: deleteConfirmDialog.close()
            }
        ]
    }
}
