// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief The routing-target pickers for ActionRow, split out of
 *        ActionParamEditors.
 *
 * The three actions that route a window somewhere (RouteToScreen,
 * RouteToDesktop, RouteToWorkspace) each need a combo showing friendly labels
 * over a wire value the daemon resolves, and all three keep a stored value
 * legible once it no longer matches anything live.
 *
 * Each Component reads `row.*` (the ActionRow instance, injected below) and
 * `parent.modelData` (the hosting Loader's param descriptor, reached at
 * runtime), the same contract as the editors in ActionParamEditors.
 */
QtObject {
    id: pickers

    /// The ActionRow these pickers belong to.
    required property var row

    // Monitor picker for RouteToScreen.
    property Component _screenIdEditor: Component {
        Style.ComboBox {
            id: screenCombo

            readonly property var _param: parent.modelData
            readonly property var _screens: (row.appSettings && row.appSettings.screens) || []
            readonly property var _entries: _screens.map(s => {
                let label = s.displayLabel || s.name || "";
                if (s.isPrimary)
                    label = PlacementI18n.i18nc("monitor name, then the primary-monitor marker", "%1 · %2", label, PlacementI18n.i18n("Primary"));
                return {
                    "label": label,
                    "name": s.name
                };
            })

            function _matchedIndex(): int {
                const target = ("" + (row.action[_param.key] || "")).trim();
                for (let i = 0; i < screenCombo._screens.length; ++i) {
                    if (screenCombo._screens[i].name === target)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: screenCombo._matchedIndex()

            objectName: "actionScreenIdCombo"
            model: _entries
            displayText: _matchedIdx >= 0 && _matchedIdx < _entries.length ? _entries[_matchedIdx].label : (row.action[_param.key] || PlacementI18n.i18n("Choose a screen…"))
            Accessible.name: _param.label
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = screenCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _entries.length)
                    return;
                const chosen = _entries[index].name;
                if (chosen !== row.action[_param.key])
                    row.actionEdited(row._withParam(_param.key, chosen));
            }

            Binding {
                target: screenCombo
                property: "currentIndex"
                value: screenCombo._matchedIdx
                when: !screenCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: screenCombo.popup
                property: "width"
                value: {
                    const winW = screenCombo.Window.window ? screenCombo.Window.window.width : 0;
                    const preferred = Math.max(screenCombo.width, 280);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: screenCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: screenCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            contentItem: Text {
                text: screenCombo.displayText
                textFormat: Text.PlainText
                font: screenCombo.font
                color: (screenCombo._matchedIdx < 0 && !row.action[screenCombo._param.key]) ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : screenCombo.popup.width
                text: String(modelData.label || "")
                font.pixelSize: screenCombo.font.pixelSize
                highlighted: screenCombo.highlightedIndex === index
            }
        }
    }

    // Virtual-desktop picker for RouteToDesktop.
    property Component _virtualDesktopEditor: Component {
        Style.ComboBox {
            id: desktopCombo

            readonly property var _param: parent.modelData
            readonly property int _count: row.appSettings && row.appSettings.virtualDesktopCount > 0 ? row.appSettings.virtualDesktopCount : 1
            readonly property var _names: (row.appSettings && row.appSettings.virtualDesktopNames) || []
            readonly property var _entries: {
                const items = [];
                for (let i = 1; i <= desktopCombo._count; ++i) {
                    const name = desktopCombo._names.length >= i ? desktopCombo._names[i - 1] : "";
                    items.push({
                        "label": name && name.length > 0 ? PlacementI18n.i18nc("virtual desktop number, then its name", "%1: %2", i, name) : ("" + i),
                        "value": i
                    });
                }
                return items;
            }
            readonly property bool _numbersShift: Boolean(row.appSettings && row.appSettings.workspacesActive === true)
            readonly property string _shiftHint: PlacementI18n.i18n("Dynamic workspaces are on, so workspace numbers change as workspaces are added and removed. To send a window to a particular workspace, use the Open on named workspace action.")

            function _matchedIndex(): int {
                const target = Number(row.action[_param.key]);
                for (let i = 0; i < desktopCombo._entries.length; ++i) {
                    if (desktopCombo._entries[i].value === target)
                        return i;
                }
                return -1;
            }

            readonly property int _matchedIdx: desktopCombo._matchedIndex()

            objectName: "actionVirtualDesktopCombo"
            model: _entries
            displayText: _matchedIdx >= 0 && _matchedIdx < _entries.length ? _entries[_matchedIdx].label : (row.action[_param.key] ? ("" + row.action[_param.key]) : PlacementI18n.i18n("Choose a workspace…"))
            Accessible.name: _param.label
            Accessible.description: desktopCombo._numbersShift ? desktopCombo._shiftHint : ""
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = desktopCombo._matchedIndex();
            }
            onActivated: index => {
                if (index < 0 || index >= _entries.length)
                    return;
                const chosen = _entries[index].value;
                if (chosen !== row.action[_param.key])
                    row.actionEdited(row._withParam(_param.key, chosen));
            }

            Binding {
                target: desktopCombo
                property: "currentIndex"
                value: desktopCombo._matchedIdx
                when: !desktopCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: desktopCombo.popup
                property: "width"
                value: {
                    const winW = desktopCombo.Window.window ? desktopCombo.Window.window.width : 0;
                    const preferred = Math.max(desktopCombo.width, 240);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: desktopCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: desktopCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Style.ToolTip {
                visible: desktopCombo.visible && !desktopCombo.popup.visible && (desktopCombo.hovered || desktopCombo.activeFocus) && desktopCombo._numbersShift
                delay: 500
                text: desktopCombo._shiftHint
            }

            contentItem: Text {
                text: desktopCombo.displayText
                textFormat: Text.PlainText
                font: desktopCombo.font
                color: (desktopCombo._matchedIdx < 0 && !row.action[desktopCombo._param.key]) ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : desktopCombo.popup.width
                text: String(modelData.label || "")
                font.pixelSize: desktopCombo.font.pixelSize
                highlighted: desktopCombo.highlightedIndex === index
            }
        }
    }

    // Named-workspace picker for RouteToWorkspace.
    property Component _workspaceNameEditor: Component {
        Style.ComboBox {
            id: workspaceCombo

            readonly property var _param: parent.modelData
            readonly property string _idKey: "targetWorkspaceId"
            readonly property var _fields: (row.appSettings && row.appSettings.namedEntryFields) || ({
                    "id": "id",
                    "name": "name"
                })
            readonly property var _entries: (row.appSettings && row.appSettings.namedWorkspaces) || []
            readonly property string _storedId: ("" + (row.action[workspaceCombo._idKey] || "")).trim()
            readonly property string _storedName: ("" + (row.action[_param.key] || "")).trim()

            function _normId(id: var): string {
                return ("" + (id || "")).trim().replace(/^\{|\}$/g, "").toLowerCase();
            }

            readonly property var _items: {
                const items = [];
                for (let i = 0; i < workspaceCombo._entries.length; ++i) {
                    const entry = workspaceCombo._entries[i];
                    items.push({
                        "label": entry[workspaceCombo._fields.name],
                        "id": entry[workspaceCombo._fields.id] || "",
                        "name": entry[workspaceCombo._fields.name]
                    });
                }
                return items;
            }

            function _matchedIndex(): int {
                const wantId = workspaceCombo._normId(workspaceCombo._storedId);
                if (wantId !== "") {
                    for (let i = 0; i < workspaceCombo._items.length; ++i) {
                        if (workspaceCombo._normId(workspaceCombo._items[i].id) === wantId)
                            return i;
                    }
                }
                for (let j = 0; j < workspaceCombo._items.length; ++j) {
                    if (workspaceCombo._items[j].name === workspaceCombo._storedName)
                        return j;
                }
                return -1;
            }

            readonly property int _matchedIdx: workspaceCombo._matchedIndex()

            readonly property string _inertReason: {
                if (!row.appSettings)
                    return "";
                if (row.appSettings.workspacesAvailable === false)
                    return PlacementI18n.i18n("This build has no dynamic workspaces, so this action does nothing.");
                if (row.appSettings.workspacesEnabled === false)
                    return PlacementI18n.i18n("Dynamic workspaces are turned off, so this action does nothing. Turn them on under Settings → Workspaces.");
                if (row.appSettings.workspacesActive === false)
                    return PlacementI18n.i18n("Dynamic workspaces cannot run yet, so this action does nothing. See Settings → Workspaces → Behavior.");
                if (workspaceCombo._entries.length === 0)
                    return PlacementI18n.i18n("Add a named workspace under Settings → Workspaces → Named Workspaces first.");
                if (workspaceCombo._matchedIdx < 0 && workspaceCombo._storedName !== "")
                    return PlacementI18n.i18n("No named workspace matches this target any more, so the rule does nothing until one is declared again.");
                return "";
            }

            objectName: "actionWorkspaceNameCombo"
            model: _items
            displayText: {
                if (_matchedIdx >= 0 && _matchedIdx < _items.length)
                    return String(_items[_matchedIdx].label || "");
                if (workspaceCombo._storedName !== "")
                    return PlacementI18n.i18nc("%1 is the name of a workspace that is no longer declared", "%1 (not declared)", workspaceCombo._storedName);
                if (row.appSettings && (row.appSettings.workspacesAvailable === false || row.appSettings.workspacesEnabled === false))
                    return PlacementI18n.i18n("Workspaces are turned off");
                if (workspaceCombo._entries.length === 0)
                    return PlacementI18n.i18n("Add a named workspace first");
                return PlacementI18n.i18n("Choose a workspace…");
            }
            Accessible.name: _param.label
            Accessible.description: workspaceCombo._inertReason
            onModelChanged: {
                if (!popup.visible)
                    currentIndex = workspaceCombo._matchedIndex();
            }
            onActivated: index => {
                const picked = workspaceCombo._items[index];
                if (!picked)
                    return;
                if (picked.name === workspaceCombo._storedName && workspaceCombo._normId(picked.id) === workspaceCombo._normId(workspaceCombo._storedId))
                    return;
                const next = row._withParam(_param.key, picked.name);
                if (picked.id !== "")
                    next[workspaceCombo._idKey] = picked.id;
                else
                    delete next[workspaceCombo._idKey];
                row.actionEdited(next);
            }

            Binding {
                target: workspaceCombo
                property: "currentIndex"
                value: workspaceCombo._matchedIdx
                when: !workspaceCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: workspaceCombo.popup
                property: "width"
                value: {
                    const winW = workspaceCombo.Window.window ? workspaceCombo.Window.window.width : 0;
                    const preferred = Math.max(workspaceCombo.width, 260);
                    return winW > 0 ? Math.min(preferred, Math.max(0, winW - 2 * Metrics.space8)) : preferred;
                }
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: workspaceCombo.popup
                property: "leftMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: workspaceCombo.popup
                property: "rightMargin"
                value: Metrics.space8
                restoreMode: Binding.RestoreNone
            }

            Style.ToolTip {
                visible: workspaceCombo.visible && !workspaceCombo.popup.visible && (workspaceCombo.hovered || workspaceCombo.activeFocus) && workspaceCombo._inertReason !== ""
                delay: 500
                text: workspaceCombo._inertReason
            }

            contentItem: Text {
                text: workspaceCombo.displayText
                textFormat: Text.PlainText
                font: workspaceCombo.font
                color: (workspaceCombo._matchedIdx < 0 && workspaceCombo._storedName === "") ? Theme.muted : Theme.text
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }

            delegate: Style.ItemDelegate {
                required property var modelData
                required property int index

                width: ListView.view ? ListView.view.width : workspaceCombo.popup.width
                text: String(modelData.label || "")
                font.pixelSize: workspaceCombo.font.pixelSize
                highlighted: workspaceCombo.highlightedIndex === index
            }
        }
    }
}
