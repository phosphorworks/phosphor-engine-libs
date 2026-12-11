// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.animation
import org.phosphor.control
import org.phosphor.placementsettings
import "../../js/MatchWireValue.js" as MatchWireValue

/**
 * @brief The unified Rules page.
 *
 * One surface for every window-matching rule: monitors, applications,
 * activities, animations. Backed by a single `RuleModel` exposed by
 * the Rules page controller.
 *
 * The page is ONE flat, drag-reorderable priority list, with the highest
 * precedence on top. A drop re-stamps the single GLOBAL priority sequence
 * (`RuleController::renormalizePriorities`), so the user freely interleaves
 * rules from any section and position alone decides who wins. There are no
 * priority bands in evaluation (the daemon only reads the priority integer). The
 * old section "bands" survive only as a default-seeding hint for newly added
 * rules. Managed System rules pin to the bottom (INT_MIN) and are non-draggable.
 *
 * There is deliberately NO grouping/sorting on this page, because precedence is only
 * meaningful in priority order, so a re-grouped/re-sorted view would fight the
 * drag. Browsing is served by narrowing instead: the search field, the section
 * filter button, and the read-only monitor overview strip (clicking a tile
 * filters the list). Category stays legible via a per-row section badge. (The
 * reusable GroupSortBar / GroupSortLogic components live on for the library
 * pages and any future use.)
 */
SettingsFlickable {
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
    /// True while any rule-authoring modal owned by this page is open. While
    /// it is true the page holds the back and forward input of the window
    /// (PlacementWindow.holdHistoryInput), so page stepping cannot take the
    /// user off the page while they have an unsaved rule edit, picker
    /// selection, or force-save prompt open.
    // `.visible`, not `.opened`: opened turns true only when the ENTER
    // transition finishes and false at the START of the exit transition, so
    // the nav-shortcut guard had a live window at both edges of an animating
    // modal. visible covers the whole popup lifetime (the spelling
    // ConfirmDialogs.qml already uses for the same predicate). forceSaveConfirm
    // is read directly: it is a plain nested id in this same component, so the
    // reference resolves regardless of lexical order. No bridge is needed, and
    // reading .visible here (not the old onOpened/onClosed bridge) closes the
    // same transition-edge gap the note above describes.
    readonly property bool anyModalOpen: addRuleWizard.visible || windowPickerDialog.visible || ruleEditorSheet.visible || colorParamDialog.visible || curveParamDialog.visible || forceSaveConfirm.visible

    onAnyModalOpenChanged: {
        // A window that offers no hold ignores the call.
        PlacementWindow.holdHistoryInput(page, page, anyModalOpen);
    }
    // The daemon's screenStatesChanged keeps the screen states the tiles
    // evaluate against current. They are re-read whenever the page comes
    // into view too, which also covers a signal missed while the daemon was
    // restarting (the window regaining focus is covered by
    // the composition root).
    onVisibleChanged: {
        if (visible)
            page.assignments.scheduleRefresh();
    }
    Component.onCompleted: {
        page.assignments.scheduleRefresh();
        // Hand the controller the canonical curve-naming function so the
        // rule-list action summary renders "Curve: Standard (Cubic)" /
        // "Curve: Spring (12.00, 1.00)" like the editor's curve button,
        // instead of the raw wire string. The naming logic + i18n labels
        // live only in CurvePresets, so the C++ model resolves through this
        // JS resolver rather than duplicating the easing tables.
        page.controller.setCurveLabelResolver(function (curve) {
            return CurvePresets.curveLabel(curve);
        });
    }
    Component.onDestruction: {
        // Release the hold on page swap. The destructor runs when the
        // PageHost Loader swaps source, and a hold that stayed would
        // disable page stepping on the page we navigated to.
        PlacementWindow.holdHistoryInput(page, page, false);
        // Symmetric teardown for onCompleted's resolver install: the
        // controller outlives this page (the composition root owns it),
        // and a closure whose QML context is gone degrades every later
        // refreshLabels() to raw wire strings while pinning the destroyed
        // context alive. An invalid QJSValue is the documented clear.
        page.controller.setCurveLabelResolver(null);
    }
    // Composite "PlacementContext.settings" surface threaded into the rule editor so the
    // picker components (LayoutComboBox for snapping/tiling actions, and the
    // screen / activity match-leaf editors) all see the same object.
    // LayoutComboBox reads `layouts` + the `default*` ids from this; the leaf
    // pickers read `screens` and `activities`.
    readonly property QtObject _editorAppSettings: QtObject {
        readonly property var layouts: page.catalog.layouts
        // Backs the ActiveLayout match leaf's picker and the read-only tree's
        // id-to-name resolution. Without it both degrade to raw wire ids.
        readonly property var activeLayoutMatchOptions: page.catalog.activeLayoutMatchOptions
        readonly property var screens: page.scope.screens
        readonly property var activities: page.catalog.activities
        // Backs the RouteToDesktop action's virtual-desktop picker.
        readonly property int virtualDesktopCount: page.catalog.virtualDesktopCount
        readonly property var virtualDesktopNames: page.catalog.virtualDesktopNames
        // The dynamic-workspaces state the RouteToWorkspace picker, its
        // read-only summary and the RouteToDesktop picker's hint read.
        // `workspacesAvailable` is false in a build without the feature;
        // `workspacesEnabled` is the user's switch; `workspacesActive` adds
        // KWin's per-output setting (or a pending consent to turn it on),
        // without which the daemon sits dormant and installs no route
        // resolver, so a workspace rule is inert whatever it names.
        readonly property bool workspacesAvailable: page.workspaces.available
        readonly property bool workspacesEnabled: PlacementContext.settings.workspacesEnabled
        readonly property bool workspacesActive: page.workspaces.active
        // The declared named workspaces, `{id, name}` per entry keyed by
        // `namedEntryFields`, in list order: one controller property shared
        // with the Quick Shortcuts page rather than a derivation per page.
        readonly property var namedWorkspaces: page.workspaces.named
        readonly property var namedEntryFields: page.workspaces.fields
        // The preset bridges the shader-override editors and the read-only
        // summary resolve a preset through. Without them a rule's preset
        // picker reads "Missing preset" and its rows stay hidden.
        readonly property var animationPresets: page.controller.parts.animationPresets
        readonly property var overlayPresets: page.controller.parts.overlayPresets
        readonly property var surfacePresets: page.controller.parts.surfacePresets
        // `AnimationsPageController` exposes `eventSections()` and
        // `availableShaderEffects()` for the animationEvent / shaderEffect
        // picker editors in ActionParamEditors.
        readonly property var animationsController: page.controller.parts.animations
        // The global default animation duration, read by the curve-editor
        // dialog in ActionParamEditors to set its preview tempo. Threaded
        // through here rather than read off the context directly so every
        // editor body keeps to the injected surface.
        readonly property int animationDuration: PlacementContext.settings.animationDuration
        // `OverlaysPageController` exposes `availableShaderEffects()`
        // (the overlay/snapping shader catalog) for the overlayShader picker
        // editor (OverrideOverlayShader) and its read-only name resolution.
        readonly property var overlaysPage: page.controller.parts.overlays
        // `DecorationPageController` exposes `availableShaderEffects()` (the
        // surface-pack catalog) for the decorationChain editor in
        // ActionParamEditors (OverrideDecorationChain) and its read-only name
        // resolution.
        readonly property var decorationPage: page.controller.parts.decorations
        // `AlgorithmTuning` exposes `customParamsForAlgorithm(id)` (the
        // Luau-declared custom-param schema) for the SetAlgorithmParam inline
        // params editor in ActionParamEditors.
        readonly property var algorithmTuning: page.controller.parts.tuning
        // Reference to the page-level WindowPickerDialog, exposed via the
        // bridge so MatchLeafEditor can open the picker without having to
        // own its own instance. Hosting the picker inside the OverlaySheet
        // collapsed its content area (Kirigami.Dialog-in-OverlaySheet
        // doesn't get the full vertical envelope), so the page-level
        // instance is the supported pattern here.
        readonly property var windowPicker: windowPickerDialog
        // Page-level color picker (see colorParamDialog above), exposed so
        // ActionRow's color-param swatch opens it without owning a
        // delegate-scoped ColorDialog that a rule-list rebuild could tear down.
        readonly property var colorPicker: colorParamDialog
        // Page-level curve editor (see curveParamDialog above).
        readonly property var curvePicker: curveParamDialog
        readonly property string defaultLayoutId: PlacementContext.settings.defaultLayoutId
        readonly property string defaultAutotileAlgorithm: PlacementContext.settings.defaultAutotileAlgorithm
        readonly property bool autoAssignAllLayouts: PlacementContext.settings.autoAssignAllLayouts === true
        // System highlight / inactive colors (alpha included), proxied from the
        // real Settings object so ActionRow's border-color swatch can preview the
        // "accent" sentinel as the color the border actually draws: highlight for
        // the focused (active) slot, inactive for the unfocused one. Without these
        // the composite would return undefined and the swatch would paint black.
        readonly property color highlightColor: PlacementContext.settings.highlightColor
        readonly property color inactiveColor: PlacementContext.settings.inactiveColor
    }
    // ── Filter state ──

    property string searchText: ""
    // Multi-select filter state: the set of filter KEYS the user has unchecked
    // (empty = show everything). Keys are mixed across three groups: section
    // values (ints), source ("src:system"/"src:user"), and status
    // ("status:active"/"status:disabled"). The filter button owns this, and the
    // page reads it one-way.
    readonly property var excludedFilters: rulesFilterButton.excluded
    property string monitorFilter: ""
    // Ordered section descriptors, `[{ value: int, label }]` straight from
    // the controller. Drives the section filter menu; the C++ Section enum
    // order is never duplicated in QML.
    readonly property var sectionDescriptors: page.controller.sections()

    // Cached `matchFields()` / `actionTypes()` tables, threaded down to every
    // RuleRow's expansion view so the per-row Q_INVOKABLE doesn't fire on every
    // expand. The authoring catalog is static, so this is a one-shot read.
    property var matchFieldOptions: page.controller.matchFields()
    property var actionTypeOptions: page.controller.actionTypes()
    // Bumped whenever the underlying model changes so filteredRules re-evaluates
    // without QML hardcoding the model's role layout.
    property int modelRevision: 0

    /// The flat, filtered, priority-ordered rule list, highest precedence first.
    /// This is the page's single view: precedence only has meaning in priority
    /// order, so there is no grouping/sorting UI. The list is always the
    /// drag-reorderable priority sequence. Search + the filter button (section /
    /// source / status) + the monitor strip narrow it without changing order.
    /// Managed System rules pin to the bottom for free (their priority is
    /// INT_MIN). Reactive on searchText / excludedFilters / monitorFilter and
    /// `modelRevision`.
    /// The snapshot is hoisted into its own revision-only binding: building it
    /// is the expensive half (13 model reads per rule, and ActionSummaryRole
    /// recomputes through the C++→JS curve-label resolver), and folding it
    /// into filteredRules re-ran all of that on every search KEYSTROKE and
    /// filter toggle. Filtering the cached array is the cheap half.
    readonly property var _rulesSnapshot: {
        void (page.modelRevision); // touch to re-run on every rebuild
        return page.controller.rulesSnapshot();
    }
    readonly property var filteredRules: {
        var snapshot = page._rulesSnapshot;
        var search = page.searchText.toLowerCase();
        var excluded = page.excludedFilters;
        var out = [];
        for (var i = 0; i < snapshot.length; ++i) {
            var entry = snapshot[i];
            // Section filter: hide entries whose category the user unchecked.
            if (excluded.indexOf(entry.section) >= 0)
                continue;
            // Source filter: built-in (managed) vs user-created.
            if (excluded.indexOf(entry.managed === true ? "src:system" : "src:user") >= 0)
                continue;
            // Status filter: active (enabled) vs disabled.
            if (excluded.indexOf(entry.enabled === true ? "status:active" : "status:disabled") >= 0)
                continue;

            // Search filter: match name / match summary / action summary.
            if (search.length > 0) {
                var hay = (entry.name + " " + entry.matchSummary + " " + entry.actionSummary).toLowerCase();
                if (hay.indexOf(search) < 0)
                    continue;
            }
            // Monitor filter: keep only rules that address the selected
            // monitor (RuleModel::screenIdsOf). A whole-id match, not a
            // substring scan, and ignoring case as the rule engine's Equals
            // does, so a hand-edited pin in another case still lists.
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
        // Highest priority first. Qt's V4 sort is stable, so equal priorities keep
        // snapshot (model) order. The only ties are the managed System rules,
        // which all share INT_MIN and sort to the bottom. The global renormalize
        // keeps model row order in sync with priority order, so display order ==
        // model row order (the invariant the drag commit relies on).
        out.sort(function (a, b) {
            return (b.priority || 0) - (a.priority || 0);
        });
        return out;
    }
    // Bump `tilesRevision` whenever the upstream lists change. The tile
    // payload embeds layout-name + activity-name resolutions; a list-length
    // touch wouldn't fire when an existing layout is *renamed* (length
    // unchanged), leaving the tile caption stale. Listening to the change
    // signals directly invalidates on any structural OR content change.
    property int tilesRevision: 0
    // Roles the filteredRules list reads (filtering, the row summaries, and the
    // priority sort). filteredRules is built from `rulesSnapshot()` (a frozen
    // QVariantList), so a row only reflects a role change once the snapshot is
    // rebuilt. The onDataChanged handler below bumps modelRevision (→ rebuild)
    // when EITHER:
    //   (a) the dataChanged roles vector is empty (Qt's "any role" convention,
    //       which every updateRule() mutation uses, so enabled / name / match /
    //       action / in-place-priority edits already rebuild this way), OR
    //   (b) a changed role is in this list, which catches the model's only two
    //       TARGETED emitters: setPriorities() → {PriorityRole} and
    //       refreshLabels() → {NameRole, MatchSummaryRole, ActionSummaryRole}.
    // PriorityRole MUST be listed: a drag-reorder runs renormalizePriorities()
    // → setPriorities(), whose targeted dataChanged({PriorityRole}) the
    // empty-roles fallback never sees. Omitting it would leave the reordered
    // rows in their stale pre-move order. The remaining entries (Section /
    // ScreenIds / ConditionCount / ActionCount / IsComposite /
    // ValidationIssueCount / InertAnimationActionCount) are also read when
    // building the rows but currently change only through the roles-less
    // updateRule path; they're kept so a future targeted emitter carrying
    // them rebuilds without a second edit here.
    readonly property var _summaryRoles: [RuleModel.SectionRole, RuleModel.MatchSummaryRole, RuleModel.ActionSummaryRole, RuleModel.ScreenIdsRole, RuleModel.ConditionCountRole, RuleModel.ActionCountRole, RuleModel.IsCompositeRole, RuleModel.ValidationIssueCountRole, RuleModel.InertAnimationActionCountRole, RuleModel.PriorityRole]

    contentHeight: mainCol.implicitHeight
    clip: true

    // Re-derive filteredRules on every structural or per-rule change so a rule
    // that changes section gets its updated badge / filter classification.
    Connections {
        function onCountChanged() {
            page.modelRevision++;
        }

        function onRuleSectionChanged() {
            page.modelRevision++;
        }

        // moveRule fires through beginMoveRows / endMoveRows, which emits
        // rowsMoved (and never countChanged / dataChanged on a summary role).
        // Without this handler the flat priority list stays frozen on the
        // pre-move ordering: the dragged row's `y` re-binds to its OLD
        // cumulative position and the user sees a snap-back even though the
        // C++ model has accepted the move. The single drag container hosts
        // every rule, so this covers all reorders.
        function onRowsMoved() {
            page.modelRevision++;
        }

        function onDataChanged(topLeft, bottomRight, roles) {
            // A roles vector with overlap against the summary roles drives a
            // rebuild. An empty roles vector means "any role" (Qt convention
            // for QAbstractItemModel implementations that don't enumerate
            // specific roles). Fall through to a bump in that case to avoid
            // silently dropping legitimate updates.
            if (!roles || roles.length === 0) {
                page.modelRevision++;
                return;
            }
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
            // Drop a monitor filter whose screen was unplugged. Otherwise the
            // rule list stays empty with no way to clear it (the MonitorOverview
            // tile that toggles the filter is gone with the screen). Mirrors
            // VirtualScreensPage's _selectedScreen re-validation.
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

    // The tiles also read two inputs that are not rules, through providers
    // the controller calls on every rebuild: the global default assignment (a
    // screen whose rules fill a layout slot but set no engine mode runs the
    // default's engine) and the color scheme a ColorScheme condition
    // compares against. Neither change moves a list or the rule model, so
    // each re-runs the tiles here.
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

    // Surface asyncCommit failures (force-save daemon errors, partial-
    // drop rejections) to the user. The controller's applyResult fires
    // for every asyncCommit invocation, but we only want to toast on
    // failure. The success path is covered by the chrome's footer
    // state.
    Connections {
        function onApplyResult(ok, error) {
            if (!ok) {
                PlacementWindow.showToast(page, error.length > 0 ? error : PlacementI18n.i18n("Failed to save rules."));
            }
        }

        target: page.controller
    }

    AddRuleWizard {
        id: addRuleWizard

        controller: page.controller
        appSettings: page._editorAppSettings
        onRuleSaved: function (ruleJson) {
            page.controller.addRuleFromJson(ruleJson);
        }
    }

    // Page-level picker instance. MatchLeafEditor opens this via the
    // PlacementContext.settings bridge (see `_editorAppSettings.windowPicker`). One
    // instance shared across every leaf in every rule edit.
    WindowPickerDialog {
        id: windowPickerDialog

        runningWindows: page.controller.parts.runningWindows
    }

    // Page-level color picker for ActionRow's color-param swatches, exposed
    // through the PlacementContext.settings bridge as `colorPicker`. Page-level (not inside
    // the per-param Component) so a modelRevision-driven rule-list rebuild
    // cannot destroy the delegate hosting it while it is open. This is the same
    // popup-teardown hazard windowPickerDialog and AnimationsPresetsPage's
    // deletePresetConfirm are page-level to avoid. The caller connects to
    // `accepted` transiently, reads `selectedColor`, and disconnects on close.
    ColorDialog {
        id: colorParamDialog

        title: PlacementI18n.i18n("Choose Color")
        options: ColorDialog.ShowAlphaChannel
    }

    // Page-level curve editor for ActionRow's curve-param slots, exposed via the
    // bridge as `curvePicker`, page-level for the same popup-teardown reason as
    // colorParamDialog. The caller reconfigures it per open through openFor()
    // and connects transiently to curveApplied / springApplied.
    CurveEditorDialog {
        id: curveParamDialog

        animations: page.controller.parts.animations

        function openFor(cfg) {
            curveParamDialog.eventLabel = cfg.eventLabel;
            curveParamDialog.timingMode = cfg.timingMode;
            curveParamDialog.easingCurve = cfg.easingCurve;
            curveParamDialog.springOmega = cfg.springOmega;
            curveParamDialog.springZeta = cfg.springZeta;
            curveParamDialog.duration = cfg.duration;
            curveParamDialog.open();
        }
    }

    RuleEditorSheet {
        id: ruleEditorSheet

        controller: page.controller
        appSettings: page._editorAppSettings
        onRuleSaved: function (ruleJson) {
            page.controller.updateRuleFromJson(ruleJson);
        }
    }

    ColumnLayout {
        id: mainCol

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Warning
            visible: !page.controller.daemonReachable
            text: PlacementI18n.i18n("The daemon is not running. Rules cannot be loaded or saved until it starts.")
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Warning
            visible: page.controller.daemonChangedWhileDirty
            text: PlacementI18n.i18n("The rules changed on disk while you were editing. Saving now will overwrite those changes. Review your edits before saving, or discard them to reload.")
            // Escape hatch. The controller's normal asyncCommit(false)
            // refuses when daemonChangedWhileDirty is set so the user doesn't
            // silently overwrite. `asyncCommit(true)` (the QML-callable
            // force variant on RuleController) bypasses the guard
            // for the "I know, save anyway" path; mirrors the SettingsCard
            // confirm-prompt UX so the user has to acknowledge the
            // overwrite explicitly.
            actions: [
                Kirigami.Action {
                    icon.name: "document-save"
                    text: PlacementI18n.i18n("Save anyway")
                    onTriggered: forceSaveConfirm.open()
                },
                Kirigami.Action {
                    icon.name: "edit-undo"
                    text: PlacementI18n.i18n("Discard and reload")
                    onTriggered: page.controller.revert()
                }
            ]
        }

        Kirigami.PromptDialog {
            id: forceSaveConfirm

            // Included in page.anyModalOpen (top of file) via a direct
            // `forceSaveConfirm.visible` read. There is no open-state bridge, since the
            // id resolves across plain nesting within this component.
            title: PlacementI18n.i18n("Overwrite daemon-side changes?")
            subtitle: PlacementI18n.i18n("Saving will replace the rule set that the daemon currently has on disk with your staged edits. Any rules that changed there while you were editing will be lost.")
            standardButtons: Kirigami.Dialog.NoButton
            customFooterActions: [
                Kirigami.Action {
                    icon.name: "dialog-cancel"
                    text: PlacementI18n.i18n("Cancel")
                    onTriggered: forceSaveConfirm.close()
                },
                Kirigami.Action {
                    icon.name: "document-save"
                    text: PlacementI18n.i18n("Overwrite")
                    onTriggered: {
                        // Use the async path (asyncCommit dispatches
                        // setAllRules via QDBusPendingCallWatcher) so a
                        // stuck daemon doesn't freeze the chrome.
                        // applyResult fires later with the outcome.
                        // Surface a toast on failure via the one-shot
                        // wiring below.
                        forceSaveConfirm.close();
                        page.controller.asyncCommit(true);
                    }
                }
            ]
        }

        // ── Monitor overview strip ──
        // Bare, no SettingsCard wrapper: a direct child of the page column,
        // the same placement Monitor State and Virtual Screens use for their
        // own monitor pickers (no enclosing card or header strip).
        MonitorOverview {
            Layout.fillWidth: true
            screens: page.scope.screens
            // `tilesRevision` invalidates this binding whenever the upstream
            // lists (layouts/activities/screens) change, including content-
            // only changes like a layout rename that wouldn't move a length
            // counter, and when the global default assignment or the color
            // scheme changes. See the `Connections` blocks on
            // the catalog, the scope and PlacementContext.settings above for the bump points.
            // `modelRevision` re-runs it on every
            // staged rule edit, since the tiles show what the staged rules do,
            // and `screenStates` when a screen's desktop, activity or
            // assignment moves.
            tiles: {
                void (page.tilesRevision); // touch to re-run when the monitor lists change
                void (page.modelRevision); // touch to re-run when a staged rule changes
                return page.controller.monitorOverview(page.scope.screens, page.assignments.screenStates);
            }
            selectedScreenId: page.monitorFilter
            onMonitorSelected: function (screenId) {
                page.monitorFilter = screenId;
            }
        }

        // ── Search + filter + Add rule ──
        RowLayout {
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Kirigami.SearchField {
                Layout.fillWidth: true
                placeholderText: PlacementI18n.i18n("Search rules…")
                Accessible.name: PlacementI18n.i18n("Search rules")
                onTextChanged: page.searchText = text
            }

            // Multi-select filter, modeled on the library pages' filter button,
            // with the same group ORDER as their menus: source first (built-in before
            // user), then the categories, then the status/type pair. Three groups:
            // source (system vs user-created), category sections, status (active
            // vs disabled). Section labels/order come from the controller (C++).
            // System is dropped from the section group because a System rule is
            // exactly a managed rule (sectionFor maps managed → System), so the
            // Source group's "System" already covers it. Listing it twice would
            // be redundant.
            FilterMenuButton {
                id: rulesFilterButton

                menuTitle: PlacementI18n.i18nc("@title:menu", "Filter Rules")
                groups: [[
                        {
                            "key": "src:system",
                            "label": PlacementI18n.i18nc("@option:check filter rules by source", "System")
                        },
                        {
                            "key": "src:user",
                            "label": PlacementI18n.i18nc("@option:check filter rules by source", "User-created")
                        }
                    ], page.sectionDescriptors.filter(function (s) {
                        return s.value !== RuleModel.System;
                    }).map(function (s) {
                        return {
                            "key": s.value,
                            "label": s.label
                        };
                    }), [
                        {
                            "key": "status:active",
                            "label": PlacementI18n.i18nc("@option:check filter rules by status", "Active")
                        },
                        {
                            "key": "status:disabled",
                            "label": PlacementI18n.i18nc("@option:check filter rules by status", "Disabled")
                        }
                    ]]
            }

            Button {
                text: PlacementI18n.i18n("Add rule")
                icon.name: "list-add"
                Accessible.name: PlacementI18n.i18n("Add a new rule")
                onClicked: addRuleWizard.open()
            }
        }

        // ── Empty state ──
        Kirigami.PlaceholderMessage {
            // When the daemon is unreachable the model is empty because it
            // could not be loaded, not because the user has no rules. Gate
            // the "No rules yet" copy on daemonReachable so the inline
            // warning above is the only thing shown in that case.
            readonly property bool _daemonDown: !page.controller.daemonReachable
            readonly property bool _trulyEmpty: page.ruleModel.count === 0 && !_daemonDown

            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.gridUnit * 2
            visible: page.filteredRules.length === 0 && !_daemonDown
            icon.name: "view-list-details"
            text: _trulyEmpty ? PlacementI18n.i18n("No rules yet") : PlacementI18n.i18n("No rules match the current filter")
            explanation: _trulyEmpty ? PlacementI18n.i18n("Add a rule to assign layouts to monitors, float application windows, or override animations.") : PlacementI18n.i18n("Try a different filter or search term.")
        }

        // ── The flat priority list ──
        // One drag-reorderable list, highest precedence on top. There is no
        // grouping, so a single card hosts every (filtered) rule. The header
        // carries the count and the reorder hint; the section badge on each row
        // keeps category legible without grouping.
        SettingsCard {
            Layout.fillWidth: true
            visible: page.filteredRules.length > 0
            headerText: PlacementI18n.i18n("All rules")
            headerTrailingText: {
                var base = PlacementI18n.i18np("%n rule", "%n rules", page.filteredRules.length);
                return PlacementI18n.i18nc("Suffix in the rule list header showing the count and a reorder hint", "%1 · drag to set precedence", base);
            }

            contentItem: ColumnLayout {
                spacing: 0

                // A drop re-stamps the global priority sequence via the
                // controller's `renormalizePriorities`; managed System rules pin
                // to the bottom and are non-draggable (handled per-row).
                RuleSectionList {
                    Layout.fillWidth: true
                    rules: page.filteredRules
                    reorderingEnabled: true
                    showSectionBadge: true
                    controller: page.controller
                    matchFieldOptions: page.matchFieldOptions
                    actionTypeOptions: page.actionTypeOptions
                    appSettings: page._editorAppSettings
                    onToggleRequested: function (ruleId, enabled) {
                        page.controller.setRuleEnabled(ruleId, enabled);
                    }
                    onEditRequested: function (ruleId) {
                        ruleEditorSheet.openFor(page.controller.ruleJson(ruleId));
                    }
                    onDuplicateRequested: function (ruleId) {
                        page.controller.duplicateRule(ruleId);
                    }
                    onDeleteRequested: function (ruleId) {
                        page.controller.removeRule(ruleId);
                    }
                }
            }
        }
    }
}
