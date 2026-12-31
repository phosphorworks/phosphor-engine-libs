// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Dynamic workspaces > Quick Shortcuts: directional workspace action chords
// and per-slot quick workspace target + move/switch shortcuts.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject workspaces: root.controller ? root.controller.parts.workspaces : null
    readonly property QtObject shortcuts: root.controller ? root.controller.parts.shortcuts : null

    property int _rev: 0
    property string _verbError: ""

    readonly property var _f: root.workspaces ? root.workspaces.fields : ({
            "id": "id",
            "name": "name"
        })

    readonly property var _targetable: {
        const out = [];
        const entries = (root.workspaces && root.workspaces.named) ? root.workspaces.named : [];
        for (let i = 0; i < entries.length; ++i) {
            if ((entries[i][root._f.id] || "") !== "")
                out.push(entries[i]);
        }
        return out;
    }

    readonly property var slotOptions: {
        const items = [
            {
                "label": PlacementI18n.i18nc("@item no workspace assigned to the quick shortcut slot", "None"),
                "value": ""
            }
        ];
        for (let i = 0; i < root._targetable.length; ++i) {
            items.push({
                "label": String(root._targetable[i][root._f.name] || ""),
                "value": String(root._targetable[i][root._f.id] || "")
            });
        }
        return items;
    }

    readonly property var _verbs: [
        {
            "anchor": "workspaceFocusUp",
            "property": "workspaceFocusUpShortcut",
            "title": PlacementI18n.i18n("Focus workspace above")
        },
        {
            "anchor": "workspaceFocusDown",
            "property": "workspaceFocusDownShortcut",
            "title": PlacementI18n.i18n("Focus workspace below")
        },
        {
            "anchor": "workspaceMoveWindowUp",
            "property": "workspaceMoveWindowUpShortcut",
            "title": PlacementI18n.i18n("Move window to workspace above")
        },
        {
            "anchor": "workspaceMoveWindowDown",
            "property": "workspaceMoveWindowDownShortcut",
            "title": PlacementI18n.i18n("Move window to workspace below")
        },
        {
            "anchor": "workspaceMoveColumnUp",
            "property": "workspaceMoveColumnUpShortcut",
            "title": PlacementI18n.i18n("Move column to workspace above")
        },
        {
            "anchor": "workspaceMoveColumnDown",
            "property": "workspaceMoveColumnDownShortcut",
            "title": PlacementI18n.i18n("Move column to workspace below")
        },
        {
            "anchor": "workspaceReorderUp",
            "property": "workspaceReorderUpShortcut",
            "title": PlacementI18n.i18n("Move workspace up")
        },
        {
            "anchor": "workspaceReorderDown",
            "property": "workspaceReorderDownShortcut",
            "title": PlacementI18n.i18n("Move workspace down")
        },
        {
            "anchor": "workspaceMoveToMonitorLeft",
            "property": "workspaceMoveToMonitorLeftShortcut",
            "title": PlacementI18n.i18n("Move workspace to monitor on the left")
        },
        {
            "anchor": "workspaceMoveToMonitorRight",
            "property": "workspaceMoveToMonitorRightShortcut",
            "title": PlacementI18n.i18n("Move workspace to monitor on the right")
        }
    ]

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _sameId(a, b): bool {
        const norm = s => String(s || "").trim().replace(/^\{|\}$/g, "").toLowerCase();
        return norm(a) !== "" && norm(a) === norm(b);
    }

    function _resolveTarget(target): var {
        const id = (target && target[root._f.id]) || "";
        const name = String((target && target[root._f.name]) || "").trim();
        const entries = (root.workspaces && root.workspaces.named) ? root.workspaces.named : [];
        for (let i = 0; i < entries.length; ++i) {
            if (root._sameId(entries[i][root._f.id], id))
                return entries[i];
        }
        if (name !== "") {
            for (let j = 0; j < entries.length; ++j) {
                if (entries[j][root._f.name] === name)
                    return entries[j];
            }
        }
        return null;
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

    function _isAnchorModified(anchor: string, settingsProperty: string): bool {
        void root._rev;
        if (!root.controller || !PlacementContext.settings)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        return String(PlacementContext.settings[settingsProperty] || "") !== String(meta.defaultValue || "");
    }

    function _resetAnchor(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _applyGlobalShortcut(fieldItem, settingsProperty: string, rawSeq: string): string {
        const previous = PlacementContext.settings ? String(PlacementContext.settings[settingsProperty] || "") : "";
        const canon = root.shortcuts ? root.shortcuts.canonical(rawSeq) : rawSeq.trim();
        if (rawSeq !== "" && canon === "") {
            if (fieldItem)
                fieldItem.sequence = previous;
            return PlacementI18n.i18n("That key cannot be used in a shortcut.");
        }
        if (canon !== "" && !root._hasGlobalModifier(canon)) {
            if (fieldItem)
                fieldItem.sequence = previous;
            return PlacementI18n.i18n("A global shortcut needs a modifier key such as Meta or Ctrl.");
        }
        if (canon !== "" && root.shortcuts) {
            const conflict = root.shortcuts.conflict(canon, settingsProperty);
            if (conflict && conflict.conflict) {
                const ownerLabel = String(conflict.label || conflict.owner || "");
                if (fieldItem)
                    fieldItem.sequence = previous;
                return ownerLabel.length > 0 ? PlacementI18n.i18n("%1 is already used by %2.", canon, ownerLabel) : PlacementI18n.i18n("%1 is already assigned to another shortcut.", canon);
            }
        }
        if (PlacementContext.settings)
            PlacementContext.settings[settingsProperty] = canon;
        if (fieldItem)
            fieldItem.sequence = canon;
        return "";
    }

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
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

            // ── Directional Workspace Shortcuts ──────────────────────────
            SettingSection {
                id: verbShortcutsSection

                readonly property string searchAnchor: "workspaceVerbShortcuts"

                objectName: "sectionWorkspaceVerbShortcuts"
                text: PlacementI18n.i18n("Workspace shortcuts")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, verbShortcutsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, verbShortcutsSection)

                InlineMessage {
                    objectName: "workspaceVerbShortcutError"
                    width: parent.width
                    visible: root._verbError !== ""
                    kind: "warning"
                    text: root._verbError
                    dismissable: true
                    onDismissed: root._verbError = ""
                }

                SettingGroup {
                    width: parent.width

                    Repeater {
                        model: root._verbs

                        SettingRow {
                            id: verbRow

                            required property var modelData
                            required property int index

                            objectName: "verbRow_" + verbRow.modelData.property
                            text: verbRow.modelData.title
                            modified: root._isAnchorModified(verbRow.modelData.anchor, verbRow.modelData.property)
                            onReset: {
                                verbField.capturing = false;
                                root._verbError = "";
                                root._resetAnchor(verbRow.modelData.anchor);
                            }

                            ShortcutField {
                                id: verbField

                                property bool _heldBlock: false

                                objectName: "verbShortcut_" + verbRow.modelData.property
                                label: verbRow.modelData.title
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
                                        root._verbError = "";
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
                                onCaptured: seq => {
                                    root._verbError = root._applyGlobalShortcut(verbField, verbRow.modelData.property, seq);
                                }

                                Binding {
                                    target: verbField
                                    property: "sequence"
                                    value: PlacementContext.settings ? String(PlacementContext.settings[verbRow.modelData.property] || "") : ""
                                    when: !verbField.capturing
                                    restoreMode: Binding.RestoreNone
                                }
                            }
                        }
                    }
                }
            }

            // ── Workspace Quick Shortcuts ────────────────────────────────
            SettingSection {
                id: quickShortcutsSection

                readonly property string searchAnchor: "workspaceQuickShortcuts"

                objectName: "sectionWorkspaceQuickShortcuts"
                text: PlacementI18n.i18n("Workspace quick shortcuts")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, quickShortcutsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, quickShortcutsSection)

                Text {
                    width: parent.width
                    text: PlacementI18n.i18n("Each slot has two shortcuts. The move shortcut sends the active window to the named workspace assigned to the slot. The switch shortcut goes to the workspace at the slot's position on the monitor under the pointer.")
                    textFormat: Text.PlainText
                    wrapMode: Text.WordWrap
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }

                SettingGroup {
                    width: parent.width

                    Repeater {
                        model: root.workspaces ? root.workspaces.slotCount : 0

                        ExpandRow {
                            id: slotRow

                            required property int index
                            readonly property int slotNumber: slotRow.index + 1
                            readonly property string moveProperty: "workspaceMoveSlot" + slotRow.slotNumber + "Shortcut"
                            readonly property string focusProperty: "workspaceFocusSlot" + slotRow.slotNumber + "Shortcut"
                            readonly property string moveAnchor: "workspaceMoveSlot" + slotRow.slotNumber
                            readonly property string focusAnchor: "workspaceFocusSlot" + slotRow.slotNumber
                            readonly property var target: (PlacementContext.settings && PlacementContext.settings["workspaceSlot" + slotRow.slotNumber + "Target"]) || ({})
                            readonly property string targetId: String(slotRow.target[root._f.id] || "")
                            readonly property string storedName: String(slotRow.target[root._f.name] || "").trim()
                            readonly property var resolved: root._resolveTarget(slotRow.target)
                            readonly property bool assigned: slotRow.targetId !== "" || slotRow.storedName !== ""

                            property string shortcutError: ""

                            function _selectedOptionIndex(): int {
                                const resolvedId = slotRow.resolved ? String(slotRow.resolved[root._f.id] || "") : "";
                                if (resolvedId === "")
                                    return 0;
                                for (let i = 0; i < root.slotOptions.length; ++i) {
                                    if (root._sameId(root.slotOptions[i].value, resolvedId))
                                        return i;
                                }
                                return 0;
                            }

                            function _chipLabel(): string {
                                if (slotRow.resolved)
                                    return String(slotRow.resolved[root._f.name] || "");
                                if (slotRow.storedName !== "")
                                    return PlacementI18n.i18nc("%1 is the name of a workspace that is no longer declared", "%1 (not declared)", slotRow.storedName);
                                return PlacementI18n.i18n("Not declared");
                            }

                            objectName: "quickSlotRow_" + slotRow.slotNumber
                            text: PlacementI18n.i18n("Quick workspace %1", slotRow.slotNumber)
                            onExpandedChanged: {
                                if (!slotRow.expanded) {
                                    moveShortcutField.capturing = false;
                                    focusShortcutField.capturing = false;
                                    slotRow.shortcutError = "";
                                }
                            }

                            trailing: Chip {
                                objectName: "quickSlotChip_" + slotRow.slotNumber
                                visible: slotRow.assigned
                                text: slotRow._chipLabel()
                                tone: slotRow.resolved ? "neutral" : "warning"
                            }

                            SettingRow {
                                text: PlacementI18n.i18n("Workspace")

                                Row {
                                    spacing: Metrics.space6

                                    Style.ComboBox {
                                        id: slotCombo

                                        objectName: "quickSlotCombo_" + slotRow.slotNumber
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 220
                                        model: root.slotOptions.map(o => o.label)
                                        displayText: {
                                            const live = slotRow.resolved;
                                            if (live && String(live[root._f.id] || "") === "")
                                                return String(live[root._f.name] || "");
                                            if (live || !slotRow.assigned)
                                                return currentText;
                                            if (slotRow.storedName !== "")
                                                return PlacementI18n.i18nc("%1 is the name of a workspace that is no longer declared", "%1 (not declared)", slotRow.storedName);
                                            return PlacementI18n.i18n("A workspace that is no longer declared");
                                        }
                                        Accessible.name: PlacementI18n.i18n("Workspace for quick shortcut %1", slotRow.slotNumber)
                                        onModelChanged: {
                                            if (!popup.visible && count > 0)
                                                currentIndex = slotRow._selectedOptionIndex();
                                        }
                                        onActivated: idx => {
                                            if (!PlacementContext.settings)
                                                return;
                                            const option = idx >= 0 && idx < root.slotOptions.length ? root.slotOptions[idx] : null;
                                            const value = option ? String(option.value || "") : "";
                                            if (value === "" ? slotRow.assigned : !root._sameId(value, slotRow.targetId))
                                                PlacementContext.settings.setWorkspaceSlotTarget(slotRow.index, value);
                                        }

                                        Binding {
                                            target: slotCombo
                                            property: "currentIndex"
                                            value: slotRow._selectedOptionIndex()
                                            when: !slotCombo.popup.visible
                                            restoreMode: Binding.RestoreNone
                                        }
                                    }

                                    TipIconButton {
                                        objectName: "quickSlotClearButton_" + slotRow.slotNumber
                                        anchors.verticalCenter: parent.verticalCenter
                                        iconName: "close"
                                        enabled: slotRow.assigned
                                        text: PlacementI18n.i18n("Clear the workspace assigned to quick shortcut %1", slotRow.slotNumber)
                                        onClicked: {
                                            if (PlacementContext.settings)
                                                PlacementContext.settings.setWorkspaceSlotTarget(slotRow.index, "");
                                            slotCombo.forceActiveFocus(Qt.TabFocusReason);
                                        }
                                    }
                                }
                            }

                            SettingRow {
                                text: PlacementI18n.i18nc("@label shortcut that moves the active window to the slot's workspace", "Move window there")
                                modified: root._isAnchorModified(slotRow.moveAnchor, slotRow.moveProperty)
                                onReset: {
                                    moveShortcutField.capturing = false;
                                    slotRow.shortcutError = "";
                                    root._resetAnchor(slotRow.moveAnchor);
                                }

                                ShortcutField {
                                    id: moveShortcutField

                                    property bool _heldBlock: false

                                    objectName: "quickSlotMoveShortcut_" + slotRow.slotNumber
                                    label: PlacementI18n.i18n("Shortcut that moves the active window to quick workspace %1", slotRow.slotNumber)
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
                                            slotRow.shortcutError = "";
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
                                    onCaptured: seq => {
                                        slotRow.shortcutError = root._applyGlobalShortcut(moveShortcutField, slotRow.moveProperty, seq);
                                    }

                                    Binding {
                                        target: moveShortcutField
                                        property: "sequence"
                                        value: PlacementContext.settings ? String(PlacementContext.settings[slotRow.moveProperty] || "") : ""
                                        when: !moveShortcutField.capturing
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            SettingRow {
                                text: PlacementI18n.i18nc("@label shortcut that switches to the workspace at the slot's position", "Switch to position %1", slotRow.slotNumber)
                                modified: root._isAnchorModified(slotRow.focusAnchor, slotRow.focusProperty)
                                onReset: {
                                    focusShortcutField.capturing = false;
                                    slotRow.shortcutError = "";
                                    root._resetAnchor(slotRow.focusAnchor);
                                }

                                ShortcutField {
                                    id: focusShortcutField

                                    property bool _heldBlock: false

                                    objectName: "quickSlotFocusShortcut_" + slotRow.slotNumber
                                    label: PlacementI18n.i18n("Shortcut that switches to the workspace at position %1", slotRow.slotNumber)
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
                                            slotRow.shortcutError = "";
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
                                    onCaptured: seq => {
                                        slotRow.shortcutError = root._applyGlobalShortcut(focusShortcutField, slotRow.focusProperty, seq);
                                    }

                                    Binding {
                                        target: focusShortcutField
                                        property: "sequence"
                                        value: PlacementContext.settings ? String(PlacementContext.settings[slotRow.focusProperty] || "") : ""
                                        when: !focusShortcutField.capturing
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                            }

                            InlineMessage {
                                objectName: "quickSlotShortcutError_" + slotRow.slotNumber
                                width: parent.width
                                visible: slotRow.shortcutError !== ""
                                kind: "warning"
                                text: slotRow.shortcutError
                                dismissable: true
                                onDismissed: slotRow.shortcutError = ""
                            }
                        }
                    }
                }
            }
        }
    }
}
