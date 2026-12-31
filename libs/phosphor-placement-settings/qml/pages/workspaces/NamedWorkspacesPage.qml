// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Dynamic workspaces > Named Workspaces: reorderable list of persistent named
// workspaces (each expanding to name, screen pin, position, and shortcuts) and
// a New workspace form below it.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject workspaces: root.controller ? root.controller.parts.workspaces : null
    readonly property QtObject scope: root.controller ? root.controller.parts.scope : null
    readonly property QtObject shortcuts: root.controller ? root.controller.parts.shortcuts : null

    readonly property var _f: root.workspaces ? root.workspaces.fields : ({
            "id": "id",
            "name": "name",
            "output": "output",
            "position": "position",
            "focusShortcut": "focusShortcut",
            "moveShortcut": "moveShortcut"
        })

    // Staged copy of PlacementContext.settings.workspacesNamedEntries, mirrored
    // into `entriesModel` so in-place edits and ListModel.move() keep each
    // ExpandRow delegate (its DragHandler, expansion state, and focus) alive.
    property var _entries: []
    property int _namesTick: 0
    property string _addOutput: ""
    // Map of entry key -> bool so expansion survives external store reloads.
    property var _expandedKeys: ({})

    ListModel {
        id: entriesModel
    }

    readonly property var _screenOptions: {
        const options = [
            {
                "label": PlacementI18n.i18n("Any screen"),
                "value": ""
            }
        ];
        const screens = (root.scope && root.scope.screens) ? root.scope.screens : [];
        const seen = {};
        for (let i = 0; i < screens.length; ++i) {
            const screen = screens[i];
            const physical = root.scope ? root.scope.physicalScreenId(screen.name || "") : (screen.name || "");
            if (!physical || seen[physical])
                continue;
            seen[physical] = true;
            let label = screen.displayLabel || screen.name;
            if (screen.isVirtualScreen)
                label = [screen.manufacturer, screen.model].filter(Boolean).join(" ") || screen.connectorName || physical;
            options.push({
                "label": label,
                "value": physical
            });
        }
        return options;
    }

    readonly property var _names: {
        void root._namesTick;
        const names = [];
        for (let i = 0; i < root._entries.length; ++i)
            names.push(root._entries[i][root._f.name] || "");
        return names;
    }

    readonly property string _addRefusal: {
        void root._namesTick;
        if (!root.workspaces)
            return "";
        if (root._entries.length >= root.workspaces.entryMaxCount) {
            const cap = root.workspaces.entryMaxCount;
            return cap === 1 ? PlacementI18n.i18n("You can add at most 1 named workspace.") : PlacementI18n.i18n("You can add at most %1 named workspaces.", cap);
        }
        return root._checkName(addNameField.text, -1).refusal;
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _keyOf(entry): string {
        if (!entry)
            return "";
        const id = entry[root._f.id] || "";
        return id !== "" ? id : "name:" + (entry[root._f.name] || "");
    }

    function _projected(entry): var {
        const out = {};
        out[root._f.id] = entry[root._f.id] || "";
        out[root._f.name] = entry[root._f.name] || "";
        out[root._f.output] = entry[root._f.output] || "";
        out[root._f.position] = (entry[root._f.position] !== undefined && entry[root._f.position] !== null) ? entry[root._f.position] : -1;
        out[root._f.focusShortcut] = entry[root._f.focusShortcut] || "";
        out[root._f.moveShortcut] = entry[root._f.moveShortcut] || "";
        return out;
    }

    function _projectedList(entries): var {
        const out = [];
        for (let i = 0; i < entries.length; ++i)
            out.push(root._projected(entries[i]));
        return out;
    }

    function _modelRow(entry): var {
        return {
            "wsId": String(entry[root._f.id] || ""),
            "wsName": String(entry[root._f.name] || ""),
            "wsOutput": String(entry[root._f.output] || ""),
            "wsPosition": (entry[root._f.position] !== undefined && entry[root._f.position] !== null) ? Number(entry[root._f.position]) : -1,
            "wsFocusShortcut": String(entry[root._f.focusShortcut] || ""),
            "wsMoveShortcut": String(entry[root._f.moveShortcut] || "")
        };
    }

    function _roleForField(field: string): string {
        if (field === root._f.id)
            return "wsId";
        if (field === root._f.name)
            return "wsName";
        if (field === root._f.output)
            return "wsOutput";
        if (field === root._f.position)
            return "wsPosition";
        if (field === root._f.focusShortcut)
            return "wsFocusShortcut";
        if (field === root._f.moveShortcut)
            return "wsMoveShortcut";
        return "";
    }

    function _syncModelFromEntries(entries): void {
        entriesModel.clear();
        for (let i = 0; i < entries.length; ++i)
            entriesModel.append(root._modelRow(entries[i]));
    }

    function _hasGlobalModifier(canon: string): bool {
        let rest = canon;
        let hasMetaCtrlAlt = false;
        let hasShift = false;
        while (true) {
            if (rest.startsWith("Meta+")) {
                hasMetaCtrlAlt = true;
                rest = rest.slice(5);
            } else if (rest.startsWith("Ctrl+")) {
                hasMetaCtrlAlt = true;
                rest = rest.slice(5);
            } else if (rest.startsWith("Alt+")) {
                hasMetaCtrlAlt = true;
                rest = rest.slice(4);
            } else if (rest.startsWith("Shift+")) {
                hasShift = true;
                rest = rest.slice(6);
            } else {
                break;
            }
        }
        if (hasMetaCtrlAlt)
            return rest.length > 0;
        if (!hasShift || rest.length === 0)
            return false;
        if (rest.length === 1)
            return false;
        return true;
    }

    function _rowHasVisualFocus(row): bool {
        if (!row)
            return false;
        for (let i = 0; i < row.children.length; ++i) {
            const child = row.children[i];
            if (child && child.activeFocusOnTab && child.visualFocus === true)
                return true;
        }
        return false;
    }

    function _focusRowHeader(rowIndex: int, reason: int): void {
        if (rowIndex < 0 || rowIndex >= entriesRepeater.count)
            return;
        const row = entriesRepeater.itemAt(rowIndex);
        if (!row)
            return;
        for (let i = 0; i < row.children.length; ++i) {
            const child = row.children[i];
            if (child && child.activeFocusOnTab && child.visible && child.enabled) {
                if (!child.activeFocus)
                    child.forceActiveFocus(reason);
                return;
            }
        }
        if (!row.activeFocus)
            row.forceActiveFocus(reason);
    }

    function _loadEntries(): void {
        const settings = PlacementContext.settings;
        const stored = root._projectedList(settings ? (settings.workspacesNamedEntries || []) : []);
        if (JSON.stringify(stored) === JSON.stringify(root._projectedList(root._entries)))
            return;
        scroller.holdContentHeight();
        root._entries = stored;
        root._syncModelFromEntries(stored);
        root._namesTick = root._namesTick + 1;
    }

    function _commitEntries(editedIndex, editedKey): void {
        if (!root.workspaces || !PlacementContext.settings)
            return;
        const wire = root.workspaces.withEntryIds(root._projectedList(root._entries));
        for (let i = 0; i < wire.length && i < root._entries.length; ++i) {
            const newId = wire[i][root._f.id];
            if (root._entries[i][root._f.id] === newId)
                continue;
            const oldKey = (i === editedIndex && editedKey !== undefined) ? editedKey : root._keyOf(root._entries[i]);
            if (root._expandedKeys[oldKey] === true) {
                delete root._expandedKeys[oldKey];
                root._expandedKeys[newId] = true;
            }
            root._entries[i][root._f.id] = newId;
            if (i < entriesModel.count)
                entriesModel.setProperty(i, "wsId", newId);
        }
        PlacementContext.settings.workspacesNamedEntries = wire;
        root._loadEntries();
    }

    function _checkName(raw: string, index: int): var {
        if (!root.workspaces) {
            return {
                "refusal": "",
                "name": raw.trim()
            };
        }
        const check = root.workspaces.checkName(raw);
        if (!check.accepted) {
            if (check.verdict === "tooLong") {
                const limit = root.workspaces.nameMaxLength;
                return {
                    "refusal": limit === 1 ? PlacementI18n.i18n("A workspace name can have at most 1 character.") : PlacementI18n.i18n("A workspace name can have at most %1 characters.", limit),
                    "name": ""
                };
            }
            if (check.verdict === "forbiddenCharacter") {
                return {
                    "refusal": PlacementI18n.i18n("A workspace name cannot contain control characters."),
                    "name": ""
                };
            }
            return {
                "refusal": PlacementI18n.i18n("Enter a workspace name."),
                "name": ""
            };
        }
        const names = root._names;
        for (let i = 0; i < names.length; ++i) {
            if (i !== index && names[i] === check.name) {
                return {
                    "refusal": PlacementI18n.i18n("Another workspace already uses this name."),
                    "name": ""
                };
            }
        }
        return {
            "refusal": "",
            "name": check.name
        };
    }

    function _pinKey(outputId: string): string {
        const trimmed = String(outputId || "").trim();
        if (trimmed === "")
            return "";
        return root.scope ? root.scope.physicalScreenId(trimmed) : trimmed;
    }

    function _screenIndex(outputId: string): int {
        const key = root._pinKey(outputId);
        for (let i = 0; i < root._screenOptions.length; ++i) {
            if (root._screenOptions[i].value === key)
                return i;
        }
        return 0;
    }

    function _outputResolved(outputId: string): bool {
        const key = root._pinKey(outputId);
        if (key === "")
            return false;
        for (let i = 0; i < root._screenOptions.length; ++i) {
            if (root._screenOptions[i].value === key)
                return true;
        }
        return false;
    }

    function _monitorLabel(outputId: string): string {
        const key = root._pinKey(outputId);
        if (key === "")
            return PlacementI18n.i18n("Any screen");
        for (let i = 0; i < root._screenOptions.length; ++i) {
            if (root._screenOptions[i].value === key)
                return root._screenOptions[i].label;
        }
        return PlacementI18n.i18n("%1 (disconnected)", key);
    }

    function _addWorkspace(): void {
        if (!root.workspaces)
            return;
        const check = root._checkName(addNameField.text, -1);
        if (check.refusal !== "" || root._addRefusal !== "")
            return;
        const entry = {};
        const newId = root.workspaces.newEntryId();
        entry[root._f.id] = newId;
        entry[root._f.name] = check.name;
        entry[root._f.output] = root._outputResolved(root._addOutput) ? root._pinKey(root._addOutput) : "";
        entry[root._f.position] = -1;
        entry[root._f.focusShortcut] = "";
        entry[root._f.moveShortcut] = "";
        const arr = root._entries.slice();
        arr.push(entry);
        scroller.holdContentHeight();
        root._entries = arr;
        entriesModel.append(root._modelRow(entry));
        root._namesTick = root._namesTick + 1;
        root._commitEntries();
        addNameField.clear();
        root._addOutput = "";
    }

    function _editField(index: int, field: string, value): void {
        if (index < 0 || index >= root._entries.length)
            return;
        const keyBefore = root._keyOf(root._entries[index]);
        root._entries[index][field] = value;
        const role = root._roleForField(field);
        if (role !== "" && index < entriesModel.count)
            entriesModel.setProperty(index, role, value);
        if (field === root._f.name)
            root._namesTick = root._namesTick + 1;
        root._commitEntries(index, keyBefore);
    }

    function _moveEntry(fromIndex: int, toIndex: int): void {
        const clamped = Math.max(0, Math.min(root._entries.length - 1, toIndex));
        if (fromIndex < 0 || fromIndex >= root._entries.length || clamped === fromIndex)
            return;
        const hadVisualFocus = root._rowHasVisualFocus(entriesRepeater.itemAt(fromIndex));
        const arr = root._entries.slice();
        arr.splice(clamped, 0, arr.splice(fromIndex, 1)[0]);
        scroller.holdContentHeight();
        root._entries = arr;
        entriesModel.move(fromIndex, clamped, 1);
        root._namesTick = root._namesTick + 1;
        root._commitEntries();
        Qt.callLater(function () {
            root._focusRowHeader(clamped, hadVisualFocus ? Qt.TabFocusReason : Qt.OtherFocusReason);
        });
    }

    function _removeEntry(index: int, hadVisualFocus): void {
        if (index < 0 || index >= root._entries.length)
            return;
        const focusReason = hadVisualFocus ? Qt.TabFocusReason : Qt.OtherFocusReason;
        const arr = root._entries.slice();
        const removedKey = root._keyOf(arr[index]);
        delete root._expandedKeys[removedKey];
        arr.splice(index, 1);
        scroller.holdContentHeight();
        root._entries = arr;
        entriesModel.remove(index, 1);
        root._namesTick = root._namesTick + 1;
        root._commitEntries();
        const targetIndex = Math.min(index, arr.length - 1);
        Qt.callLater(function () {
            if (entriesModel.count > 0)
                root._focusRowHeader(Math.min(targetIndex, entriesModel.count - 1), focusReason);
            else
                addNameField.forceActiveFocus(focusReason);
        });
    }

    Component.onCompleted: root._loadEntries()

    Connections {
        target: PlacementContext.settings

        function onWorkspacesNamedEntriesChanged() {
            root._loadEntries();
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
                objectName: "workspacesNamedCapWarning"
                width: parent.width
                kind: "warning"
                visible: root.workspaces !== null && root.workspaces.active && root.workspaces.atCap
                text: PlacementI18n.i18n("Workspace limit reached. Added workspaces wait until another workspace closes.")
            }

            // ── Declared named workspaces list ───────────────────────────
            Column {
                id: namedListAnchor

                readonly property string searchAnchor: "workspacesNamedList"

                objectName: "workspacesNamedListContainer"
                width: parent.width
                spacing: Metrics.gapLoose

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, namedListAnchor)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, namedListAnchor)

                SettingGroup {
                    id: entriesGroup

                    objectName: "workspacesNamedGroup"
                    width: parent.width
                    visible: root._entries.length > 0

                    Repeater {
                        id: entriesRepeater

                        model: entriesModel

                        ExpandRow {
                            id: workspaceRow

                            required property int index
                            required property string wsId
                            required property string wsName
                            required property string wsOutput
                            required property int wsPosition
                            required property string wsFocusShortcut
                            required property string wsMoveShortcut

                            readonly property string entryId: workspaceRow.wsId
                            readonly property string entryKey: workspaceRow.wsId !== "" ? workspaceRow.wsId : "name:" + workspaceRow.wsName
                            readonly property string headerName: workspaceRow.wsName
                            readonly property string headerOutput: workspaceRow.wsOutput
                            readonly property int entryPosition: workspaceRow.wsPosition
                            readonly property string entryFocusShortcut: workspaceRow.wsFocusShortcut
                            readonly property string entryMoveShortcut: workspaceRow.wsMoveShortcut
                            property string nameError: ""
                            property string shortcutError: ""

                            function _shortcutKey(field: string): string {
                                if (!root.workspaces)
                                    return "";
                                const keyed = {};
                                keyed[root._f.id] = workspaceRow.entryId;
                                keyed[root._f.name] = workspaceRow.headerName;
                                return root.workspaces.shortcutKey(keyed, field);
                            }

                            function _applyShortcut(fieldItem, fieldName: string, rawSeq: string, isFocus: bool): void {
                                const previous = isFocus ? workspaceRow.entryFocusShortcut : workspaceRow.entryMoveShortcut;
                                const canon = root.shortcuts ? root.shortcuts.canonical(rawSeq) : rawSeq.trim();
                                if (rawSeq !== "" && canon === "") {
                                    workspaceRow.shortcutError = PlacementI18n.i18n("That key cannot be used in a shortcut.");
                                    if (fieldItem)
                                        fieldItem.sequence = previous;
                                    return;
                                }
                                if (canon !== "" && !root._hasGlobalModifier(canon)) {
                                    workspaceRow.shortcutError = PlacementI18n.i18n("A global shortcut needs a modifier key such as Meta or Ctrl.");
                                    if (fieldItem)
                                        fieldItem.sequence = previous;
                                    return;
                                }
                                if (canon !== "" && root.shortcuts) {
                                    const conflict = root.shortcuts.conflict(canon, workspaceRow._shortcutKey(fieldName));
                                    if (conflict && conflict.conflict) {
                                        const ownerLabel = String(conflict.label || conflict.owner || "");
                                        workspaceRow.shortcutError = ownerLabel.length > 0 ? PlacementI18n.i18n("%1 is already used by %2.", canon, ownerLabel) : PlacementI18n.i18n("%1 is already assigned to another shortcut.", canon);
                                        if (fieldItem)
                                            fieldItem.sequence = previous;
                                        return;
                                    }
                                }
                                workspaceRow.shortcutError = "";
                                root._editField(workspaceRow.index, fieldName, canon);
                                if (fieldItem)
                                    fieldItem.sequence = canon;
                            }

                            objectName: "namedWorkspaceRow_" + index
                            text: workspaceRow.headerName !== "" ? workspaceRow.headerName : PlacementI18n.i18n("(unnamed)")
                            movable: entriesModel.count > 1

                            Component.onCompleted: {
                                if (root._expandedKeys[workspaceRow.entryKey] === true)
                                    workspaceRow.expanded = true;
                            }
                            onExpandedChanged: {
                                if (workspaceRow.entryKey !== "")
                                    root._expandedKeys[workspaceRow.entryKey] = workspaceRow.expanded;
                                if (!workspaceRow.expanded) {
                                    focusShortcutField.capturing = false;
                                    moveShortcutField.capturing = false;
                                    workspaceRow.nameError = "";
                                    workspaceRow.shortcutError = "";
                                }
                            }
                            onMoved: delta => root._moveEntry(workspaceRow.index, workspaceRow.index + delta)

                            trailing: Row {
                                spacing: Metrics.space8

                                Chip {
                                    objectName: "namedWorkspacePinChip_" + workspaceRow.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    visible: workspaceRow.headerOutput !== ""
                                    text: root._monitorLabel(workspaceRow.headerOutput)
                                    iconName: "pin"
                                    tone: root._outputResolved(workspaceRow.headerOutput) ? "neutral" : "warning"
                                }

                                TipIconButton {
                                    objectName: "removeWorkspaceButton_" + workspaceRow.index
                                    anchors.verticalCenter: parent.verticalCenter
                                    iconName: "close"
                                    text: PlacementI18n.i18n("Remove %1", workspaceRow.text)
                                    onClicked: root._removeEntry(workspaceRow.index, visualFocus)
                                }
                            }

                            SettingRow {
                                text: PlacementI18n.i18n("Name")

                                Style.TextField {
                                    id: nameField

                                    objectName: "workspaceNameField_" + workspaceRow.index
                                    width: 200
                                    height: Metrics.controlHeight
                                    maximumLength: root.workspaces ? root.workspaces.nameMaxLength : 64
                                    errorText: workspaceRow.nameError
                                    Accessible.name: PlacementI18n.i18n("Name of workspace %1", workspaceRow.index + 1)
                                    onTextEdited: workspaceRow.nameError = ""
                                    onEditingFinished: {
                                        if (text.trim() === workspaceRow.headerName) {
                                            workspaceRow.nameError = "";
                                            text = workspaceRow.headerName;
                                            return;
                                        }
                                        const check = root._checkName(text, workspaceRow.index);
                                        if (check.refusal !== "") {
                                            workspaceRow.nameError = check.refusal;
                                            text = workspaceRow.headerName;
                                            return;
                                        }
                                        workspaceRow.nameError = "";
                                        root._editField(workspaceRow.index, root._f.name, check.name);
                                        text = check.name;
                                    }

                                    Binding {
                                        target: nameField
                                        property: "text"
                                        value: workspaceRow.headerName
                                        when: !nameField.activeFocus
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            SettingRow {
                                text: PlacementI18n.i18n("Screen")

                                Style.ComboBox {
                                    id: screenCombo

                                    objectName: "workspaceScreenCombo_" + workspaceRow.index
                                    width: 200
                                    model: root._screenOptions.map(o => o.label)
                                    displayText: (workspaceRow.headerOutput !== "" && !root._outputResolved(workspaceRow.headerOutput)) ? root._monitorLabel(workspaceRow.headerOutput) : currentText
                                    Accessible.name: PlacementI18n.i18n("Screen of %1", workspaceRow.text)
                                    onModelChanged: {
                                        if (!popup.visible && count > 0)
                                            currentIndex = root._screenIndex(workspaceRow.headerOutput);
                                    }
                                    onActivated: idx => {
                                        if (idx >= 0 && idx < root._screenOptions.length) {
                                            const picked = root._screenOptions[idx].value;
                                            root._editField(workspaceRow.index, root._f.output, picked);
                                        }
                                    }

                                    Binding {
                                        target: screenCombo
                                        property: "currentIndex"
                                        value: root._screenIndex(workspaceRow.headerOutput)
                                        when: !screenCombo.popup.visible
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            SettingRow {
                                text: PlacementI18n.i18n("Position")

                                Style.SpinBox {
                                    id: positionSpin

                                    objectName: "workspacePositionSpin_" + workspaceRow.index
                                    width: 160
                                    from: 0
                                    to: root.workspaces ? root.workspaces.desktopCap : 20
                                    validator: null
                                    textFromValue: (value, locale) => value <= 0 ? PlacementI18n.i18n("Automatic") : Number(value).toLocaleString(locale, "f", 0)
                                    valueFromText: (text, locale) => {
                                        const trimmed = text.trim();
                                        if (trimmed === "" || trimmed.toLowerCase() === PlacementI18n.i18n("Automatic").toLowerCase())
                                            return 0;
                                        try {
                                            const parsed = Number.fromLocaleString(locale, trimmed);
                                            if (isFinite(parsed))
                                                return Math.round(parsed);
                                        } catch (e) {}
                                        return positionSpin.value;
                                    }
                                    Accessible.name: PlacementI18n.i18n("Position of %1", workspaceRow.text)
                                    onValueModified: root._editField(workspaceRow.index, root._f.position, value - 1)

                                    Binding {
                                        target: positionSpin
                                        property: "value"
                                        value: workspaceRow.entryPosition + 1
                                        when: !positionSpin.activeFocus
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            SettingRow {
                                text: PlacementI18n.i18n("Switch to workspace")

                                ShortcutField {
                                    id: focusShortcutField

                                    property bool _heldBlock: false

                                    objectName: "workspaceFocusShortcut_" + workspaceRow.index
                                    label: PlacementI18n.i18n("Switch to %1", workspaceRow.text)
                                    Keys.onShortcutOverride: event => {
                                        if (capturing)
                                            event.accepted = true;
                                    }
                                    onVisibleChanged: {
                                        if (!visible && capturing)
                                            capturing = false;
                                    }
                                    onCapturingChanged: {
                                        if (capturing)
                                            workspaceRow.shortcutError = "";
                                        if (capturing && root.shortcuts && root.shortcuts.canBlock() && !_heldBlock) {
                                            _heldBlock = root.shortcuts.setBlocked(true);
                                        } else if (!capturing && _heldBlock) {
                                            _heldBlock = false;
                                            if (root.shortcuts)
                                                root.shortcuts.setBlocked(false);
                                        }
                                    }
                                    Component.onDestruction: {
                                        if (_heldBlock && root.shortcuts) {
                                            _heldBlock = false;
                                            root.shortcuts.setBlocked(false);
                                        }
                                    }
                                    onCaptured: seq => workspaceRow._applyShortcut(focusShortcutField, root._f.focusShortcut, seq, true)

                                    Binding {
                                        target: focusShortcutField
                                        property: "sequence"
                                        value: workspaceRow.entryFocusShortcut
                                        when: !focusShortcutField.capturing
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            SettingRow {
                                text: PlacementI18n.i18n("Move window to workspace")

                                ShortcutField {
                                    id: moveShortcutField

                                    property bool _heldBlock: false

                                    objectName: "workspaceMoveShortcut_" + workspaceRow.index
                                    label: PlacementI18n.i18n("Move window to %1", workspaceRow.text)
                                    Keys.onShortcutOverride: event => {
                                        if (capturing)
                                            event.accepted = true;
                                    }
                                    onVisibleChanged: {
                                        if (!visible && capturing)
                                            capturing = false;
                                    }
                                    onCapturingChanged: {
                                        if (capturing)
                                            workspaceRow.shortcutError = "";
                                        if (capturing && root.shortcuts && root.shortcuts.canBlock() && !_heldBlock) {
                                            _heldBlock = root.shortcuts.setBlocked(true);
                                        } else if (!capturing && _heldBlock) {
                                            _heldBlock = false;
                                            if (root.shortcuts)
                                                root.shortcuts.setBlocked(false);
                                        }
                                    }
                                    Component.onDestruction: {
                                        if (_heldBlock && root.shortcuts) {
                                            _heldBlock = false;
                                            root.shortcuts.setBlocked(false);
                                        }
                                    }
                                    onCaptured: seq => workspaceRow._applyShortcut(moveShortcutField, root._f.moveShortcut, seq, false)

                                    Binding {
                                        target: moveShortcutField
                                        property: "sequence"
                                        value: workspaceRow.entryMoveShortcut
                                        when: !moveShortcutField.capturing
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            InlineMessage {
                                objectName: "workspaceShortcutError_" + workspaceRow.index
                                width: parent.width
                                visible: workspaceRow.shortcutError !== ""
                                kind: "warning"
                                text: workspaceRow.shortcutError
                                dismissable: true
                                onDismissed: workspaceRow.shortcutError = ""
                            }
                        }
                    }
                }
            }

            // ── New workspace form ───────────────────────────────────────
            SettingSection {
                id: addSection

                readonly property string searchAnchor: "workspacesNamedAdd"

                objectName: "sectionAddWorkspace"
                text: PlacementI18n.i18n("New workspace")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, addSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, addSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        text: PlacementI18n.i18n("Name")

                        Row {
                            spacing: Metrics.space8

                            Style.TextField {
                                id: addNameField

                                objectName: "addWorkspaceNameField"
                                anchors.verticalCenter: parent.verticalCenter
                                width: 170
                                height: Metrics.controlHeight
                                maximumLength: root.workspaces ? root.workspaces.nameMaxLength : 64
                                placeholderText: PlacementI18n.i18n("Workspace name")
                                Accessible.name: PlacementI18n.i18n("New workspace name")
                                Accessible.description: root._addRefusal
                                onAccepted: {
                                    if (addButton.enabled)
                                        root._addWorkspace();
                                }
                            }

                            Style.ComboBox {
                                id: addOutputCombo

                                objectName: "addWorkspaceScreenCombo"
                                anchors.verticalCenter: parent.verticalCenter
                                width: 168
                                model: root._screenOptions.map(o => o.label)
                                Accessible.name: PlacementI18n.i18n("Screen")
                                onModelChanged: {
                                    if (!popup.visible && count > 0)
                                        currentIndex = root._screenIndex(root._addOutput);
                                }
                                onActivated: idx => {
                                    if (idx >= 0 && idx < root._screenOptions.length)
                                        root._addOutput = root._screenOptions[idx].value;
                                }

                                Binding {
                                    target: addOutputCombo
                                    property: "currentIndex"
                                    value: root._screenIndex(root._addOutput)
                                    when: !addOutputCombo.popup.visible
                                    restoreMode: Binding.RestoreNone
                                }
                            }

                            Style.Button {
                                id: addButton

                                objectName: "addWorkspaceButton"
                                anchors.verticalCenter: parent.verticalCenter
                                text: PlacementI18n.i18n("Add")
                                enabled: root._addRefusal === ""
                                Accessible.name: PlacementI18n.i18n("Add workspace")
                                onClicked: root._addWorkspace()
                            }
                        }
                    }
                }

                InlineMessage {
                    objectName: "addWorkspaceError"
                    width: parent.width
                    visible: root._addRefusal !== "" && (addNameField.text.length > 0 || (root.workspaces !== null && root._entries.length >= root.workspaces.entryMaxCount))
                    kind: "error"
                    text: root._addRefusal
                }
            }

            EmptyState {
                objectName: "namedWorkspacesEmptyState"
                width: parent.width
                height: 180
                visible: root._entries.length === 0
                iconName: "scrolling"
                text: PlacementI18n.i18n("No named workspaces")
            }
        }
    }
}
