// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import "js/SearchAnchorHelpers.js" as SearchAnchors
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// Compatibility settings: built-in Configuration tab (reset to defaults and
// host configuration extensions) plus module-contributed extension tabs
// (such as X11 and graphics, Plugins, Graphics).
SettingsFlickable {
    id: root

    required property QtObject controller
    property PhosphorControl.ApplicationController settingsApp: null

    readonly property QtObject edits: root.controller && root.controller.parts ? root.controller.parts.edits : null
    readonly property Item _overlay: T.Overlay.overlay
    property Item _resetReturnFocusTarget: null

    function selectTab(tabId: string): bool {
        return tabSlot.selectTab(tabId);
    }

    contentWidth: width
    naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

    onVisibleChanged: {
        if (!visible && defaultsConfirmPopup.opened) {
            defaultsConfirmPopup.close();
        }
    }

    Column {
        id: pageColumn

        x: root.centeredContentX
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        TabExtensionSlot {
            id: tabSlot

            objectName: "compatibilityTabSlot"
            width: parent.width
            Accessible.name: PlacementI18n.i18n("Compatibility")
            settingsApp: root.settingsApp
            pageId: "placement:compatibility"
            slot: "tabs"
            hideTabBarWhenSingle: true
            builtInTabs: [
                {
                    "tabId": "configuration",
                    "title": PlacementI18n.i18n("Configuration"),
                    "order": 40,
                    "tabComponent": configurationTabComponent
                }
            ]

            onCurrentTabIdChanged: {
                if (tabSlot.currentTabId !== "configuration" && defaultsConfirmPopup.opened) {
                    defaultsConfirmPopup.close();
                }
            }
        }
    }

    Component {
        id: configurationTabComponent

        Column {
            width: parent ? parent.width : Metrics.pageWidth
            spacing: Metrics.gapSection

            // Compositor and host configuration extensions.
            Loader {
                id: configurationSlotLoader

                objectName: "compatibilityConfigurationSlotLoader"
                width: parent.width
                active: root.settingsApp !== null
                visible: item !== null && item.shownCount > 0
                height: visible ? item.implicitHeight : 0

                sourceComponent: ExtensionSlot {
                    objectName: "compatibilityConfigurationSlot"
                    width: configurationSlotLoader.width
                    settingsApp: root.settingsApp
                    pageId: "placement:compatibility"
                    slot: "configuration"
                }
            }

            // ── All settings ─────────────────────────────────────────────
            SettingSection {
                id: allSettingsSection

                objectName: "sectionAllSettings"
                text: PlacementI18n.i18n("All settings")

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: resetDefaultsRow

                        readonly property string searchAnchor: "resetDefaults"

                        objectName: "rowResetDefaults"
                        text: PlacementI18n.i18n("Reset")

                        Component.onCompleted: root.registerSearchAnchor(searchAnchor, resetDefaultsRow)
                        Component.onDestruction: SearchAnchors.unregisterAnchor(root, searchAnchor, resetDefaultsRow)

                        Style.Button {
                            id: resetDefaultsButton

                            objectName: "resetDefaultsButton"
                            text: PlacementI18n.i18n("Reset to defaults")
                            Accessible.name: text
                            onClicked: {
                                root._resetReturnFocusTarget = resetDefaultsButton;
                                defaultsConfirmPopup.open();
                            }
                        }
                    }
                }
            }
        }
    }

    // ── Restore defaults confirmation dialog ─────────────────────────────
    T.Popup {
        id: defaultsConfirmPopup

        objectName: "defaultsConfirmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(defaultsConfirmCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : defaultsConfirmCard.implicitWidth);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(defaultsConfirmCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : defaultsConfirmCard.implicitHeight);
        }

        onOpened: defaultsConfirmCard.forceActiveFocus()
        onClosed: {
            const target = root._resetReturnFocusTarget;
            if (root.visible && target && target.visible && target.enabled)
                target.forceActiveFocus(Qt.OtherFocusReason);
        }
        onVisibleChanged: PlacementWindow.holdHistoryInput(root, defaultsConfirmPopup, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, defaultsConfirmPopup, false)

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: defaultsConfirmCard

            objectName: "defaultsConfirmCard"
            width: defaultsConfirmPopup.width
            title: PlacementI18n.i18n("Restore defaults?")
            text: PlacementI18n.i18n("This resets every setting on every page to its default value.")
            acceptText: PlacementI18n.i18n("Restore defaults")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!defaultsConfirmPopup.opened)
                    return;
                defaultsConfirmPopup.close();
                if (root.edits)
                    root.edits.resetAll();
            }
            onRejected: defaultsConfirmPopup.close()
        }
    }
}
