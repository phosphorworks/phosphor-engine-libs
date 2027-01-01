// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Dynamic workspaces > Behavior: workspace hint and dedicated-workspace toggles,
// plus host extension slots before and after the Behavior section.
Item {
    id: root

    required property QtObject controller
    property PhosphorControl.ApplicationController settingsApp: null
    property QtObject anchorHost: null

    readonly property QtObject workspaces: root.controller ? root.controller.parts.workspaces : null
    readonly property QtObject _values: root.controller ? root.controller.values : null
    property int _rev: 0

    implicitHeight: pageColumn.implicitHeight

    function revealAnchor(anchor: string): void {
        if (root.anchorHost)
            root.anchorHost.revealAnchor(anchor);
    }

    function _boolValue(anchor: string): bool {
        void root._rev;
        if (!root._values)
            return false;
        return Boolean(root._values[anchor]);
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        return Boolean(root._values[anchor]) !== Boolean(meta.defaultValue);
    }

    function _setValue(anchor: string, value: bool): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    Column {
        id: pageColumn

        width: parent.width
        spacing: Metrics.gapSection

        // Host sections placed before the Behavior section (such as a prerequisite notice).
        Loader {
            id: beforeSlotLoader

            width: parent.width
            active: root.settingsApp !== null
            visible: item !== null && item.shownCount > 0
            height: visible ? item.implicitHeight : 0

            sourceComponent: ExtensionSlot {
                width: beforeSlotLoader.width
                settingsApp: root.settingsApp
                pageId: "placement:workspaces"
                slot: "before:workspacesBehavior"
            }
        }

        InlineMessage {
            objectName: "workspacesCapWarning"
            width: parent.width
            kind: "warning"
            visible: root.workspaces !== null && root.workspaces.active && root.workspaces.atCap
            text: PlacementI18n.i18n("Workspace limit reached. Remove a workspace before you add another.")
        }

        SettingSection {
            id: behaviorSection

            readonly property string searchAnchor: "workspacesBehavior"

            objectName: "sectionWorkspacesBehavior"
            text: PlacementI18n.i18n("Workspaces")

            Component.onCompleted: {
                if (root.anchorHost)
                    root.anchorHost.registerSearchAnchor(searchAnchor, behaviorSection);
            }
            Component.onDestruction: SearchAnchors.unregisterAnchor(root.anchorHost, searchAnchor, behaviorSection)

            SettingGroup {
                width: parent.width

                SettingRow {
                    id: snapBackHintRow

                    readonly property string searchAnchor: "workspacesSnapBackOsdHint"

                    objectName: "rowWorkspacesSnapBackOsdHint"
                    text: PlacementI18n.i18n("Hint for workspaces on other screens")
                    modified: root._isModified(searchAnchor)
                    onReset: root._reset(searchAnchor)

                    Component.onCompleted: {
                        if (root.anchorHost)
                            root.anchorHost.registerSearchAnchor(searchAnchor, snapBackHintRow);
                    }
                    Component.onDestruction: SearchAnchors.unregisterAnchor(root.anchorHost, searchAnchor, snapBackHintRow)

                    Style.Switch {
                        id: snapBackHintSwitch

                        objectName: "workspacesSnapBackOsdHintSwitch"
                        Accessible.name: PlacementI18n.i18n("Hint for workspaces on other screens")
                        onToggled: root._setValue(snapBackHintRow.searchAnchor, checked)

                        Binding {
                            target: snapBackHintSwitch
                            property: "checked"
                            value: root._boolValue(snapBackHintRow.searchAnchor)
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }
        }

        SettingSection {
            id: dedicatedSection

            objectName: "sectionWorkspacesDedicated"
            text: PlacementI18n.i18n("Dedicated workspace")

            SettingGroup {
                width: parent.width

                SettingRow {
                    id: fullscreenOwnRow

                    readonly property string searchAnchor: "workspacesFullscreenOwnWorkspace"

                    objectName: "rowWorkspacesFullscreenOwnWorkspace"
                    text: PlacementI18n.i18n("Fullscreen windows")
                    modified: root._isModified(searchAnchor)
                    onReset: root._reset(searchAnchor)

                    Component.onCompleted: {
                        if (root.anchorHost)
                            root.anchorHost.registerSearchAnchor(searchAnchor, fullscreenOwnRow);
                    }
                    Component.onDestruction: SearchAnchors.unregisterAnchor(root.anchorHost, searchAnchor, fullscreenOwnRow)

                    Style.Switch {
                        id: fullscreenOwnSwitch

                        objectName: "workspacesFullscreenOwnWorkspaceSwitch"
                        Accessible.name: PlacementI18n.i18n("Fullscreen windows")
                        onToggled: root._setValue(fullscreenOwnRow.searchAnchor, checked)

                        Binding {
                            target: fullscreenOwnSwitch
                            property: "checked"
                            value: root._boolValue(fullscreenOwnRow.searchAnchor)
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                SettingRow {
                    id: borderlessOwnRow

                    readonly property string searchAnchor: "workspacesBorderlessOwnWorkspace"

                    objectName: "rowWorkspacesBorderlessOwnWorkspace"
                    text: PlacementI18n.i18n("Borderless windows")
                    modified: root._isModified(searchAnchor)
                    onReset: root._reset(searchAnchor)

                    Component.onCompleted: {
                        if (root.anchorHost)
                            root.anchorHost.registerSearchAnchor(searchAnchor, borderlessOwnRow);
                    }
                    Component.onDestruction: SearchAnchors.unregisterAnchor(root.anchorHost, searchAnchor, borderlessOwnRow)

                    Style.Switch {
                        id: borderlessOwnSwitch

                        objectName: "workspacesBorderlessOwnWorkspaceSwitch"
                        Accessible.name: PlacementI18n.i18n("Borderless windows")
                        onToggled: root._setValue(borderlessOwnRow.searchAnchor, checked)

                        Binding {
                            target: borderlessOwnSwitch
                            property: "checked"
                            value: root._boolValue(borderlessOwnRow.searchAnchor)
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }

                SettingRow {
                    id: maximizedOwnRow

                    readonly property string searchAnchor: "workspacesMaximizedOwnWorkspace"

                    objectName: "rowWorkspacesMaximizedOwnWorkspace"
                    text: PlacementI18n.i18n("Maximized windows")
                    modified: root._isModified(searchAnchor)
                    onReset: root._reset(searchAnchor)

                    Component.onCompleted: {
                        if (root.anchorHost)
                            root.anchorHost.registerSearchAnchor(searchAnchor, maximizedOwnRow);
                    }
                    Component.onDestruction: SearchAnchors.unregisterAnchor(root.anchorHost, searchAnchor, maximizedOwnRow)

                    Style.Switch {
                        id: maximizedOwnSwitch

                        objectName: "workspacesMaximizedOwnWorkspaceSwitch"
                        Accessible.name: PlacementI18n.i18n("Maximized windows")
                        onToggled: root._setValue(maximizedOwnRow.searchAnchor, checked)

                        Binding {
                            target: maximizedOwnSwitch
                            property: "checked"
                            value: root._boolValue(maximizedOwnRow.searchAnchor)
                            restoreMode: Binding.RestoreNone
                        }
                    }
                }
            }
        }

        // Compositor and host sections in the Behavior tab.
        Loader {
            id: behaviorSlotLoader

            width: parent.width
            active: root.settingsApp !== null
            visible: item !== null && item.shownCount > 0
            height: visible ? item.implicitHeight : 0

            sourceComponent: ExtensionSlot {
                width: behaviorSlotLoader.width
                settingsApp: root.settingsApp
                pageId: "placement:workspaces"
                slot: "behavior"
            }
        }

        // Host sections placed after the Behavior section.
        Loader {
            id: afterSlotLoader

            width: parent.width
            active: root.settingsApp !== null
            visible: item !== null && item.shownCount > 0
            height: visible ? item.implicitHeight : 0

            sourceComponent: ExtensionSlot {
                width: afterSlotLoader.width
                settingsApp: root.settingsApp
                pageId: "placement:workspaces"
                slot: "after:workspacesBehavior"
            }
        }
    }
}
