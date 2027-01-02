// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings as Settings
import org.phosphor.animation
import org.phosphor.control
import org.phosphor.placementsettings
import "../../js/MatchWireValue.js" as MatchWireValue

/**
 * @brief The unified Rules page in split-view list-detail layout.
 *
 * Left pane: priority-ordered rule list (highest precedence first, drag and
 * keyboard reorderable, live enable switch, search, All/Active/Included quick
 * filter, category filter menu, user vs built-in sections, and New rule).
 * Right pane: live inline editor for the selected user rule (or read-only
 * inspector with Duplicate for built-in rules). Narrow viewports (< 760 px)
 * switch cleanly between the list and detail panes with a Back button.
 */
Settings.SettingsFlickable {
    id: page

    /// The RuleController: the staged rules and their model. Its `parts` are
    /// the catalogs and helpers that the rule editor reads.
    required property QtObject controller
    required property ApplicationController settingsApp
    readonly property QtObject catalog: controller.parts.catalog
    readonly property QtObject scope: controller.parts.scope
    readonly property QtObject assignments: controller.parts.assignments
    readonly property QtObject workspaces: controller.parts.workspaces
    readonly property var ruleModel: controller.model

    /// True when the page width drops below the split-view threshold and the
    /// list and detail panes switch between single-column views.
    readonly property bool narrowLayout: page.width < 760
    /// In narrow mode, true while showing the detail pane instead of the list.
    property bool showingDetailInNarrow: false
    /// Currently selected rule UUID in the split view.
    property string selectedRuleId: ""
    /// Pending rule id / name for the delete confirmation dialog.
    property string _pendingDeleteId: ""
    property string _pendingDeleteName: ""
    /// Pending action when leaving a rule with an incomplete inline draft:
    /// `"select"`, `"back"`, `"duplicate"`, or `"add"`.
    property string _pendingDiscardAction: ""
    property string _pendingSwitchRuleId: ""
    property bool _pendingSwitchOpenDetail: false
    property string _pendingDuplicateRuleId: ""

    /// True while any modal owned by this page is open. Holds the window's
    /// back/forward navigation input for the full popup lifetime.
    readonly property bool anyModalOpen: addRuleWizard.visible || windowPickerDialog.visible || curveParamDialog.visible || forceSaveConfirm.visible || deleteRuleConfirm.visible || discardDraftConfirm.visible

    onAnyModalOpenChanged: {
        PlacementWindow.holdHistoryInput(page, page, anyModalOpen);
    }

    onVisibleChanged: {
        if (visible)
            page.assignments.scheduleRefresh();
    }

    Component.onCompleted: {
        page.assignments.scheduleRefresh();
        page.controller.setCurveLabelResolver(function (curve) {
            return CurvePresets.curveLabel(curve);
        });
        page._ensureSelection();
    }

    Component.onDestruction: {
        PlacementWindow.holdHistoryInput(page, page, false);
        page.controller.clearInvalidDraft();
        page.controller.setCurveLabelResolver(null);
    }

    // Composite editor settings surface threaded into the rule editor so the
    // picker components (LayoutComboBox, screen/activity/workspace/shader
    // pickers) all read the controller's injected parts.
    readonly property QtObject _editorAppSettings: QtObject {
        readonly property var layouts: page.catalog.layouts
        readonly property var activeLayoutMatchOptions: page.catalog.activeLayoutMatchOptions
        readonly property var screens: page.scope.screens
        readonly property var activities: page.catalog.activities
        readonly property int virtualDesktopCount: page.catalog.virtualDesktopCount
        readonly property var virtualDesktopNames: page.catalog.virtualDesktopNames
        readonly property bool workspacesAvailable: page.workspaces.available
        readonly property bool workspacesEnabled: PlacementContext.settings.workspacesEnabled
        readonly property bool workspacesActive: page.workspaces.active
        readonly property var namedWorkspaces: page.workspaces.named
        readonly property var namedEntryFields: page.workspaces.fields
        readonly property var animationPresets: page.controller.parts.animationPresets
        readonly property var overlayPresets: page.controller.parts.overlayPresets
        readonly property var surfacePresets: page.controller.parts.surfacePresets
        readonly property var animationsController: page.controller.parts.animations
        readonly property int animationDuration: PlacementContext.settings.animationDuration
        readonly property var overlaysPage: page.controller.parts.overlays
        readonly property var decorationPage: page.controller.parts.decorations
        readonly property var algorithmTuning: page.controller.parts.tuning
        readonly property var windowPicker: windowPickerDialog
        readonly property var curvePicker: curveParamDialog
        readonly property string defaultLayoutId: PlacementContext.settings.defaultLayoutId
        readonly property string defaultAutotileAlgorithm: PlacementContext.settings.defaultAutotileAlgorithm
        readonly property bool autoAssignAllLayouts: PlacementContext.settings.autoAssignAllLayouts === true
        readonly property color highlightColor: PlacementContext.settings.highlightColor
        readonly property color inactiveColor: PlacementContext.settings.inactiveColor
    }

    // ── Filter state ──
    property string searchText: ""
    property string quickFilter: "all"
    readonly property var excludedFilters: listPane.excludedFilters
    property string monitorFilter: ""
    readonly property var sectionDescriptors: page.controller.sections()

    property var matchFieldOptions: page.controller.matchFields()
    property var actionTypeOptions: page.controller.actionTypes()
    property int modelRevision: 0
    property int tilesRevision: 0

    readonly property var _rulesSnapshot: {
        void (page.modelRevision);
        return page.controller.rulesSnapshot();
    }

    readonly property var filteredRules: {
        var snapshot = page._rulesSnapshot;
        var search = page.searchText.toLowerCase();
        var excluded = page.excludedFilters || [];
        var quick = page.quickFilter;
        var out = [];
        for (var i = 0; i < snapshot.length; ++i) {
            var entry = snapshot[i];
            if (quick === "active" && entry.enabled !== true)
                continue;
            if (quick === "system" && entry.managed !== true)
                continue;
            if (excluded.indexOf(entry.section) >= 0)
                continue;
            if (excluded.indexOf(entry.managed === true ? "src:system" : "src:user") >= 0)
                continue;
            if (excluded.indexOf(entry.enabled === true ? "status:active" : "status:disabled") >= 0)
                continue;

            if (search.length > 0) {
                var hay = (entry.name + " " + entry.matchSummary + " " + entry.actionSummary).toLowerCase();
                if (hay.indexOf(search) < 0)
                    continue;
            }
            if (page.monitorFilter.length > 0) {
                var ids = entry.screenIds || [];
                var addressed = false;
                for (var s = 0; s < ids.length; ++s) {
                    if (MatchWireValue.same(ids[s], page.monitorFilter)) {
                        addressed = true;
                        break;
                    }
                }
                if (!addressed)
                    continue;
            }
            out.push(entry);
        }
        out.sort(function (a, b) {
            return (b.priority || 0) - (a.priority || 0);
        });
        return out;
    }

    readonly property var _selectedEntry: {
        const list = page._rulesSnapshot;
        for (let i = 0; i < list.length; ++i) {
            if (list[i] && String(list[i].ruleId || "") === page.selectedRuleId)
                return list[i];
        }
        return null;
    }

    readonly property var _summaryRoles: [RuleModel.SectionRole, RuleModel.MatchSummaryRole, RuleModel.ActionSummaryRole, RuleModel.ScreenIdsRole, RuleModel.ConditionCountRole, RuleModel.ActionCountRole, RuleModel.IsCompositeRole, RuleModel.ValidationIssueCountRole, RuleModel.InertAnimationActionCountRole, RuleModel.PriorityRole]

    function _commitSelection(ruleId: string, openDetailInNarrow: bool): void {
        page.controller.clearInvalidDraft();
        page.selectedRuleId = ruleId;
        detailPane.loadRule(ruleId);
        if (openDetailInNarrow && page.narrowLayout)
            page.showingDetailInNarrow = ruleId.length > 0;
    }

    /// Select @p ruleId in the detail pane without dirtying RuleController.
    /// If the current rule holds an incomplete inline draft, asks before
    /// discarding it.
    function selectRule(ruleId: string, openDetailInNarrow: bool): void {
        if (ruleId === page.selectedRuleId) {
            if (openDetailInNarrow && page.narrowLayout && ruleId.length > 0)
                page.showingDetailInNarrow = true;
            return;
        }
        if (detailPane.hasLocalInvalidDraft) {
            page._pendingDiscardAction = "select";
            page._pendingSwitchRuleId = ruleId;
            page._pendingSwitchOpenDetail = openDetailInNarrow;
            discardDraftConfirm.open();
            return;
        }
        page._commitSelection(ruleId, openDetailInNarrow);
    }

    function _requestNarrowBack(): void {
        if (detailPane.hasLocalInvalidDraft) {
            page._pendingDiscardAction = "back";
            discardDraftConfirm.open();
            return;
        }
        page.showingDetailInNarrow = false;
    }

    function _requestAddRule(): void {
        if (detailPane.hasLocalInvalidDraft) {
            page._pendingDiscardAction = "add";
            discardDraftConfirm.open();
            return;
        }
        addRuleWizard.open();
    }

    function _ensureSelection(): void {
        if (detailPane._stagingSelfEdit && page._findSnapshotEntry(page.selectedRuleId) !== null)
            return;
        const list = page.filteredRules;
        if (list.length === 0) {
            if (page.selectedRuleId !== "") {
                page.controller.clearInvalidDraft();
                page.selectedRuleId = "";
                detailPane.loadRule("");
                page.showingDetailInNarrow = false;
            }
            return;
        }
        for (let i = 0; i < list.length; ++i) {
            if (String(list[i].ruleId || "") === page.selectedRuleId) {
                detailPane.syncFromModel(false);
                return;
            }
        }
        const firstId = String(list[0].ruleId || "");
        page._commitSelection(firstId, false);
    }

    function _requestDelete(ruleId: string, displayName: string): void {
        const entry = page._findSnapshotEntry(ruleId);
        if (entry && entry.managed === true)
            return;
        page._pendingDeleteId = ruleId;
        page._pendingDeleteName = displayName && displayName.length > 0 ? displayName : (entry && entry.name ? String(entry.name) : PlacementI18n.i18n("Untitled rule"));
        deleteRuleConfirm.open();
    }

    function _findSnapshotEntry(ruleId: string): var {
        const list = page._rulesSnapshot;
        for (let i = 0; i < list.length; ++i) {
            if (list[i] && String(list[i].ruleId || "") === ruleId)
                return list[i];
        }
        return null;
    }

    function _confirmDelete(): void {
        const id = page._pendingDeleteId;
        page._pendingDeleteId = "";
        page._pendingDeleteName = "";
        if (id.length === 0)
            return;
        const deletedSelected = (id === page.selectedRuleId);
        if (deletedSelected)
            page.controller.clearInvalidDraft();
        page.controller.removeRule(id);
        if (page.narrowLayout && deletedSelected)
            page.showingDetailInNarrow = false;
    }

    function _performDuplicateRule(ruleId: string): void {
        const newId = page.controller.duplicateRule(ruleId);
        if (newId && newId.length > 0) {
            if (!page.filteredRules.some(r => String(r.ruleId || "") === newId))
                listPane.clearSearchAndFilters();
            page._commitSelection(newId, true);
        }
    }

    function _duplicateRule(ruleId: string): void {
        if (detailPane.hasLocalInvalidDraft) {
            page._pendingDiscardAction = "duplicate";
            page._pendingDuplicateRuleId = ruleId;
            discardDraftConfirm.open();
            return;
        }
        page._performDuplicateRule(ruleId);
    }

    onFilteredRulesChanged: page._ensureSelection()

    maxContentWidth: width
    naturalContentHeight: mainCol.implicitHeight + Metrics.pageMargin
    clip: true

    Connections {
        function onCountChanged() {
            page.modelRevision++;
        }

        function onRuleSectionChanged() {
            page.modelRevision++;
        }

        function onRowsMoved() {
            page.modelRevision++;
        }

        function onDataChanged(topLeft, bottomRight, roles) {
            if (!roles || roles.length === 0) {
                page.modelRevision++;
                return;
            }
            if (roles.indexOf(RuleModel.PriorityRole) >= 0 && !detailPane._stagingSelfEdit && detailPane.hasLocalInvalidDraft)
                detailPane.syncPriorityFromModel();
            for (var i = 0; i < roles.length; ++i) {
                if (page._summaryRoles.indexOf(roles[i]) >= 0) {
                    page.modelRevision++;
                    return;
                }
            }
        }

        target: page.ruleModel
    }

    Connections {
        function onLayoutsChanged() {
            page.tilesRevision++;
        }

        function onActivitiesChanged() {
            page.tilesRevision++;
        }

        target: page.catalog
    }

    Connections {
        function onScreensChanged() {
            page.tilesRevision++;
            if (page.monitorFilter.length > 0) {
                var stillPresent = page.scope.screens.some(function (s) {
                    return s.name === page.monitorFilter || s.screenId === page.monitorFilter;
                });
                if (!stillPresent)
                    page.monitorFilter = "";
            }
        }

        target: page.scope
    }

    Connections {
        function onSnappingEnabledChanged() {
            page.tilesRevision++;
        }

        function onAutotileEnabledChanged() {
            page.tilesRevision++;
        }

        function onDefaultLayoutIdChanged() {
            page.tilesRevision++;
        }

        function onDefaultAutotileAlgorithmChanged() {
            page.tilesRevision++;
        }

        function onSuppressDefaultLayoutAssignmentChanged() {
            page.tilesRevision++;
        }

        function onSystemColorSchemeChanged() {
            page.tilesRevision++;
        }

        target: PlacementContext.settings
    }

    Connections {
        function onApplyResult(ok, error) {
            if (!ok) {
                PlacementWindow.showToast(page, error.length > 0 ? error : PlacementI18n.i18n("Failed to save rules."));
            }
        }

        function onRulesLoaded() {
            page.modelRevision++;
            detailPane.syncFromModel(true);
            page._ensureSelection();
        }

        function onRevertFinished(success) {
            if (success) {
                detailPane.syncFromModel(true);
                page._ensureSelection();
            }
        }

        target: page.controller
    }

    AddRuleWizard {
        id: addRuleWizard

        overlayParent: page.T.Overlay.overlay ?? page
        controller: page.controller
        appSettings: page._editorAppSettings
        onRuleSaved: function (ruleJson) {
            const newId = page.controller.addRuleFromJson(ruleJson, addRuleWizard.priorityEditedByUser);
            if (newId && newId.length > 0) {
                if (!page.filteredRules.some(r => String(r.ruleId || "") === newId))
                    listPane.clearSearchAndFilters();
                page._commitSelection(newId, true);
            }
        }
    }

    WindowPickerDialog {
        id: windowPickerDialog

        overlayParent: page.T.Overlay.overlay ?? page
        runningWindows: page.controller.parts.runningWindows
    }

    CurveEditorDialog {
        id: curveParamDialog

        overlayParent: page.T.Overlay.overlay ?? page
        animations: page.controller.parts.animations

        function openFor(cfg) {
            curveParamDialog.eventLabel = cfg.eventLabel;
            // The dialog shows a default curve for an action that has none, or a text that is no curve.
            curveParamDialog.unset = !Settings.Curves.isSpring(cfg.stored) && !Settings.Curves.isEasing(cfg.stored);
            curveParamDialog.timingMode = cfg.timingMode;
            curveParamDialog.easingCurve = cfg.easingCurve;
            curveParamDialog.springOmega = cfg.springOmega;
            curveParamDialog.springZeta = cfg.springZeta;
            curveParamDialog.duration = cfg.duration;
            curveParamDialog.open();
        }
    }

    QuestionDialog {
        id: forceSaveConfirm

        objectName: "forceSaveQuestion"
        overlayParent: page.T.Overlay.overlay ?? page
        title: PlacementI18n.i18n("Replace the rules in the file?")
        text: PlacementI18n.i18n("The file changed while you edited. Your rules replace the changes in the file.")
        acceptText: PlacementI18n.i18n("Replace")
        onAccepted: page.controller.asyncCommit(true)
    }

    QuestionDialog {
        id: deleteRuleConfirm

        objectName: "deleteRuleQuestion"
        overlayParent: page.T.Overlay.overlay ?? page
        title: PlacementI18n.i18n("Delete the rule %1?", page._pendingDeleteName)
        text: PlacementI18n.i18n("You cannot get it back.")
        acceptText: PlacementI18n.i18n("Delete")
        onAccepted: page._confirmDelete()
    }

    QuestionDialog {
        id: discardDraftConfirm

        objectName: "discardInvalidDraftQuestion"
        overlayParent: page.T.Overlay.overlay ?? page
        title: PlacementI18n.i18n("Discard incomplete edits?")
        text: PlacementI18n.i18n("This rule keeps its last valid values.")
        acceptText: PlacementI18n.i18n("Discard")
        onAccepted: {
            const action = page._pendingDiscardAction;
            page._pendingDiscardAction = "";
            if (action === "back") {
                page.controller.clearInvalidDraft();
                detailPane.syncFromModel(true);
                page.showingDetailInNarrow = false;
            } else if (action === "duplicate") {
                const targetId = page._pendingDuplicateRuleId;
                page._pendingDuplicateRuleId = "";
                page.controller.clearInvalidDraft();
                detailPane.syncFromModel(true);
                if (targetId.length > 0)
                    page._performDuplicateRule(targetId);
            } else if (action === "add") {
                page.controller.clearInvalidDraft();
                detailPane.syncFromModel(true);
                addRuleWizard.open();
            } else {
                const targetRuleId = page._pendingSwitchRuleId;
                page._pendingSwitchRuleId = "";
                page._commitSelection(targetRuleId, page._pendingSwitchOpenDetail);
            }
        }
    }

    ColumnLayout {
        id: mainCol

        x: page.centeredContentX
        width: page.centeredContentWidth
        spacing: Metrics.space20

        InlineMessage {
            objectName: "rulesDaemonMessage"
            Layout.fillWidth: true
            kind: "warning"
            visible: !page.controller.daemonReachable
            text: PlacementI18n.i18n("The daemon is not running. Rules cannot be loaded or saved until it starts.")
        }

        InlineMessage {
            objectName: "rulesChangedMessage"
            Layout.fillWidth: true
            kind: "warning"
            visible: page.controller.daemonChangedWhileDirty
            text: PlacementI18n.i18n("The file of the rules changed while you edited. Apply replaces the changes in the file.")

            PushButton {
                text: PlacementI18n.i18n("Save anyway")
                onClicked: forceSaveConfirm.open()
            }

            PushButton {
                text: PlacementI18n.i18n("Reload file")
                onClicked: page.controller.revert()
            }
        }

        MonitorOverview {
            Layout.fillWidth: true
            visible: page.scope.screens && page.scope.screens.length > 0 && (!page.narrowLayout || !page.showingDetailInNarrow)
            screens: page.scope.screens
            tiles: {
                void (page.tilesRevision);
                void (page.modelRevision);
                return page.controller.monitorOverview(page.scope.screens, page.assignments.screenStates);
            }
            selectedScreenId: page.monitorFilter
            onMonitorSelected: function (screenId) {
                page.monitorFilter = screenId;
            }
        }

        // ── Truly empty state (no rules at all) ──
        EmptyState {
            readonly property bool _daemonDown: !page.controller.daemonReachable
            readonly property bool _trulyEmpty: page.ruleModel.count === 0 && !_daemonDown

            objectName: "rulesEmptyState"
            Layout.fillWidth: true
            Layout.topMargin: Metrics.space32
            visible: _trulyEmpty
            iconName: "edit"
            text: PlacementI18n.i18n("No rules yet")

            PushButton {
                objectName: "emptyAddRuleButton"
                text: PlacementI18n.i18n("New rule")
                highlighted: true
                onClicked: page._requestAddRule()
            }
        }

        // ── Split-view workspace (wide: side-by-side; narrow: list OR detail) ──
        Item {
            id: splitWorkspace

            readonly property real _availableHeight: Math.max(420, page.height - splitWorkspace.y - Metrics.pageMargin)
            readonly property real _paneWidth: page.narrowLayout ? width : Math.min(300, Math.max(256, Math.round(width * 0.28)))

            objectName: "rulesSplitWorkspace"
            Layout.fillWidth: true
            visible: page.ruleModel.count > 0 && page.controller.daemonReachable
            implicitHeight: {
                if (page.narrowLayout)
                    return page.showingDetailInNarrow ? detailPane.implicitHeight : Math.max(listPane.implicitHeight, _availableHeight);
                return Math.max(detailPane.implicitHeight, _availableHeight);
            }

            RuleListPane {
                id: listPane

                x: 0
                y: 0
                width: splitWorkspace._paneWidth
                height: page.narrowLayout ? Math.max(implicitHeight, splitWorkspace._availableHeight) : splitWorkspace._availableHeight
                visible: !page.narrowLayout || !page.showingDetailInNarrow
                rules: page.filteredRules
                controller: page.controller
                sectionDescriptors: page.sectionDescriptors
                totalRuleCount: page.ruleModel.count
                selectedRuleId: page.selectedRuleId
                searchText: page.searchText
                quickFilter: page.quickFilter
                monitorFilterActive: page.monitorFilter.length > 0
                hostFlickable: page
                onSearchTextEdited: text => page.searchText = text
                onQuickFilterPicked: mode => page.quickFilter = mode
                onSelectRequested: ruleId => page.selectRule(ruleId, true)
                onToggleRequested: (ruleId, enabled) => {
                    page.controller.setRuleEnabled(ruleId, enabled);
                    if (ruleId === page.selectedRuleId) {
                        if (detailPane.hasLocalInvalidDraft)
                            detailPane.syncEnabledFromList(enabled);
                        else
                            detailPane.syncFromModel(true);
                    }
                }
                onDuplicateRequested: ruleId => page._duplicateRule(ruleId)
                onDeleteRequested: ruleId => page._requestDelete(ruleId, "")
                onAddRuleRequested: page._requestAddRule()
                onClearFiltersRequested: {
                    page.searchText = "";
                    page.quickFilter = "all";
                    page.monitorFilter = "";
                }
            }

            RuleDetailPane {
                id: detailPane

                x: page.narrowLayout ? 0 : (listPane.width + Metrics.space20)
                y: 0
                width: page.narrowLayout ? splitWorkspace.width : Math.max(0, splitWorkspace.width - x)
                visible: !page.narrowLayout || page.showingDetailInNarrow
                controller: page.controller
                appSettings: page._editorAppSettings
                matchFieldOptions: page.matchFieldOptions
                actionTypeOptions: page.actionTypeOptions
                ruleId: page.selectedRuleId
                isManaged: Boolean(page._selectedEntry && page._selectedEntry.managed === true)
                sectionLabel: page._selectedEntry ? String(page._selectedEntry.sectionLabel || "") : ""
                showBackButton: page.narrowLayout
                hasRules: page.ruleModel.count > 0
                onBackRequested: page._requestNarrowBack()
                onDuplicateRequested: ruleId => page._duplicateRule(ruleId)
                onDeleteRequested: (ruleId, ruleName) => page._requestDelete(ruleId, ruleName)
            }
        }

        // Compositor and host sections for shell surface rules.
        Loader {
            id: shellSurfacesSlotLoader

            Layout.fillWidth: true
            active: page.settingsApp !== null
            visible: item !== null && item.shownCount > 0
            Layout.preferredHeight: visible ? item.implicitHeight : 0

            sourceComponent: Settings.ExtensionSlot {
                width: shellSurfacesSlotLoader.width
                settingsApp: page.settingsApp
                pageId: "placement:rules"
                slot: "shell-surfaces"
            }
        }
    }
}
