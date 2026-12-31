// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Scrolling > Strip Selector: edge-triggered strip popup settings with
// per-monitor overrides (Position & Trigger, Preview Size).
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject _values: root.controller ? root.controller.values : null
    readonly property QtObject scope: root.controller && root.controller.parts ? root.controller.parts.scope : null
    readonly property QtObject overrides: root.controller && root.controller.parts ? root.controller.parts.overrides : null
    readonly property var previewSizes: root.controller && root.controller.parts ? root.controller.parts.previewSizes : ({
            "small": 140,
            "medium": 180,
            "large": 220
        })

    readonly property var _triggerDistanceMeta: root._meta("triggerDistance")
    readonly property var _previewWidthMeta: root._meta("previewWidth")
    readonly property var _previewHeightMeta: root._meta("previewHeight")

    readonly property real _screenAspectRatio: Screen.width > 0 && Screen.height > 0 ? (Screen.width / Screen.height) : (16 / 9)

    property int _rev: 0
    property var _perScreenOverrides: ({})
    property bool _hasPositionOverrides: false
    property bool _hasSizeOverrides: false

    // Preview size custom-mode latch state.
    property bool _customModeActive: false
    property bool _selfSizeWrite: false
    readonly property int _presetMatchTolerance: 5

    readonly property string _scopeScreenName: root.scope ? String(root.scope.scopeScreenName || "") : ""
    readonly property bool _isPerScreen: root._scopeScreenName !== ""

    readonly property var _screenBarItems: {
        if (!root.scope || !root.scope.screens)
            return [];
        const raw = root.scope.screens;
        const seen = {};
        const out = [];
        for (let i = 0; i < raw.length; ++i) {
            const entry = raw[i];
            if (!entry)
                continue;
            const nm = String(entry.name || "");
            const phys = root.scope.physicalScreenId ? String(root.scope.physicalScreenId(nm) || nm) : nm;
            if (phys === "" || seen[phys])
                continue;
            seen[phys] = true;
            const label = String(entry.connectorName || phys || nm);
            out.push({
                "id": phys,
                "label": label
            });
        }
        return out;
    }

    readonly property var _positionLabels: [PlacementI18n.i18n("Top-Left"), PlacementI18n.i18n("Top"), PlacementI18n.i18n("Top-Right"), PlacementI18n.i18n("Left"), PlacementI18n.i18n("Center"), PlacementI18n.i18n("Right"), PlacementI18n.i18n("Bottom-Left"), PlacementI18n.i18n("Bottom"), PlacementI18n.i18n("Bottom-Right")]

    readonly property bool _zoneSelectorEnabled: root._boolValue("scrollingZoneSelectorEnabled")
    readonly property int _effectivePosition: root._scopedIntValue("popupPosition", "Position", 1)
    readonly property int _effectiveTriggerDistance: root._scopedIntValue("triggerDistance", "TriggerDistance", 60)
    readonly property int _effectiveSizeMode: root._scopedIntValue("previewSizeMode", "SizeMode", 0)

    readonly property int _effectivePreviewWidth: {
        if (root._effectiveSizeMode === 0)
            return Math.round(Number(root.previewSizes.medium ?? 180) * (root._screenAspectRatio / (16 / 9)));
        return root._scopedIntValue("previewWidth", "PreviewWidth", Number(root.previewSizes.medium ?? 180));
    }
    readonly property int _effectivePreviewHeight: {
        if (root._effectiveSizeMode === 0)
            return Math.round(root._effectivePreviewWidth / root._screenAspectRatio);
        return root._scopedIntValue("previewHeight", "PreviewHeight", Math.round(Number(root.previewSizes.medium ?? 180) / root._screenAspectRatio));
    }

    readonly property int _selectedSize: {
        if (root._effectiveSizeMode === 0)
            return 0;
        if (root._customModeActive)
            return 4;
        const w = root._effectivePreviewWidth;
        if (Math.abs(w - Number(root.previewSizes.small ?? 140)) <= root._presetMatchTolerance)
            return 1;
        if (Math.abs(w - Number(root.previewSizes.medium ?? 180)) <= root._presetMatchTolerance)
            return 2;
        if (Math.abs(w - Number(root.previewSizes.large ?? 220)) <= root._presetMatchTolerance)
            return 3;
        return 4;
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _meta(anchor: string): var {
        return root.controller ? root.controller.meta(anchor) : ({});
    }

    function _boolValue(anchor: string): bool {
        void root._rev;
        return root._values ? Boolean(root._values[anchor]) : false;
    }

    function _scopedValue(anchor: string, overrideKey: string): var {
        void root._rev;
        if (root._scopeScreenName !== "" && root._perScreenOverrides && root._perScreenOverrides.hasOwnProperty(overrideKey))
            return root._perScreenOverrides[overrideKey];
        return root._values ? root._values[anchor] : undefined;
    }

    function _scopedIntValue(anchor: string, overrideKey: string, fallback: int): int {
        const raw = root._scopedValue(anchor, overrideKey);
        if (raw === undefined || raw === null)
            return fallback;
        const n = Number(raw);
        return isFinite(n) ? Math.round(n) : fallback;
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _setValue(anchor: string, value: var): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _writeScoped(anchor: string, overrideKey: string, value: var): void {
        if (root._scopeScreenName !== "" && root.overrides)
            root.overrides.setOverride(root._scopeScreenName, overrideKey, value);
        else
            root._setValue(anchor, value);
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _writePreviewSize(presetWidth: int): void {
        root._writeScoped("previewWidth", "PreviewWidth", presetWidth);
        const minH = Math.round(Number(root._previewHeightMeta.minimum ?? 40));
        const maxH = Math.round(Number(root._previewHeightMeta.maximum ?? 400));
        const newHeight = Math.max(minH, Math.min(maxH, Math.round(presetWidth / root._screenAspectRatio)));
        root._writeScoped("previewHeight", "PreviewHeight", newHeight);
    }

    function _reevaluateCustomMode(fromScopeSwitch: bool): void {
        if (!root || !root._customModeActive || root._selfSizeWrite)
            return;
        if (customSizeSlider.pressed)
            return;
        if (!fromScopeSwitch && customSizeSlider.activeFocus)
            return;
        if (root._effectiveSizeMode !== 1) {
            root._customModeActive = false;
            return;
        }
        const w = root._effectivePreviewWidth;
        if (Math.abs(w - Number(root.previewSizes.small ?? 140)) <= root._presetMatchTolerance || Math.abs(w - Number(root.previewSizes.medium ?? 180)) <= root._presetMatchTolerance || Math.abs(w - Number(root.previewSizes.large ?? 220)) <= root._presetMatchTolerance)
            root._customModeActive = false;
    }

    function _reevaluateAfterScopeSwitch(): void {
        if (!root)
            return;
        root._reevaluateCustomMode(true);
    }

    function _reevaluateAfterWidthChange(): void {
        if (!root)
            return;
        root._reevaluateCustomMode(false);
    }

    function _reloadPerScreenOverrides(): void {
        if (root._scopeScreenName === "" || !root.overrides) {
            root._perScreenOverrides = ({});
            root._hasPositionOverrides = false;
            root._hasSizeOverrides = false;
        } else {
            root._perScreenOverrides = root.overrides.overrides(root._scopeScreenName);
            root._hasPositionOverrides = root.overrides.hasOverrides(root._scopeScreenName, "position") === true;
            root._hasSizeOverrides = root.overrides.hasOverrides(root._scopeScreenName, "size") === true;
        }
    }

    on_ScopeScreenNameChanged: {
        root._reloadPerScreenOverrides();
        Qt.callLater(root._reevaluateAfterScopeSwitch);
    }
    on_EffectivePreviewWidthChanged: Qt.callLater(root._reevaluateAfterWidthChange)
    Component.onCompleted: root._reloadPerScreenOverrides()

    Connections {
        target: root.controller

        function onChanged(): void {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root.overrides

        function onChanged(): void {
            root._reloadPerScreenOverrides();
        }
    }

    SettingsFlickable {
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
                width: parent.width
                kind: "info"
                text: PlacementI18n.i18n("While dragging a window on a scrolling screen, move it to the configured screen edge to open a popup showing the current strip. Drop between two columns to insert a new column, onto a tabbed column to add the window as a tab, or onto the top or bottom half of a column to stack it there.")
            }

            // ── Global enable toggle ─────────────────────────────────────
            SettingGroup {
                width: parent.width

                SettingRow {
                    id: scrollingZoneSelectorEnabledRow

                    readonly property string searchAnchor: "scrollingZoneSelectorEnabled"

                    objectName: "row_scrollingZoneSelectorEnabled"
                    text: PlacementI18n.i18n("Strip selector popup")
                    modified: root._isModified(searchAnchor)
                    onReset: root._reset(searchAnchor)

                    Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, scrollingZoneSelectorEnabledRow)
                    Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, scrollingZoneSelectorEnabledRow)

                    Style.Switch {
                        id: scrollingZoneSelectorEnabledSwitch

                        objectName: "scrollingZoneSelectorEnabledSwitch"
                        Accessible.name: PlacementI18n.i18n("Enable strip selector popup")
                        onToggled: root._setValue("scrollingZoneSelectorEnabled", checked)

                        Binding {
                            target: scrollingZoneSelectorEnabledSwitch
                            property: "checked"
                            value: root._zoneSelectorEnabled
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }

            // ── Position and trigger ─────────────────────────────────────
            SettingSection {
                id: positionTriggerSection

                readonly property string searchAnchor: "positionTrigger"

                objectName: "sectionPositionTrigger"
                text: PlacementI18n.i18n("Position and trigger")
                active: root._zoneSelectorEnabled

                trailing: ScreenBar {
                    id: positionScreenBar

                    objectName: "positionScreenBar"
                    visible: root.scope !== null
                    screens: root._screenBarItems
                    currentScreen: root._scopeScreenName
                    currentScreenModified: root._hasPositionOverrides
                    label: PlacementI18n.i18n("Monitor scope")
                    onScreenPicked: screenId => {
                        if (root.scope)
                            root.scope.scopeScreenName = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        if (root.overrides)
                            root.overrides.clearOverrides(screenId, "position");
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, positionTriggerSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, positionTriggerSection)

                SettingGroup {
                    width: parent.width

                    // 3x3 visual screen position picker
                    Item {
                        width: parent.width
                        implicitHeight: positionPickerCol.implicitHeight + 2 * Metrics.space16

                        Column {
                            id: positionPickerCol

                            anchors.centerIn: parent
                            spacing: Metrics.space8

                            Rectangle {
                                id: screenFrame

                                anchors.horizontalCenter: parent.horizontalCenter
                                width: 180
                                height: 120
                                radius: Metrics.radiusCard
                                color: Theme.desktop
                                border.width: Metrics.lineWidth
                                border.color: Theme.line

                                Grid {
                                    id: positionGrid

                                    anchors.fill: parent
                                    anchors.margins: Metrics.space8
                                    columns: 3
                                    rows: 3
                                    spacing: Metrics.space6

                                    Repeater {
                                        id: positionRepeater

                                        model: 9

                                        Rectangle {
                                            id: posCell

                                            required property int index
                                            readonly property bool isCenter: posCell.index === 4
                                            readonly property bool isSelected: posCell.index === root._effectivePosition
                                            readonly property bool isTopRow: posCell.index <= 2
                                            readonly property bool isBottomRow: posCell.index >= 6
                                            readonly property bool isLeftCol: posCell.index % 3 === 0
                                            readonly property bool isRightCol: posCell.index % 3 === 2

                                            objectName: "positionCell_" + posCell.index
                                            width: (positionGrid.width - positionGrid.spacing * 2) / 3
                                            height: (positionGrid.height - positionGrid.spacing * 2) / 3
                                            radius: Metrics.radiusInner
                                            color: posCell.isSelected ? Theme.accent : (posHover.hovered && root._zoneSelectorEnabled ? Theme.hover : Theme.field)
                                            border.width: posCell.isSelected ? Metrics.markEdge : Metrics.lineWidth
                                            border.color: posCell.isSelected ? Theme.accent : Theme.line
                                            activeFocusOnTab: root._zoneSelectorEnabled

                                            Accessible.role: Accessible.RadioButton
                                            Accessible.name: root._positionLabels[posCell.index]
                                            Accessible.checkable: true
                                            Accessible.checked: posCell.isSelected
                                            Accessible.focusable: true
                                            Accessible.onPressAction: {
                                                if (root._zoneSelectorEnabled) {
                                                    posCell.forceActiveFocus();
                                                    root._writeScoped("popupPosition", "Position", posCell.index);
                                                }
                                            }

                                            Behavior on color {
                                                Tint {}
                                            }

                                            FocusRing {
                                                target: posCell
                                                around: posCell.radius
                                                visible: posCell.activeFocus
                                            }

                                            HoverHandler {
                                                id: posHover
                                            }

                                            Keys.onReturnPressed: event => {
                                                if (root._zoneSelectorEnabled)
                                                    root._writeScoped("popupPosition", "Position", posCell.index);
                                                event.accepted = true;
                                            }
                                            Keys.onEnterPressed: event => {
                                                if (root._zoneSelectorEnabled)
                                                    root._writeScoped("popupPosition", "Position", posCell.index);
                                                event.accepted = true;
                                            }
                                            Keys.onSpacePressed: event => {
                                                if (root._zoneSelectorEnabled)
                                                    root._writeScoped("popupPosition", "Position", posCell.index);
                                                event.accepted = true;
                                            }
                                            Keys.onLeftPressed: event => {
                                                if (!root._zoneSelectorEnabled)
                                                    return;
                                                const row = Math.floor(posCell.index / 3);
                                                const col = (posCell.index % 3 + 2) % 3;
                                                const nextIdx = row * 3 + col;
                                                const target = positionRepeater.itemAt(nextIdx);
                                                if (target) {
                                                    target.forceActiveFocus();
                                                    root._writeScoped("popupPosition", "Position", nextIdx);
                                                }
                                                event.accepted = true;
                                            }
                                            Keys.onRightPressed: event => {
                                                if (!root._zoneSelectorEnabled)
                                                    return;
                                                const row = Math.floor(posCell.index / 3);
                                                const col = (posCell.index % 3 + 1) % 3;
                                                const nextIdx = row * 3 + col;
                                                const target = positionRepeater.itemAt(nextIdx);
                                                if (target) {
                                                    target.forceActiveFocus();
                                                    root._writeScoped("popupPosition", "Position", nextIdx);
                                                }
                                                event.accepted = true;
                                            }
                                            Keys.onUpPressed: event => {
                                                if (!root._zoneSelectorEnabled)
                                                    return;
                                                const row = (Math.floor(posCell.index / 3) + 2) % 3;
                                                const col = posCell.index % 3;
                                                const nextIdx = row * 3 + col;
                                                const target = positionRepeater.itemAt(nextIdx);
                                                if (target) {
                                                    target.forceActiveFocus();
                                                    root._writeScoped("popupPosition", "Position", nextIdx);
                                                }
                                                event.accepted = true;
                                            }
                                            Keys.onDownPressed: event => {
                                                if (!root._zoneSelectorEnabled)
                                                    return;
                                                const row = (Math.floor(posCell.index / 3) + 1) % 3;
                                                const col = posCell.index % 3;
                                                const nextIdx = row * 3 + col;
                                                const target = positionRepeater.itemAt(nextIdx);
                                                if (target) {
                                                    target.forceActiveFocus();
                                                    root._writeScoped("popupPosition", "Position", nextIdx);
                                                }
                                                event.accepted = true;
                                            }

                                            Rectangle {
                                                visible: posCell.isSelected && !posCell.isCenter && (posCell.isTopRow || posCell.isBottomRow)
                                                color: Theme.ink
                                                radius: 2
                                                width: Math.min(parent.width * 0.7, 24)
                                                height: 4
                                                x: posCell.isLeftCol ? 3 : (posCell.isRightCol ? parent.width - width - 3 : (parent.width - width) / 2)
                                                y: posCell.isTopRow ? 3 : parent.height - height - 3
                                            }

                                            Rectangle {
                                                visible: posCell.isSelected && posCell.isCenter
                                                color: Theme.ink
                                                radius: 2
                                                width: Math.min(parent.width * 0.5, 16)
                                                height: Math.min(parent.height * 0.4, 10)
                                                anchors.centerIn: parent
                                            }

                                            Rectangle {
                                                visible: posCell.isSelected && !posCell.isCenter && (posCell.isLeftCol || posCell.isRightCol)
                                                color: Theme.ink
                                                radius: 2
                                                width: 4
                                                height: Math.min(parent.height * 0.6, 16)
                                                x: posCell.isLeftCol ? 3 : parent.width - width - 3
                                                y: posCell.isTopRow ? 3 : (posCell.isBottomRow ? parent.height - height - 3 : (parent.height - height) / 2)
                                            }

                                            MouseArea {
                                                anchors.fill: parent
                                                enabled: root._zoneSelectorEnabled
                                                cursorShape: root._zoneSelectorEnabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                                                onClicked: {
                                                    posCell.forceActiveFocus();
                                                    root._writeScoped("popupPosition", "Position", posCell.index);
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            Text {
                                objectName: "positionSelectedLabel"
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: root._positionLabels[root._effectivePosition] || ""
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightStrong
                            }
                        }
                    }

                    SettingRow {
                        id: triggerDistanceRow

                        readonly property string searchAnchor: "triggerDistance"

                        objectName: "row_triggerDistance"
                        text: PlacementI18n.i18n("Trigger distance")
                        modified: !root._isPerScreen && root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, triggerDistanceRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, triggerDistanceRow)

                        Style.Slider {
                            id: triggerDistanceSlider

                            objectName: "triggerDistanceSlider"
                            from: Math.round(Number(root._triggerDistanceMeta.minimum ?? 10))
                            to: Math.round(Number(root._triggerDistanceMeta.maximum ?? 300))
                            stepSize: 10
                            decimals: 0
                            suffix: PlacementI18n.i18nc("pixel unit", "px")
                            Accessible.name: PlacementI18n.i18n("Trigger distance")
                            onMoved: root._writeScoped("triggerDistance", "TriggerDistance", Math.round(value))

                            Binding {
                                target: triggerDistanceSlider
                                property: "value"
                                value: root._effectiveTriggerDistance
                                when: !triggerDistanceSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Preview size ─────────────────────────────────────────────
            SettingSection {
                id: previewSizeSection

                readonly property string searchAnchor: "previewSize"

                objectName: "sectionPreviewSize"
                text: PlacementI18n.i18n("Preview size")
                active: root._zoneSelectorEnabled

                trailing: ScreenBar {
                    id: sizeScreenBar

                    objectName: "sizeScreenBar"
                    visible: root.scope !== null
                    screens: root._screenBarItems
                    currentScreen: root._scopeScreenName
                    currentScreenModified: root._hasSizeOverrides
                    label: PlacementI18n.i18n("Monitor scope")
                    onScreenPicked: screenId => {
                        if (root.scope)
                            root.scope.scopeScreenName = screenId;
                    }
                    onResetScreenRequested: screenId => {
                        if (root.overrides) {
                            root.overrides.clearOverrides(screenId, "size");
                            root._customModeActive = false;
                            Qt.callLater(root._reevaluateAfterScopeSwitch);
                        }
                    }
                }

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, previewSizeSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, previewSizeSection)

                SettingGroup {
                    width: parent.width

                    Item {
                        width: parent.width
                        implicitHeight: previewBoxCol.implicitHeight + 2 * Metrics.space16

                        Column {
                            id: previewBoxCol

                            anchors.centerIn: parent
                            spacing: Metrics.space8

                            Rectangle {
                                id: sizePreviewFrame

                                objectName: "previewSizeMiniature"
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: Math.max(40, root._effectivePreviewWidth)
                                height: Math.max(24, root._effectivePreviewHeight)
                                radius: Metrics.radiusInner
                                color: Theme.desktop
                                border.width: Metrics.lineWidth
                                border.color: Theme.tint(Theme.accent, 0.5)

                                Row {
                                    anchors.fill: parent
                                    anchors.margins: 3
                                    spacing: 2

                                    Repeater {
                                        model: 3

                                        Rectangle {
                                            id: sampleTile

                                            required property int index

                                            width: (parent.width - 4) / 3
                                            height: parent.height
                                            radius: 2
                                            color: Theme.field
                                            border.width: Metrics.lineWidth
                                            border.color: Theme.line

                                            Text {
                                                anchors.centerIn: parent
                                                visible: sampleTile.width >= 20
                                                text: String(sampleTile.index + 1)
                                                textFormat: Text.PlainText
                                                color: Theme.muted
                                                font.family: Metrics.fontUi
                                                font.pixelSize: Math.max(9, Math.round(Math.min(sampleTile.width, sampleTile.height) * 0.3))
                                                font.weight: Metrics.weightStrong
                                            }
                                        }
                                    }
                                }
                            }

                            Text {
                                objectName: "previewSizeDimensionsLabel"
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: PlacementI18n.i18nc("@info preview dimensions in pixels", "%1 × %2 px", root._effectivePreviewWidth, root._effectivePreviewHeight)
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontMono
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                            }
                        }
                    }

                    SettingRow {
                        id: previewSizePresetRow

                        objectName: "row_previewSizePreset"
                        text: PlacementI18n.i18n("Size")

                        Segmented {
                            id: previewSizeSegmented

                            objectName: "previewSizeSegmented"
                            label: PlacementI18n.i18n("Preview size")
                            options: [
                                {
                                    "value": 0,
                                    "text": PlacementI18n.i18n("Auto")
                                },
                                {
                                    "value": 1,
                                    "text": PlacementI18n.i18n("Small")
                                },
                                {
                                    "value": 2,
                                    "text": PlacementI18n.i18n("Medium")
                                },
                                {
                                    "value": 3,
                                    "text": PlacementI18n.i18n("Large")
                                },
                                {
                                    "value": 4,
                                    "text": PlacementI18n.i18n("Custom")
                                }
                            ]
                            onPicked: value => {
                                const choice = Number(value);
                                if (choice === 0) {
                                    root._customModeActive = false;
                                    root._writeScoped("previewSizeMode", "SizeMode", 0);
                                } else if (choice === 1) {
                                    root._customModeActive = false;
                                    root._writeScoped("previewSizeMode", "SizeMode", 1);
                                    root._writePreviewSize(Number(root.previewSizes.small ?? 140));
                                } else if (choice === 2) {
                                    root._customModeActive = false;
                                    root._writeScoped("previewSizeMode", "SizeMode", 1);
                                    root._writePreviewSize(Number(root.previewSizes.medium ?? 180));
                                } else if (choice === 3) {
                                    root._customModeActive = false;
                                    root._writeScoped("previewSizeMode", "SizeMode", 1);
                                    root._writePreviewSize(Number(root.previewSizes.large ?? 220));
                                } else if (choice === 4) {
                                    root._selfSizeWrite = true;
                                    root._customModeActive = true;
                                    root._writeScoped("previewSizeMode", "SizeMode", 1);
                                    Qt.callLater(function () {
                                        if (!root)
                                            return;
                                        root._selfSizeWrite = false;
                                    });
                                }
                            }

                            Binding {
                                target: previewSizeSegmented
                                property: "value"
                                value: root._selectedSize
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: customPreviewWidthRow

                        objectName: "row_customPreviewWidth"
                        visible: root._selectedSize === 4
                        text: PlacementI18n.i18n("Custom width")

                        Style.Slider {
                            id: customSizeSlider

                            objectName: "customPreviewWidthSlider"
                            from: Math.round(Number(root._previewWidthMeta.minimum ?? 80))
                            to: Math.round(Number(root._previewWidthMeta.maximum ?? 400))
                            stepSize: 10
                            decimals: 0
                            suffix: PlacementI18n.i18nc("pixel unit", "px")
                            Accessible.name: PlacementI18n.i18n("Preview size")
                            onMoved: root._writePreviewSize(Math.round(value))

                            Binding {
                                target: customSizeSlider
                                property: "value"
                                value: root._effectivePreviewWidth
                                when: !customSizeSlider.pressed
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }

                Text {
                    width: parent.width
                    visible: root._effectiveSizeMode === 0
                    text: PlacementI18n.i18n("Preview size adjusts automatically based on your screen resolution.")
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }
            }
        }
    }
}
