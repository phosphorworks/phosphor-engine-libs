// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings as Settings
import Phosphor.Style as Style
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Monitor State dashboard: current mode and layout per monitor.
 *
 * Uses the spatial DisplayMap to pick a monitor, then shows a mode preview
 * card with mode switcher and layout, algorithm, or scrolling template
 * selector.
 */
Item {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    required property QtObject controller
    required property ApplicationController settingsApp

    // The parts of the page: the screens and their physical ids, the layout
    // and desktop catalog, and the state and staged assignment of each screen.
    readonly property QtObject scope: root.controller.parts.scope
    readonly property QtObject catalog: root.controller.parts.catalog
    readonly property QtObject assignments: root.controller.parts.assignments

    // Layout metadata bridge shared with MonitorModePreviews.
    readonly property QtObject _layoutBridge: QtObject {
        readonly property string defaultAutotileAlgorithm: PlacementContext.settings ? PlacementContext.settings.defaultAutotileAlgorithm : ""
        readonly property var layouts: root.catalog.layouts
        readonly property string defaultLayoutId: PlacementContext.settings ? PlacementContext.settings.defaultLayoutId : ""
        readonly property string defaultScrollingTemplate: PlacementContext.settings ? PlacementContext.settings.defaultScrollingTemplate : ""
        readonly property bool autoAssignAllLayouts: PlacementContext.settings ? Boolean(PlacementContext.settings.autoAssignAllLayouts) : false
    }

    property var _screenStates: []
    property string _selectedScreen: ""
    property int _revision: 0
    // Prefix the layout list uses to namespace tiling algorithms apart from
    // zone layouts.
    readonly property string _autotilePrefix: "autotile:"
    // Reserved scrolling-template token meaning "explicitly no template".
    readonly property string _noTemplateToken: "none"
    // Reserved snapping/autotile token meaning "explicitly no layout/algorithm".
    readonly property string _noLayoutToken: "none"

    // Aspect ratio of the currently selected screen (for layout preview).
    readonly property real _selectedScreenAspectRatio: {
        void _revision;
        void _screenStates;
        const screens = root.scope.screens;
        let target = _selectedScreen;
        if (!target) {
            const state = _currentState();
            target = state ? (state.screenId || "") : "";
        }

        if (!target)
            return 0;

        const exact = _screenAspectRatioFor(screens, target, false);
        return exact > 0 ? exact : _screenAspectRatioFor(screens, target, true);
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _screenAspectRatioFor(screens, target, byPhysicalId): real {
        const wanted = byPhysicalId ? root.scope.physicalScreenId(target) : target;
        for (let i = 0; i < screens.length; i++) {
            const nm = screens[i].name || "";
            const candidate = byPhysicalId ? root.scope.physicalScreenId(nm) : nm;
            if (!candidate || candidate !== wanted)
                continue;

            const w = screens[i].width || 0;
            const h = screens[i].height || 0;
            if (w > 0 && h > 0)
                return w / h;
        }
        return 0;
    }

    // Re-read the per-screen states when visible.
    function _refresh(): void {
        if (!visible)
            return;

        _screenStates = root.assignments.readScreenStates();
        _revision++;
    }

    function _currentState() {
        const target = _selectedScreen;
        if (!target)
            return _screenStates.length > 0 ? _screenStates[0] : null;

        for (let i = 0; i < _screenStates.length; i++) {
            if (_screenStates[i].screenId === target)
                return _screenStates[i];
        }
        const wanted = root.scope.physicalScreenId(target);
        for (let j = 0; j < _screenStates.length; j++) {
            const sid = _screenStates[j].screenId || "";
            if (sid && root.scope.physicalScreenId(sid) === wanted)
                return _screenStates[j];
        }
        return null;
    }

    function _findLayout(layoutId) {
        if (!layoutId || !_layoutBridge.layouts)
            return null;

        for (let i = 0; i < _layoutBridge.layouts.length; i++) {
            if (_layoutBridge.layouts[i].id === layoutId)
                return _layoutBridge.layouts[i];
        }
        return null;
    }

    function _layoutCategory(layout): int {
        if (!layout)
            return 0;
        if (layout.isScrollingTemplate === true)
            return 2;
        if (layout.category !== undefined)
            return Number(layout.category);
        if (layout.isAutotile === true)
            return 1;
        return 0;
    }

    function _buildSelectorOptions(categoryFilter: int, explicitNoneValue: string, resolvedDefaultId: string): var {
        const defaultLayout = _findLayout(resolvedDefaultId);
        let defaultText = PlacementI18n.i18n("Default");
        if (defaultLayout && defaultLayout.displayName)
            defaultText = PlacementI18n.i18n("Default (%1)", defaultLayout.displayName);
        else if (resolvedDefaultId === "none" || resolvedDefaultId === "autotile:none")
            defaultText = PlacementI18n.i18n("Default (%1)", PlacementI18n.i18nc("the explicit no-layout choice", "None"));

        const items = [
            {
                "text": defaultText,
                "value": ""
            },
            {
                "text": PlacementI18n.i18nc("the explicit no-layout choice", "None"),
                "value": explicitNoneValue
            }
        ];

        const layouts = _layoutBridge.layouts || [];
        const entries = [];
        for (let i = 0; i < layouts.length; ++i) {
            const layout = layouts[i];
            if (_layoutCategory(layout) !== categoryFilter)
                continue;
            entries.push({
                "text": layout.displayName || layout.id || "",
                "value": layout.id || ""
            });
        }
        entries.sort(function (a, b) {
            return a.text.localeCompare(b.text, undefined, {
                "sensitivity": "base"
            });
        });
        for (let j = 0; j < entries.length; ++j)
            items.push(entries[j]);
        return items;
    }

    function _selectorIndex(options, targetValue: string): int {
        if (!options || options.length === 0)
            return -1;
        if (!targetValue || targetValue === "")
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === targetValue)
                return i;
        }
        return -1;
    }

    // Resolve what one slot (layout or algorithm) carries into a staged entry
    // so mode toggling remains lossless without freezing cascade defaults.
    function _carrySibling(cleared, touched, localId, explicitFlag, resolvedId) {
        if (cleared)
            return "";

        if (touched)
            return localId;

        if (explicitFlag === undefined || explicitFlag)
            return resolvedId || "";

        return "";
    }

    // Stage the current local state for the selected screen (flushed on Apply).
    function _stageCurrentState(): void {
        const state = stateView.screenState;
        if (!state)
            return;

        const target = state.screenId || "";
        if (!target)
            return;

        const desktop = state.virtualDesktop || 0;
        const activity = state.activity || "";
        let snapping = "";
        let tiling = "";
        const resolvedSnapping = (state.snappingLayoutId === root._noLayoutToken) ? root._noLayoutToken : state.layoutId;
        const siblingSnapping = root._carrySibling(stateView.localLayoutCleared, stateView.localLayoutTouched, stateView.localLayoutId, state.layoutIdExplicit, resolvedSnapping);
        const siblingAlgo = root._carrySibling(stateView.localAlgorithmCleared, stateView.localAlgorithmTouched, stateView.localAlgorithmId, state.algorithmIdExplicit, state.algorithmId);
        const siblingTiling = siblingAlgo ? root._autotilePrefix + siblingAlgo : "";
        if (stateView.isScrolling) {
            root.assignments.stageEntry(target, desktop, activity, stateView.localMode, siblingSnapping, siblingTiling);
            if (stateView.localTemplateTouched)
                root.assignments.stageTemplate(target, desktop, activity, stateView.localTemplateId);
            return;
        }
        if (stateView.isTiling) {
            const algoId = siblingAlgo;
            if (!algoId) {
                root.assignments.stageEntry(target, desktop, activity, stateView.localMode, siblingSnapping, "");
                return;
            }

            tiling = root._autotilePrefix + algoId;
            snapping = siblingSnapping;
        } else {
            const layoutId = siblingSnapping;
            if (!layoutId) {
                root.assignments.stageEntry(target, desktop, activity, stateView.localMode, "", siblingTiling);
                return;
            }

            snapping = layoutId;
            tiling = siblingTiling;
        }
        root.assignments.stageEntry(target, desktop, activity, stateView.localMode, snapping, tiling);
    }

    // Auto-select primary monitor, fallback to first.
    function _autoSelectScreen(): void {
        const screens = root.scope.screens || [];
        for (let i = 0; i < screens.length; i++) {
            if (screens[i].isPrimary) {
                _selectedScreen = screens[i].name || "";
                return;
            }
        }
        if (screens.length > 0)
            _selectedScreen = screens[0].name || "";
    }

    // True if `id` is still a connected output (physical-id aware).
    function _screenStillPresent(id): bool {
        const arr = root.scope.screens || [];
        for (let i = 0; i < arr.length; i++) {
            const nm = arr[i].name || "";
            if (nm === id || root.scope.physicalScreenId(nm) === id)
                return true;
        }
        return false;
    }

    Component.onCompleted: {
        if (!_selectedScreen && root.scope.screens.length > 0)
            _autoSelectScreen();

        _refresh();
    }

    onVisibleChanged: {
        if (visible)
            _refresh();
    }

    Connections {
        target: root.scope

        function onScreensChanged() {
            if (root._selectedScreen !== "" && !root._screenStillPresent(root._selectedScreen))
                root._selectedScreen = "";
            if (root._selectedScreen === "" && root.scope.screens.length > 0)
                root._autoSelectScreen();
            root._refresh();
        }
    }

    Connections {
        target: root.catalog

        function onLayoutsChanged() {
            root._refresh();
        }

        function onVirtualDesktopsChanged() {
            root._refresh();
        }

        function onActivitiesChanged() {
            root._refresh();
        }
    }

    Connections {
        target: root.assignments

        function onScreenLayoutChanged() {
            root._refresh();
        }

        function onScreenStatesChanged() {
            if (!root.visible)
                return;

            root._screenStates = root.assignments.screenStates;
            root._revision++;
        }

        function onStagingChanged() {
            root._refresh();
        }

        function onStripAxisChanged() {
            root._revision++;
        }

        function onDaemonRunningChanged() {
            root._refresh();
        }
    }

    Settings.SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            InlineMessage {
                objectName: "overviewIntroBanner"
                width: parent.width
                kind: "info"
                text: PlacementI18n.i18n("View and change the active mode and layout for each monitor.")
            }

            // ── Monitor picker ───────────────────────────────────────────
            SettingSection {
                objectName: "sectionMonitors"
                text: PlacementI18n.i18n("Monitors")

                Rectangle {
                    width: parent.width
                    visible: root.scope.screens.length > 0
                    implicitHeight: displayMap.implicitHeight + 2 * Metrics.padCard
                    height: implicitHeight
                    radius: Metrics.radiusCard
                    color: Theme.card

                    DisplayMap {
                        id: displayMap

                        objectName: "overviewDisplayMap"
                        x: Metrics.padCard
                        y: Metrics.padCard
                        width: Math.max(0, parent.width - 2 * Metrics.padCard)
                        appSettings: root.scope
                        showAll: false
                        physicalOnly: false
                        selectedScreenName: root._selectedScreen
                        onScreenPicked: name => {
                            if (name)
                                root._selectedScreen = name;
                        }
                    }
                }

                InlineMessage {
                    objectName: "noMonitorsBanner"
                    width: parent.width
                    kind: "info"
                    text: PlacementI18n.i18n("No monitors are connected.")
                    visible: root.scope.screens.length === 0
                }

                InlineMessage {
                    objectName: "daemonOfflineBanner"
                    width: parent.width
                    kind: "warning"
                    text: PlacementI18n.i18n("Unable to retrieve monitor state. Make sure the daemon is running.")
                    visible: root.scope.screens.length > 0 && (stateView.screenState === null || !root.assignments.daemonRunning)
                }
            }

            // ── Active monitor state ─────────────────────────────────────
            Column {
                id: stateView

                objectName: "monitorStateView"
                width: parent.width
                spacing: Metrics.gapLoose
                visible: screenState !== null

                property var screenState: {
                    void root._revision;
                    void root._selectedScreen;
                    return root._currentState();
                }

                // Local state, initialized from staged or daemon values and edited by user.
                property int localMode: 0
                property string localLayoutId: ""
                property string localAlgorithmId: ""
                property bool localLayoutCleared: false
                property bool localAlgorithmCleared: false
                property bool localLayoutTouched: false
                property bool localAlgorithmTouched: false
                property bool isTiling: localMode === 1
                property bool isScrolling: localMode === 2
                property bool isSnapping: localMode === 0
                readonly property string scrollingTemplateName: (screenState && screenState.scrollingTemplateName) || ""
                readonly property string scrollingTemplateId: (screenState && screenState.scrollingTemplateId) || ""
                property int blueprintTotal: 0
                property int blueprintUsed: 0
                property string localTemplateId: ""
                property bool localTemplateTouched: false
                property var currentLayout: root._findLayout(localLayoutId)

                readonly property real _previewHeight: 216
                readonly property real _previewMaxWidth: Math.max(120, Math.min(540, pageColumn.width - 2 * Metrics.padCard))
                readonly property int _stripSettleIntervalMs: 400
                readonly property int _stripLiveIntervalMs: 2000
                property var scrollingStripZones: []

                readonly property var _snappingOptions: root._buildSelectorOptions(0, root._noLayoutToken, root._layoutBridge.defaultLayoutId)
                readonly property var _tilingOptions: root._buildSelectorOptions(1, root._noLayoutToken, root._autotilePrefix + root._layoutBridge.defaultAutotileAlgorithm)
                readonly property var _templateOptions: root._buildSelectorOptions(2, root._noTemplateToken, root._layoutBridge.defaultScrollingTemplate)

                readonly property int _snappingIndex: root._selectorIndex(_snappingOptions, localLayoutId)
                readonly property string _tilingLookupId: localAlgorithmId === root._noLayoutToken ? root._noLayoutToken : (localAlgorithmId ? root._autotilePrefix + localAlgorithmId : "")
                readonly property int _tilingIndex: root._selectorIndex(_tilingOptions, _tilingLookupId)
                readonly property int _templateIndex: root._selectorIndex(_templateOptions, localTemplateId)

                readonly property bool stripVertical: {
                    void root._revision;
                    void (PlacementContext.settings ? PlacementContext.settings.scrollingStripAxis : 0);
                    let target = root._selectedScreen;
                    if (!target) {
                        const state = root._currentState();
                        target = state ? (state.screenId || "") : "";
                    }
                    return root.assignments.stripVertical(target);
                }

                readonly property string scrollingEmptyReason: {
                    if (!root.assignments.daemonRunning)
                        return "daemon";

                    if (stateView.scrollingStripZones.length > 0)
                        return "";

                    if ((stateView.screenState ? (stateView.screenState.mode || 0) : 0) !== 2)
                        return "staged";

                    return "empty";
                }

                readonly property string scrollingEmptyCaption: {
                    switch (stateView.scrollingEmptyReason) {
                    case "daemon":
                        return PlacementI18n.i18nc("scrolling strip preview, the daemon is not running", "The daemon is not running");
                    case "staged":
                        return PlacementI18n.i18nc("scrolling strip preview, the mode is staged but not applied yet", "Apply to start scrolling on this screen");
                    case "empty":
                        return PlacementI18n.i18nc("scrolling strip preview, empty strip", "No windows on the strip yet");
                    default:
                        return "";
                    }
                }

                function refreshScrollingStrip(allowRetry): void {
                    if (!screenState)
                        return;
                    if (!stateView.visible)
                        return;
                    const fresh = root.assignments.stripPreview(screenState.screenId || "");
                    if (!_stripMatches(fresh, scrollingStripZones))
                        scrollingStripZones = fresh;
                    if (allowRetry && stateView.isScrolling && fresh.length === 0 && (screenState.mode || 0) === 2)
                        stripSettleRetry.restart();
                    const progress = root.assignments.blueprintProgress(screenState.screenId || "");
                    blueprintTotal = (progress && progress.total) || 0;
                    blueprintUsed = (progress && progress.used) || 0;
                }

                function _stripMatches(a, b): bool {
                    if (!a || !b || a.length !== b.length)
                        return false;

                    for (let i = 0; i < a.length; i++) {
                        if (a[i].zoneNumber !== b[i].zoneNumber)
                            return false;

                        const ga = a[i].relativeGeometry || ({});
                        const gb = b[i].relativeGeometry || ({});
                        if (Math.round((ga.x || 0) * 1000) !== Math.round((gb.x || 0) * 1000) || Math.round((ga.y || 0) * 1000) !== Math.round((gb.y || 0) * 1000))
                            return false;

                        if (Math.round((ga.width || 0) * 1000) !== Math.round((gb.width || 0) * 1000) || Math.round((ga.height || 0) * 1000) !== Math.round((gb.height || 0) * 1000))
                            return false;

                        if ((a[i].tabCount || 0) !== (b[i].tabCount || 0) || (a[i].activeTab || 0) !== (b[i].activeTab || 0) || (a[i].tabPosition || 0) !== (b[i].tabPosition || 0) || Math.round((a[i].tabLength || 0) * 1000) !== Math.round((b[i].tabLength || 0) * 1000))
                            return false;
                    }
                    return true;
                }

                Timer {
                    id: stripSettleRetry

                    interval: stateView._stripSettleIntervalMs
                    repeat: false
                    onTriggered: stateView.refreshScrollingStrip(false)
                }

                Timer {
                    id: stripEdgeCoalesce

                    interval: stateView._stripSettleIntervalMs
                    repeat: false
                    onTriggered: {
                        if (stripLiveRefresh.running && !stripLiveRefresh._startShotPending)
                            stripLiveRefresh.restart();
                    }
                }

                Connections {
                    target: root.assignments

                    function onScrollingStripChanged(screenId) {
                        if (!stateView.screenState || screenId !== (stateView.screenState.screenId || ""))
                            return;
                        stripEdgeCoalesce.restart();
                    }
                }

                Timer {
                    id: stripLiveRefresh

                    property bool _startShotPending: false

                    interval: stateView._stripLiveIntervalMs
                    repeat: true
                    running: root.assignments.daemonRunning && stateView.visible && stateView.isScrolling && stateView.screenState !== null && (stateView.screenState.mode || 0) === 2
                    triggeredOnStart: true
                    onRunningChanged: _startShotPending = running
                    onTriggered: {
                        const allowRetry = _startShotPending;
                        _startShotPending = false;
                        stateView.refreshScrollingStrip(allowRetry);
                    }
                }

                onScreenStateChanged: {
                    if (!screenState)
                        return;

                    const desktop = screenState.virtualDesktop || 0;
                    const activity = screenState.activity || "";
                    localLayoutCleared = false;
                    localAlgorithmCleared = false;
                    localLayoutTouched = false;
                    localAlgorithmTouched = false;
                    const staged = root.assignments.stagedAssignment(screenState.screenId || "", desktop, activity);
                    if (Object.keys(staged).length > 0) {
                        localMode = staged.mode !== undefined ? staged.mode : (screenState.mode || 0);
                        localLayoutId = staged.layoutId !== undefined ? staged.layoutId : "";
                        localAlgorithmId = staged.algorithmId !== undefined ? staged.algorithmId : "";
                        localLayoutCleared = staged.layoutId === undefined;
                        localAlgorithmCleared = staged.algorithmId === undefined;
                        localLayoutTouched = true;
                        localAlgorithmTouched = true;
                        localTemplateTouched = staged.scrollingTemplateId !== undefined;
                        localTemplateId = localTemplateTouched ? staged.scrollingTemplateId : (screenState.scrollingTemplateId || "");
                    } else {
                        localMode = screenState.mode || 0;
                        localLayoutId = screenState.snappingLayoutId === root._noLayoutToken ? root._noLayoutToken : (screenState.layoutId || "");
                        localAlgorithmId = screenState.algorithmId || "";
                        localTemplateId = screenState.scrollingTemplateId || "";
                        localTemplateTouched = false;
                    }

                    if ((screenState.mode || 0) !== 2) {
                        scrollingStripZones = [];
                        blueprintTotal = 0;
                        blueprintUsed = 0;
                    } else if (stripLiveRefresh.running && !stripLiveRefresh._startShotPending) {
                        stripLiveRefresh.restart();
                    }
                }

                SettingSection {
                    objectName: "sectionActivePlacement"
                    text: PlacementI18n.i18n("Active placement")

                    MonitorModePreviews {
                        id: modePreviews

                        objectName: "monitorModePreviews"
                        width: parent.width
                        view: stateView
                        page: root
                    }

                    SettingGroup {
                        width: parent.width

                        SettingRow {
                            objectName: "rowPlacementMode"
                            text: PlacementI18n.i18n("Placement mode")

                            Segmented {
                                id: modeSegmented

                                objectName: "modeSegmented"
                                label: PlacementI18n.i18n("Placement mode")
                                options: [
                                    {
                                        "value": 0,
                                        "text": PlacementI18n.i18nc("tiling mode name", "Snapping")
                                    },
                                    {
                                        "value": 1,
                                        "text": PlacementI18n.i18nc("tiling mode name", "Tiling")
                                    },
                                    {
                                        "value": 2,
                                        "text": PlacementI18n.i18nc("tiling mode name", "Scrolling")
                                    }
                                ]
                                onPicked: val => {
                                    stateView.localMode = Number(val);
                                    root._stageCurrentState();
                                }

                                Binding {
                                    target: modeSegmented
                                    property: "value"
                                    value: stateView.localMode
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }

                        SettingRow {
                            objectName: "rowSnappingLayout"
                            visible: stateView.isSnapping
                            text: PlacementI18n.i18n("Snapping layout")

                            Style.ComboBox {
                                id: snappingSelector

                                objectName: "snappingLayoutCombo"
                                width: 260
                                model: stateView._snappingOptions.map(o => o.text)
                                Accessible.name: PlacementI18n.i18n("Snapping layout")
                                onModelChanged: {
                                    if (!popup.visible && count > 0)
                                        currentIndex = stateView._snappingIndex;
                                }
                                onActivated: idx => {
                                    const entry = stateView._snappingOptions[idx];
                                    const id = entry ? (entry.value || "") : "";
                                    stateView.localLayoutId = id;
                                    stateView.localLayoutCleared = (id === "");
                                    stateView.localLayoutTouched = true;
                                    root._stageCurrentState();
                                }

                                Binding {
                                    target: snappingSelector
                                    property: "currentIndex"
                                    value: stateView._snappingIndex
                                    when: !snappingSelector.popup.visible
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }

                        SettingRow {
                            objectName: "rowTilingAlgorithm"
                            visible: stateView.isTiling
                            text: PlacementI18n.i18n("Tiling algorithm")

                            Style.ComboBox {
                                id: tilingSelector

                                objectName: "tilingAlgorithmCombo"
                                width: 260
                                model: stateView._tilingOptions.map(o => o.text)
                                Accessible.name: PlacementI18n.i18n("Tiling algorithm")
                                onModelChanged: {
                                    if (!popup.visible && count > 0)
                                        currentIndex = stateView._tilingIndex;
                                }
                                onActivated: idx => {
                                    const entry = stateView._tilingOptions[idx];
                                    const id = entry ? (entry.value || "") : "";
                                    if (id.startsWith(root._autotilePrefix))
                                        stateView.localAlgorithmId = id.substring(root._autotilePrefix.length);
                                    else
                                        stateView.localAlgorithmId = id;
                                    stateView.localAlgorithmCleared = (id === "");
                                    stateView.localAlgorithmTouched = true;
                                    root._stageCurrentState();
                                }

                                Binding {
                                    target: tilingSelector
                                    property: "currentIndex"
                                    value: stateView._tilingIndex
                                    when: !tilingSelector.popup.visible
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }

                        SettingRow {
                            objectName: "rowScrollingTemplate"
                            visible: stateView.isScrolling
                            text: PlacementI18n.i18n("Scrolling template")

                            Style.ComboBox {
                                id: templateSelector

                                objectName: "scrollingTemplateCombo"
                                width: 260
                                model: stateView._templateOptions.map(o => o.text)
                                Accessible.name: PlacementI18n.i18n("Scrolling template")
                                onModelChanged: {
                                    if (!popup.visible && count > 0)
                                        currentIndex = stateView._templateIndex;
                                }
                                onActivated: idx => {
                                    const entry = stateView._templateOptions[idx];
                                    stateView.localTemplateId = entry ? (entry.value || "") : "";
                                    stateView.localTemplateTouched = true;
                                    root._stageCurrentState();
                                }

                                Binding {
                                    target: templateSelector
                                    property: "currentIndex"
                                    value: stateView._templateIndex
                                    when: !templateSelector.popup.visible
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }
                    }

                    InlineMessage {
                        objectName: "missingSnappingLayoutBanner"
                        width: parent.width
                        kind: "info"
                        text: PlacementI18n.i18n("This monitor uses %1, which is not in your layout list.", (stateView.screenState && stateView.screenState.layoutName) || stateView.localLayoutId)
                        visible: stateView.isSnapping && snappingSelector.currentIndex === -1 && snappingSelector.count > 2
                    }

                    InlineMessage {
                        objectName: "missingTilingAlgorithmBanner"
                        width: parent.width
                        kind: "info"
                        text: PlacementI18n.i18n("This monitor uses %1, which is not in your algorithm list.", (stateView.screenState && stateView.screenState.algorithmName) || stateView.localAlgorithmId)
                        visible: stateView.isTiling && tilingSelector.currentIndex === -1 && tilingSelector.count > 2
                    }

                    InlineMessage {
                        objectName: "scrollingModeExplainerBanner"
                        width: parent.width
                        kind: "info"
                        visible: stateView.isScrolling
                        text: {
                            const strip = stateView.scrollingEmptyCaption === "" ? PlacementI18n.i18n("Scrolling mode arranges windows in resizable columns on an endless strip, with no zone layout. Windows are numbered in order, and Snap to Zone reaches the first nine.") : PlacementI18n.i18n("Scrolling mode arranges windows in resizable columns on an endless strip, with no zone layout.");
                            let template;
                            if (stateView.scrollingTemplateId === root._noTemplateToken)
                                template = PlacementI18n.i18n("This screen uses no template, so columns follow the built-in width and height steps.");
                            else if (stateView.scrollingTemplateName.length > 0)
                                template = PlacementI18n.i18n("This screen uses the %1 template, which sets its starting columns and the width and height presets.", stateView.scrollingTemplateName);
                            else if (stateView.scrollingTemplateId.length > 0) {
                                template = PlacementI18n.i18n("This screen is pinned to a template no longer in your list, so columns follow the built-in width and height steps.");
                                if (!stateView.localTemplateTouched)
                                    template += " " + PlacementI18n.i18n("Pick another template to replace it.");
                            } else
                                template = PlacementI18n.i18n("This screen has no template of its own, so it follows the default from Scrolling \u2192 Templates.");
                            if (stateView.blueprintTotal <= 0)
                                return strip + " " + template;

                            const seed = stateView.blueprintUsed >= stateView.blueprintTotal ? PlacementI18n.i18n("Every starting column is in use, so new columns open at the template's own width.") : PlacementI18n.i18n("This screen has used %1 of %2 starting columns, and the rest shape the next ones you open.", stateView.blueprintUsed, stateView.blueprintTotal);
                            return strip + " " + template + " " + seed;
                        }
                    }
                }
            }
        }
    }
}
