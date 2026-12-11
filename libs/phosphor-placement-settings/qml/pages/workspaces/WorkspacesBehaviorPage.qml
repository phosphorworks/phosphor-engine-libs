// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Dynamic workspaces, Behavior leaf.
 *
 * Card order: the sections of other modules before the Behavior card (for
 * example a warning of the host that the feature cannot run), then the cap
 * warning, then the Behavior card, then the sections of other modules after
 * it. The feature's master enable is the sidebar toggle on the Workspaces
 * parent row (the placement-mode pattern), so this page carries no duplicate
 * enable switch. Like the mode pages, its rows stay editable while the
 * feature is off.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context. `controller` is this page's ConfigPage,
    // with the dynamic workspaces state (NamedWorkspaces) as the `workspaces`
    // part. settingsApp reaches the ExtensionSlots of the host.
    required property QtObject controller
    required property ApplicationController settingsApp

    readonly property QtObject workspaces: root.controller.parts.workspaces

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // No page-level info banner: the mode pages carry their explanation
        // in row descriptions, and this page does the same. The two
        // InlineMessages below are true WARNINGS, hidden in the normal state.
        // The sections that other modules place before the behavior card,
        // for example a warning of the host.
        ExtensionSlot {
            Layout.fillWidth: true
            settingsApp: root.settingsApp
            pageId: "placement:workspaces-behavior"
            slot: "before:workspacesBehavior"
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Warning
            text: PlacementI18n.i18n("Workspace limit reached. New workspaces cannot be added until one is removed.")
            visible: root.workspaces.active && root.workspaces.atCap
        }

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Behavior")
            searchAnchor: "workspacesBehavior"

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Workspace hint")
                    searchAnchor: "workspacesSnapBackOsdHint"
                    description: PlacementI18n.i18n("Show a hint when a switch lands on a workspace that belongs to another monitor and is sent back.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Show workspace hint")
                        controller: root.controller
                        anchor: "workspacesSnapBackOsdHint"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Fullscreen windows get their own workspace")
                    searchAnchor: "workspacesFullscreenOwnWorkspace"
                    description: PlacementI18n.i18n("Move a window that goes fullscreen to a new workspace directly after the one it was on. When it leaves fullscreen, it goes back to its place and the monitor shows that workspace again. When it closes, the monitor shows that workspace again and the window you last used there gets the focus.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Fullscreen windows get their own workspace")
                        controller: root.controller
                        anchor: "workspacesFullscreenOwnWorkspace"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Borderless windows get their own workspace")
                    searchAnchor: "workspacesBorderlessOwnWorkspace"
                    description: PlacementI18n.i18n("Treat a window with no title bar that covers its whole screen, such as a borderless game, like a fullscreen window: it moves to a new workspace directly after the one it was on, and goes back when it stops covering the screen.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Borderless windows get their own workspace")
                        controller: root.controller
                        anchor: "workspacesBorderlessOwnWorkspace"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Maximized windows get their own workspace")
                    searchAnchor: "workspacesMaximizedOwnWorkspace"
                    description: PlacementI18n.i18n("Move a window that you maximize to a new workspace directly after the one it was on. It stays maximized there. When you restore it, it goes back to its place and the monitor shows that workspace again. When it closes, the monitor shows that workspace again and the window you last used there gets the focus.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Maximized windows get their own workspace")
                        controller: root.controller
                        anchor: "workspacesMaximizedOwnWorkspace"
                    }
                }
            }
        }

        // The sections that other modules place after the behavior card.
        ExtensionSlot {
            Layout.fillWidth: true
            settingsApp: root.settingsApp
            pageId: "placement:workspaces-behavior"
            slot: "after:workspacesBehavior"
        }
    }
}
