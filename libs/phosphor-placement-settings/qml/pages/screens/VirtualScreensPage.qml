// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings as Settings
import Phosphor.Style as Style
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Settings page for virtual screen configuration.
 *
 * Allows splitting a physical monitor into multiple virtual screens using a
 * columns-by-rows grid model. Supports horizontal-only splits, vertical-only
 * splits, and full grids (such as 2x2). Changes are staged through the
 * `virtualScreens` part of the page and flushed to the daemon on Apply.
 */
Item {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context.
    required property QtObject controller
    required property ApplicationController settingsApp
    readonly property QtObject scope: root.controller.parts.scope
    readonly property QtObject virtualScreens: root.controller.parts.virtualScreens

    // ── Internal state ───────────────────────────────────────────────────
    readonly property int _maxVirtualScreens: 10
    property string _selectedScreen: ""
    // Array of {x, y, width, height, displayName}: staged virtual screen definitions (row-major order)
    property var _pendingScreens: []
    // Array of {x, y, width, height, displayName}: last-saved virtual screen definitions
    property var _savedScreens: []
    readonly property int _fallbackScreenWidth: 1920
    readonly property int _fallbackScreenHeight: 1080
    property int _screenWidth: _fallbackScreenWidth
    property int _screenHeight: _fallbackScreenHeight
    property int _columns: 1
    property int _rows: 1
    property bool _isGrid: true
    property bool _geometrySettled: false
    property bool _syncingSpinBoxes: false
    property bool _suppressRegionCommit: false

    readonly property var _presets: [
        {
            "label": PlacementI18n.i18n("50% / 50%"),
            "detail": PlacementI18n.i18n("Horizontal"),
            "regions": root._horizontalRegions([50, 50], [PlacementI18n.i18n("Left"), PlacementI18n.i18n("Right")])
        },
        {
            "label": PlacementI18n.i18n("60% / 40%"),
            "detail": PlacementI18n.i18n("Horizontal"),
            "regions": root._horizontalRegions([60, 40], [PlacementI18n.i18n("Main"), PlacementI18n.i18n("Side")])
        },
        {
            "label": PlacementI18n.i18n("33% / 33% / 33%"),
            "detail": PlacementI18n.i18n("Horizontal"),
            "regions": root._horizontalRegions([33.3, 33.4, 33.3], [PlacementI18n.i18n("Left"), PlacementI18n.i18n("Center"), PlacementI18n.i18n("Right")])
        },
        {
            "label": PlacementI18n.i18n("40% / 20% / 40%"),
            "detail": PlacementI18n.i18n("Horizontal"),
            "regions": root._horizontalRegions([40, 20, 40], [PlacementI18n.i18n("Left"), PlacementI18n.i18n("Center"), PlacementI18n.i18n("Right")])
        },
        {
            "label": PlacementI18n.i18n("50% / 50%"),
            "detail": PlacementI18n.i18n("Vertical"),
            "regions": root._gridRegions(1, 2, [PlacementI18n.i18n("Top"), PlacementI18n.i18n("Bottom")])
        },
        {
            "label": PlacementI18n.i18n("50% / 50%"),
            "detail": PlacementI18n.i18n("Grid"),
            "regions": root._gridRegions(2, 2, [PlacementI18n.i18n("Top-Left"), PlacementI18n.i18n("Top-Right"), PlacementI18n.i18n("Bottom-Left"), PlacementI18n.i18n("Bottom-Right")])
        },
        {
            "label": PlacementI18n.i18n("33% / 33% / 33%"),
            "detail": PlacementI18n.i18n("Grid"),
            "regions": root._gridRegions(3, 2, [PlacementI18n.i18n("Top-Left"), PlacementI18n.i18n("Top-Center"), PlacementI18n.i18n("Top-Right"), PlacementI18n.i18n("Bottom-Left"), PlacementI18n.i18n("Bottom-Center"), PlacementI18n.i18n("Bottom-Right")])
        },
        {
            "label": PlacementI18n.i18n("60% / 40%"),
            "detail": PlacementI18n.i18n("Grid"),
            "regions": [
                {
                    "x": 0,
                    "y": 0,
                    "width": 0.6,
                    "height": 0.5,
                    "displayName": PlacementI18n.i18n("Top-Main")
                },
                {
                    "x": 0.6,
                    "y": 0,
                    "width": 0.4,
                    "height": 0.5,
                    "displayName": PlacementI18n.i18n("Top-Side")
                },
                {
                    "x": 0,
                    "y": 0.5,
                    "width": 0.6,
                    "height": 0.5,
                    "displayName": PlacementI18n.i18n("Bottom-Main")
                },
                {
                    "x": 0.6,
                    "y": 0.5,
                    "width": 0.4,
                    "height": 0.5,
                    "displayName": PlacementI18n.i18n("Bottom-Side")
                }
            ]
        }
    ]

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _parseCountSpin(text: string, locale, fallback: int, minVal: int, maxVal: int): int {
        const trimmed = text.trim();
        if (trimmed === "")
            return fallback;
        try {
            const parsed = Number.fromLocaleString(locale, trimmed);
            if (isFinite(parsed))
                return Math.max(minVal, Math.min(maxVal, Math.round(parsed)));
        } catch (e) {}
        return fallback;
    }

    function _syncSpinBox(spin, targetValue: int): void {
        if (!spin)
            return;
        try {
            root._syncingSpinBoxes = true;
            spin.value = targetValue;
            if (spin.contentItem && spin.contentItem.text !== undefined)
                spin.contentItem.text = Qt.binding(() => spin.displayText);
            spin.focus = false;
        } finally {
            root._syncingSpinBoxes = false;
        }
    }

    function _syncAllSpinBoxes(): void {
        _syncSpinBox(columnsSpinBox, root._columns);
        _syncSpinBox(rowsSpinBox, root._rows);
    }

    function _clearRegionFieldFocus(): void {
        if (!regionRepeater)
            return;
        try {
            root._suppressRegionCommit = true;
            for (let i = 0; i < regionRepeater.count; i++) {
                const row = regionRepeater.itemAt(i);
                if (row && row.nameField)
                    row.nameField.focus = false;
            }
        } finally {
            root._suppressRegionCommit = false;
        }
    }

    function _refreshConfig(): void {
        if (_selectedScreen === "")
            return;

        _clearRegionFieldFocus();
        if (root.virtualScreens.hasStagedConfig(_selectedScreen))
            _pendingScreens = root.virtualScreens.stagedConfig(_selectedScreen);
        else
            _pendingScreens = root.virtualScreens.savedConfig(_selectedScreen);
        _savedScreens = root.virtualScreens.savedConfig(_selectedScreen);
        _detectGrid();
        _syncAllSpinBoxes();
    }

    function _deepCopy(arr) {
        return JSON.parse(JSON.stringify(arr));
    }

    function _stageCurrentConfig(): void {
        if (_selectedScreen === "" || _pendingScreens.length === 0)
            return;

        root.virtualScreens.stage(_selectedScreen, _pendingScreens);
    }

    function _renameRegion(regionIndex: int, newName: string): void {
        const screens = _deepCopy(_pendingScreens);
        if (regionIndex < 0 || regionIndex >= screens.length)
            return;
        if ((screens[regionIndex].displayName || "") === newName)
            return;
        screens[regionIndex].displayName = newName;
        _pendingScreens = screens;
        _stageCurrentConfig();
    }

    function _detectGridOf(screensArray) {
        if (screensArray.length <= 1)
            return {
                "cols": 1,
                "rows": 1,
                "isGrid": true
            };
        const tol = 0.01;
        const xStarts = [];
        const yStarts = [];
        for (let i = 0; i < screensArray.length; i++) {
            const s = screensArray[i];
            let foundX = false;
            for (let j = 0; j < xStarts.length; j++) {
                if (Math.abs(xStarts[j] - s.x) < tol) {
                    foundX = true;
                    break;
                }
            }
            if (!foundX)
                xStarts.push(s.x);

            let foundY = false;
            for (let k = 0; k < yStarts.length; k++) {
                if (Math.abs(yStarts[k] - s.y) < tol) {
                    foundY = true;
                    break;
                }
            }
            if (!foundY)
                yStarts.push(s.y);
        }
        const detectedCols = xStarts.length;
        const detectedRows = yStarts.length;
        if (detectedCols * detectedRows === screensArray.length) {
            xStarts.sort(function (a, b) {
                return a - b;
            });
            yStarts.sort(function (a, b) {
                return a - b;
            });
            let rowMajor = true;
            for (let m = 0; m < screensArray.length; m++) {
                const expX = xStarts[m % detectedCols];
                const expY = yStarts[Math.floor(m / detectedCols)];
                if (Math.abs(screensArray[m].x - expX) >= tol || Math.abs(screensArray[m].y - expY) >= tol) {
                    rowMajor = false;
                    break;
                }
            }
            return {
                "cols": detectedCols,
                "rows": detectedRows,
                "isGrid": rowMajor
            };
        }
        return {
            "cols": screensArray.length,
            "rows": 1,
            "isGrid": false
        };
    }

    function _detectGrid(): void {
        const grid = _detectGridOf(_pendingScreens);
        _columns = grid.cols;
        _rows = grid.rows;
        _isGrid = grid.isGrid;
    }

    function _horizontalRegions(ratios, names) {
        const regions = [];
        let xPos = 0;
        for (let i = 0; i < ratios.length; i++) {
            const w = (i === ratios.length - 1) ? (1 - xPos) : (ratios[i] / 100);
            regions.push({
                "x": xPos,
                "y": 0,
                "width": w,
                "height": 1,
                "displayName": names[i] || ""
            });
            xPos += w;
        }
        return regions;
    }

    function _gridRegions(cols, rows, names) {
        const regions = [];
        const cw = 1 / cols;
        const rh = 1 / rows;
        for (let r = 0; r < rows; r++) {
            for (let c = 0; c < cols; c++) {
                const idx = r * cols + c;
                regions.push({
                    "x": c * cw,
                    "y": r * rh,
                    "width": (c === cols - 1) ? (1 - c * cw) : cw,
                    "height": (r === rows - 1) ? (1 - r * rh) : rh,
                    "displayName": (names && idx < names.length) ? names[idx] : ""
                });
            }
        }
        return regions;
    }

    function _loadPreset(regions): void {
        _clearRegionFieldFocus();
        _pendingScreens = regions;
        _detectGrid();
        _syncAllSpinBoxes();
        _stageCurrentConfig();
    }

    function _updateScreenGeometry(): void {
        if (!root._geometrySettled)
            Qt.callLater(function () {
                if (root)
                    root._geometrySettled = true;
            });

        const screens = root.scope.screens;
        for (let i = 0; i < screens.length; i++) {
            if (screens[i].name === _selectedScreen) {
                const w = screens[i].width;
                const h = screens[i].height;
                if (w && h) {
                    _screenWidth = w;
                    _screenHeight = h;
                    return;
                }
                break;
            }
        }
        const prefix = _selectedScreen + "/vs:";
        const children = [];
        for (let j = 0; j < screens.length; j++) {
            const name = screens[j].name || "";
            if (name.indexOf(prefix) === 0 && screens[j].width && screens[j].height)
                children.push({
                    "w": screens[j].width,
                    "h": screens[j].height
                });
        }
        if (children.length === 0) {
            _screenWidth = _fallbackScreenWidth;
            _screenHeight = _fallbackScreenHeight;
            return;
        }
        const rowHeights = [];
        const rowWidths = [];
        for (let ci = 0; ci < children.length; ci++) {
            const ch = children[ci].h;
            let found = false;
            for (let ri = 0; ri < rowHeights.length; ri++) {
                if (Math.abs(rowHeights[ri] - ch) < 2) {
                    rowWidths[ri] += children[ci].w;
                    found = true;
                    break;
                }
            }
            if (!found) {
                rowHeights.push(ch);
                rowWidths.push(children[ci].w);
            }
        }
        const appliedGrid = _detectGridOf(_savedScreens);
        if (rowHeights.length === 1 && appliedGrid.rows > 1 && appliedGrid.cols > 0) {
            _screenWidth = Math.round(rowWidths[0] / appliedGrid.rows);
            _screenHeight = rowHeights[0] * appliedGrid.rows;
            return;
        }
        let maxRowW = 0;
        for (let rw = 0; rw < rowWidths.length; rw++) {
            if (rowWidths[rw] > maxRowW)
                maxRowW = rowWidths[rw];
        }
        let totalH = 0;
        for (let rhi = 0; rhi < rowHeights.length; rhi++)
            totalH += rowHeights[rhi];
        if (maxRowW > 0 && totalH > 0) {
            _screenWidth = maxRowW;
            _screenHeight = totalH;
        } else {
            _screenWidth = _fallbackScreenWidth;
            _screenHeight = _fallbackScreenHeight;
        }
    }

    function _redistributeGrid(cols, rows): void {
        if (cols <= 0 || rows <= 0)
            return;

        const total = cols * rows;
        if (total <= 1) {
            _clearRegionFieldFocus();
            root.virtualScreens.stageRemoval(_selectedScreen);
            root._refreshConfig();
            return;
        }
        if (total > _maxVirtualScreens)
            return;

        _clearRegionFieldFocus();
        const screens = [];
        const cw = 1 / cols;
        const rh = 1 / rows;
        for (let r = 0; r < rows; r++) {
            for (let c = 0; c < cols; c++) {
                const idx = r * cols + c;
                let existingName = "";
                if (idx < _pendingScreens.length)
                    existingName = _pendingScreens[idx].displayName || "";

                screens.push({
                    "x": c * cw,
                    "y": r * rh,
                    "width": (c === cols - 1) ? (1 - c * cw) : cw,
                    "height": (r === rows - 1) ? (1 - r * rh) : rh,
                    "displayName": existingName
                });
            }
        }
        _pendingScreens = screens;
        _columns = cols;
        _rows = rows;
        _isGrid = true;
        _stageCurrentConfig();
    }

    function _moveColumnDivider(colIndex, newXFraction): void {
        if (!_isGrid)
            return;
        if (colIndex < 0 || colIndex >= _columns - 1)
            return;

        const screens = _deepCopy(_pendingScreens);
        const minW = 0.05;
        const leftStart = screens[colIndex].x;
        const rightEnd = screens[colIndex + 1].x + screens[colIndex + 1].width;
        const minX = leftStart + minW;
        const maxX = rightEnd - minW;
        if (minX > maxX)
            return;
        const newDivPos = Math.max(minX, Math.min(maxX, newXFraction));
        const newLeftWidth = newDivPos - leftStart;
        const newRightWidth = rightEnd - newDivPos;
        for (let r = 0; r < _rows; r++) {
            const leftIdx = r * _columns + colIndex;
            const rightIdx = r * _columns + colIndex + 1;
            screens[leftIdx].width = newLeftWidth;
            screens[rightIdx].x = newDivPos;
            screens[rightIdx].width = newRightWidth;
        }
        _pendingScreens = screens;
        _stageCurrentConfig();
    }

    function _moveRowDivider(rowIndex, newYFraction): void {
        if (!_isGrid)
            return;
        if (rowIndex < 0 || rowIndex >= _rows - 1)
            return;

        const screens = _deepCopy(_pendingScreens);
        const minH = 0.05;
        const topStart = screens[rowIndex * _columns].y;
        const bottomEnd = screens[(rowIndex + 1) * _columns].y + screens[(rowIndex + 1) * _columns].height;
        const minY = topStart + minH;
        const maxY = bottomEnd - minH;
        if (minY > maxY)
            return;
        const newDivPos = Math.max(minY, Math.min(maxY, newYFraction));
        const newTopHeight = newDivPos - topStart;
        const newBottomHeight = bottomEnd - newDivPos;
        for (let c = 0; c < _columns; c++) {
            const topIdx = rowIndex * _columns + c;
            const bottomIdx = (rowIndex + 1) * _columns + c;
            screens[topIdx].height = newTopHeight;
            screens[bottomIdx].y = newDivPos;
            screens[bottomIdx].height = newBottomHeight;
        }
        _pendingScreens = screens;
        _stageCurrentConfig();
    }

    function _matchesPreset(regions): bool {
        if (_pendingScreens.length !== regions.length)
            return false;

        for (let i = 0; i < regions.length; i++) {
            if (Math.abs(_pendingScreens[i].x - regions[i].x) > 0.01)
                return false;
            if (Math.abs(_pendingScreens[i].y - regions[i].y) > 0.01)
                return false;
            if (Math.abs(_pendingScreens[i].width - regions[i].width) > 0.01)
                return false;
            if (Math.abs(_pendingScreens[i].height - regions[i].height) > 0.01)
                return false;
        }
        return true;
    }

    function _toPhysicalId(name): string {
        return root.scope.physicalScreenId(name);
    }

    function _autoSelectScreen(): void {
        const screens = root.scope.screens;
        for (let i = 0; i < screens.length; i++) {
            if (screens[i].isPrimary) {
                _selectedScreen = _toPhysicalId(screens[i].name || "");
                return;
            }
        }
        if (screens.length > 0)
            _selectedScreen = _toPhysicalId(screens[0].name || "");
    }

    function _screenStillPresent(physId): bool {
        const arr = root.scope.screens || [];
        for (let i = 0; i < arr.length; i++) {
            if (root._toPhysicalId(arr[i].name || "") === physId)
                return true;
        }
        return false;
    }

    Component.onCompleted: {
        if (!_selectedScreen && root.scope.screens.length > 0)
            _autoSelectScreen();
    }

    on_SelectedScreenChanged: {
        _refreshConfig();
        _updateScreenGeometry();
    }

    Connections {
        target: root.scope

        function onScreensChanged() {
            const before = root._selectedScreen;
            if (before !== "" && !root._screenStillPresent(before))
                root._selectedScreen = "";
            if (root._selectedScreen === "" && root.scope.screens.length > 0)
                root._autoSelectScreen();
            if (root._selectedScreen === before) {
                root._refreshConfig();
                root._updateScreenGeometry();
            }
        }
    }

    Connections {
        target: root.virtualScreens

        function onStagingChanged() {
            root._refreshConfig();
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
                objectName: "virtualScreensIntroBanner"
                width: parent.width
                kind: "info"
                text: PlacementI18n.i18n("Split a physical monitor into multiple virtual screens. Each virtual screen gets its own zone layout and acts as an independent display.")
            }

            // ── Monitor picker ───────────────────────────────────────────
            SettingSection {
                objectName: "sectionVirtualScreenMonitor"
                text: PlacementI18n.i18n("Monitor")

                Rectangle {
                    width: parent.width
                    visible: root.scope.screens.length > 0
                    implicitHeight: displayMap.implicitHeight + 2 * Metrics.padCard
                    height: implicitHeight
                    radius: Metrics.radiusCard
                    color: Theme.card

                    DisplayMap {
                        id: displayMap

                        objectName: "virtualScreensDisplayMap"
                        x: Metrics.padCard
                        y: Metrics.padCard
                        width: Math.max(0, parent.width - 2 * Metrics.padCard)
                        appSettings: root.scope
                        showAll: false
                        physicalOnly: true
                        selectedScreenName: root._selectedScreen
                        onScreenPicked: name => {
                            if (name)
                                root._selectedScreen = name;
                        }
                    }
                }

                InlineMessage {
                    objectName: "virtualScreensNoMonitorsBanner"
                    width: parent.width
                    kind: "info"
                    text: PlacementI18n.i18n("No monitors are connected.")
                    visible: root.scope.screens.length === 0
                }
            }

            // ── Preview ──────────────────────────────────────────────────
            SettingSection {
                objectName: "sectionVirtualScreenPreview"
                text: PlacementI18n.i18n("Preview")

                Rectangle {
                    id: previewCard

                    width: parent.width
                    implicitHeight: previewColumn.implicitHeight + 2 * Metrics.padCard
                    height: implicitHeight
                    radius: Metrics.radiusCard
                    color: Theme.card

                    Column {
                        id: previewColumn

                        x: Metrics.padCard
                        y: Metrics.padCard
                        width: Math.max(0, previewCard.width - 2 * Metrics.padCard)
                        spacing: Metrics.space12

                        Text {
                            objectName: "virtualScreensSummaryText"
                            width: parent.width
                            elide: Text.ElideRight
                            textFormat: Text.PlainText
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textLabel
                            font.weight: Metrics.weightBody
                            text: {
                                const orient = root._screenHeight > root._screenWidth ? PlacementI18n.i18nc("@label screen orientation", "Portrait") : PlacementI18n.i18nc("@label screen orientation", "Landscape");
                                const res = PlacementI18n.i18nc("@info screen resolution in pixels", "%1\u00d7%2 px", root._screenWidth, root._screenHeight) + " \u00b7 " + orient;
                                const count = root._pendingScreens.length;
                                if (count > 1) {
                                    if (root._rows > 1)
                                        return res + " \u00b7 " + PlacementI18n.i18np("%1\u00d7%2 Grid (%n screen)", "%1\u00d7%2 Grid (%n screens)", count).arg(root._columns).arg(root._rows);
                                    return res + " \u00b7 " + PlacementI18n.i18n("%1-Way Split", count);
                                }
                                if (count === 1)
                                    return res + " \u00b7 " + PlacementI18n.i18n("Single Region");
                                return res;
                            }
                        }

                        VirtualScreenPreview {
                            id: previewRect

                            readonly property real _availWidth: Math.max(120, Math.min(previewColumn.width, 540))
                            readonly property real _maxHeight: 260
                            readonly property real _fitScale: (root._screenWidth > 0 && root._screenHeight > 0) ? Math.min(_availWidth / root._screenWidth, _maxHeight / root._screenHeight) : 0

                            objectName: "virtualScreenPreview"
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: _fitScale > 0 ? Math.round(root._screenWidth * _fitScale) : _availWidth
                            height: _fitScale > 0 ? Math.round(root._screenHeight * _fitScale) : Math.round(_availWidth * 9 / 16)
                            pendingScreens: root._pendingScreens
                            screenWidth: root._screenWidth
                            screenHeight: root._screenHeight
                            columns: root._columns
                            rows: root._rows
                            isGrid: root._isGrid
                            onColumnDividerMoved: (colIndex, newFraction) => root._moveColumnDivider(colIndex, newFraction)
                            onRowDividerMoved: (rowIndex, newFraction) => root._moveRowDivider(rowIndex, newFraction)

                            Behavior on width {
                                enabled: root._geometrySettled
                                FlowSpring {}
                            }

                            Behavior on height {
                                enabled: root._geometrySettled
                                FlowSpring {}
                            }
                        }
                    }
                }
            }

            // ── Presets ──────────────────────────────────────────────────
            SettingSection {
                objectName: "sectionVirtualScreenPresets"
                text: PlacementI18n.i18n("Presets")

                Grid {
                    id: presetGrid

                    readonly property int _cols: width >= 520 ? 2 : 1
                    readonly property real _cellWidth: Math.max(120, Math.floor((width - (_cols - 1) * columnSpacing) / _cols))

                    width: parent.width
                    columns: _cols
                    columnSpacing: Metrics.gap
                    rowSpacing: Metrics.gap

                    Repeater {
                        model: root._presets

                        delegate: T.AbstractButton {
                            id: presetCard

                            required property var modelData
                            required property int index
                            readonly property bool active: root._matchesPreset(presetCard.modelData.regions)

                            objectName: "presetCard_" + index
                            width: presetGrid._cellWidth
                            implicitHeight: presetContent.implicitHeight + 2 * Metrics.space12
                            height: implicitHeight
                            enabled: root._selectedScreen !== ""
                            hoverEnabled: true
                            checked: active
                            Accessible.role: Accessible.RadioButton
                            Accessible.name: PlacementI18n.i18n("Preset: %1 %2", presetCard.modelData.label, presetCard.modelData.detail)
                            Accessible.checked: active
                            Keys.onReturnPressed: presetCard.clicked()
                            Keys.onEnterPressed: presetCard.clicked()
                            onClicked: root._loadPreset(presetCard.modelData.regions.map(function (r) {
                                return {
                                    "x": r.x,
                                    "y": r.y,
                                    "width": r.width,
                                    "height": r.height,
                                    "displayName": r.displayName
                                };
                            }))

                            background: Rectangle {
                                radius: Metrics.radiusCard
                                color: presetCard.active ? Theme.tint(Theme.accent, 0.14) : presetCard.hovered ? Theme.track : Theme.card
                                border.width: presetCard.active ? Metrics.focusWidth : Metrics.lineWidth
                                border.color: presetCard.active ? Theme.accent : Theme.line

                                Behavior on color {
                                    Tint {}
                                }
                                Behavior on border.color {
                                    Tint {}
                                }

                                FocusRing {
                                    target: presetCard
                                    around: parent.radius
                                }
                            }

                            contentItem: Item {
                                Row {
                                    id: presetContent

                                    x: Metrics.space12
                                    y: Metrics.space12
                                    width: Math.max(0, parent.width - 2 * Metrics.space12)
                                    spacing: Metrics.space12

                                    Rectangle {
                                        id: thumbWell

                                        width: 84
                                        height: 48
                                        anchors.verticalCenter: parent.verticalCenter
                                        radius: Metrics.radiusInner
                                        color: Theme.desktop
                                        border.width: presetCard.active ? Metrics.markEdge : Metrics.lineWidth
                                        border.color: presetCard.active ? Theme.accent : Theme.line

                                        LayoutPreview {
                                            readonly property bool _sized: width > 0 && height > 0

                                            x: Metrics.space4
                                            y: Metrics.space4
                                            width: Math.max(0, thumbWell.width - 2 * Metrics.space4)
                                            height: Math.max(0, thumbWell.height - 2 * Metrics.space4)
                                            gap: 1
                                            radius: 2
                                            windowColor: Theme.field
                                            windows: _sized ? presetCard.modelData.regions.map(function (r) {
                                                return {
                                                    "x": r.x,
                                                    "y": r.y,
                                                    "w": r.width,
                                                    "h": r.height,
                                                    "selected": presetCard.active
                                                };
                                            }) : []
                                        }
                                    }

                                    Column {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: Math.max(0, presetContent.width - thumbWell.width - presetContent.spacing)
                                        spacing: Metrics.space2

                                        Text {
                                            width: parent.width
                                            text: presetCard.modelData.label
                                            textFormat: Text.PlainText
                                            elide: Text.ElideRight
                                            color: Theme.text
                                            font.family: Metrics.fontUi
                                            font.pixelSize: Metrics.textBody
                                            font.weight: Metrics.weightStrong
                                        }

                                        Text {
                                            width: parent.width
                                            text: presetCard.modelData.detail
                                            textFormat: Text.PlainText
                                            elide: Text.ElideRight
                                            color: Theme.muted
                                            font.family: Metrics.fontUi
                                            font.pixelSize: Metrics.textLabel
                                            font.weight: Metrics.weightBody
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // ── Custom split ─────────────────────────────────────────────
            SettingSection {
                objectName: "sectionCustomSplit"
                text: PlacementI18n.i18n("Custom split")

                trailing: Style.Button {
                    id: equalizeButton

                    objectName: "equalizeButton"
                    text: PlacementI18n.i18n("Equalize")
                    icon.name: "equalize"
                    flat: true
                    enabled: root._selectedScreen !== "" && root._pendingScreens.length > 1
                    Accessible.name: PlacementI18n.i18n("Equalize virtual screen sizes")
                    onClicked: {
                        root._redistributeGrid(root._columns, root._rows);
                        root._syncAllSpinBoxes();
                    }

                    Style.ToolTip {
                        visible: equalizeButton.hovered
                        delay: 500
                        text: PlacementI18n.i18n("Reset all splits to equal sizes")
                    }
                }

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        objectName: "rowColumns"
                        text: PlacementI18n.i18n("Columns")

                        Style.SpinBox {
                            id: columnsSpinBox

                            objectName: "columnsSpinBox"
                            width: 132
                            from: 1
                            to: Math.max(1, Math.floor(root._maxVirtualScreens / Math.max(1, root._rows)))
                            editable: true
                            validator: null
                            enabled: root._selectedScreen !== ""
                            valueFromText: (text, locale) => root._parseCountSpin(text, locale, columnsSpinBox.value, columnsSpinBox.from, columnsSpinBox.to)
                            Accessible.name: PlacementI18n.i18n("Number of columns")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                const newCols = value;
                                const maxRows = Math.max(1, Math.floor(root._maxVirtualScreens / newCols));
                                const newRows = Math.min(root._rows, maxRows);
                                root._redistributeGrid(newCols, newRows);
                                root._syncSpinBox(rowsSpinBox, root._rows);
                            }

                            Binding {
                                target: columnsSpinBox
                                property: "value"
                                value: root._columns
                                when: !columnsSpinBox.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        objectName: "rowRows"
                        text: PlacementI18n.i18n("Rows")

                        Style.SpinBox {
                            id: rowsSpinBox

                            objectName: "rowsSpinBox"
                            width: 132
                            from: 1
                            to: Math.max(1, Math.floor(root._maxVirtualScreens / Math.max(1, root._columns)))
                            editable: true
                            validator: null
                            enabled: root._selectedScreen !== ""
                            valueFromText: (text, locale) => root._parseCountSpin(text, locale, rowsSpinBox.value, rowsSpinBox.from, rowsSpinBox.to)
                            Accessible.name: PlacementI18n.i18n("Number of rows")
                            onValueModified: {
                                if (root._syncingSpinBoxes)
                                    return;
                                const newRows = value;
                                const maxCols = Math.max(1, Math.floor(root._maxVirtualScreens / newRows));
                                const newCols = Math.min(root._columns, maxCols);
                                root._redistributeGrid(newCols, newRows);
                                root._syncSpinBox(columnsSpinBox, root._columns);
                            }

                            Binding {
                                target: rowsSpinBox
                                property: "value"
                                value: root._rows
                                when: !rowsSpinBox.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }

                // Per-region name and dimensions list.
                SettingGroup {
                    objectName: "virtualScreenRegionsGroup"
                    width: parent.width
                    visible: root._pendingScreens.length > 0

                    Repeater {
                        id: regionRepeater

                        model: root._pendingScreens.length

                        Item {
                            id: regionRow

                            required property int index
                            readonly property var regionData: index >= 0 && index < root._pendingScreens.length ? root._pendingScreens[index] : null
                            readonly property Item nameField: regionNameField

                            objectName: "virtualScreenRegionRow_" + index
                            width: parent ? parent.width : 0
                            implicitHeight: Math.max(Metrics.rowHeight, regionNameField.implicitHeight + 2 * Metrics.space8)
                            height: implicitHeight

                            Rectangle {
                                width: parent.width
                                height: Metrics.lineWidth
                                color: Theme.line
                                visible: regionRow.index > 0
                            }

                            Text {
                                id: indexLabel

                                anchors.left: parent.left
                                anchors.verticalCenter: parent.verticalCenter
                                width: 24
                                horizontalAlignment: Text.AlignRight
                                text: (regionRow.index + 1) + "."
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontMono
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                            }

                            Style.TextField {
                                id: regionNameField

                                objectName: "regionNameField_" + regionRow.index
                                anchors.left: indexLabel.right
                                anchors.leftMargin: Metrics.space8
                                anchors.right: pctLabel.left
                                anchors.rightMargin: Metrics.space12
                                anchors.verticalCenter: parent.verticalCenter
                                height: Metrics.controlHeight
                                placeholderText: PlacementI18n.i18n("Screen %1", regionRow.index + 1)
                                Accessible.name: PlacementI18n.i18n("Display name for virtual screen %1", regionRow.index + 1)
                                onEditingFinished: {
                                    if (root._suppressRegionCommit)
                                        return;
                                    root._renameRegion(regionRow.index, text);
                                }

                                Binding {
                                    target: regionNameField
                                    property: "text"
                                    value: regionRow.regionData ? String(regionRow.regionData.displayName || "") : ""
                                    when: !regionNameField.activeFocus
                                    restoreMode: Binding.RestoreNone
                                }
                            }

                            Text {
                                id: pctLabel

                                anchors.right: pxLabel.left
                                anchors.rightMargin: Metrics.space12
                                anchors.verticalCenter: parent.verticalCenter
                                width: root._rows > 1 ? 84 : 44
                                horizontalAlignment: Text.AlignRight
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontMono
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                                text: {
                                    if (!regionRow.regionData)
                                        return "";
                                    const wp = Math.round(regionRow.regionData.width * 100);
                                    if (root._rows > 1)
                                        return PlacementI18n.i18nc("@info virtual screen size as width by height percentages", "%1% \u00d7 %2%", wp, Math.round(regionRow.regionData.height * 100));
                                    return PlacementI18n.i18nc("@info virtual screen width as a percentage", "%1%", wp);
                                }
                            }

                            Text {
                                id: pxLabel

                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                width: root._rows > 1 ? 96 : 64
                                horizontalAlignment: Text.AlignRight
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontMono
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                                text: {
                                    if (!regionRow.regionData)
                                        return "";
                                    const wpx = Math.round(regionRow.regionData.width * root._screenWidth);
                                    if (root._rows > 1)
                                        return PlacementI18n.i18nc("@info screen resolution in pixels", "%1\u00d7%2 px", wpx, Math.round(regionRow.regionData.height * root._screenHeight));
                                    return PlacementI18n.i18nc("@info width in pixels", "%1 px", wpx);
                                }
                            }
                        }
                    }
                }

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        objectName: "rowRemoveSubdivisions"
                        text: PlacementI18n.i18n("Remove all subdivisions")

                        Style.Button {
                            id: removeSubdivisionsButton

                            objectName: "removeSubdivisionsButton"
                            text: PlacementI18n.i18n("Remove Subdivisions")
                            icon.name: "trash"
                            enabled: root._selectedScreen !== "" && (root._pendingScreens.length > 0 || root._savedScreens.length > 0)
                            Accessible.name: PlacementI18n.i18n("Remove virtual screen subdivisions")
                            onClicked: {
                                root.virtualScreens.stageRemoval(root._selectedScreen);
                                root._refreshConfig();
                            }

                            Style.ToolTip {
                                visible: removeSubdivisionsButton.hovered
                                delay: 500
                                text: PlacementI18n.i18n("Remove all virtual screen subdivisions from this monitor")
                            }
                        }
                    }
                }
            }
        }
    }
}
