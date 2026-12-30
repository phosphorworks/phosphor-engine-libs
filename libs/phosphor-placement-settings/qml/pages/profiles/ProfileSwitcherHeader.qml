// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Sidebar header profile switcher: shows the active profile's identicon mark and
// a ComboBox to switch profiles from any page. Collapses to zero height while no
// profiles exist. Declares `compact` so SettingsSidebar keeps the header visible
// in the icon-only rail.
Item {
    id: profileHeader

    property bool compact: false
    required property QtObject headerObject
    property QtObject settingsApp: null

    readonly property QtObject profilesBridge: profileHeader.headerObject && profileHeader.headerObject.parts ? profileHeader.headerObject.parts.profiles : null
    readonly property bool unsavedChanges: profileHeader.headerObject !== null && profileHeader.headerObject.parts && profileHeader.headerObject.parts.dirty ? Boolean(profileHeader.headerObject.parts.dirty.needsSave) : false
    property var profileRows: profilesBridge ? profilesBridge.availableProfiles() : []
    readonly property int activeIndex: {
        for (let i = 0; i < profileRows.length; ++i) {
            if (profileRows[i].active)
                return i;
        }
        return -1;
    }
    readonly property var activeRow: activeIndex >= 0 ? profileRows[activeIndex] : null
    readonly property bool popupOpen: profileCombo.popup.visible || switchConfirmPopup.opened

    property string _pendingProfileId: ""
    property string _pendingProfileName: ""

    implicitHeight: profileRows.length > 0 ? switcherRow.implicitHeight + 2 * Metrics.space8 : 0

    onPopupOpenChanged: PlacementWindow.holdHistoryInput(profileHeader, profileHeader, profileHeader.popupOpen)
    Component.onDestruction: PlacementWindow.holdHistoryInput(profileHeader, profileHeader, false)

    component SwitcherIdenticon: Item {
        id: sig

        property string signature: ""

        readonly property int _gridSize: 5
        readonly property int _halfColumns: 3
        readonly property real _cellSpacing: Math.max(1, Math.round(width * 0.06))
        readonly property real _cellSize: Math.max(1, (width - (sig._gridSize - 1) * sig._cellSpacing) / sig._gridSize)

        function cellInked(index: int): bool {
            if (signature.length < 4)
                return false;
            const column = index % sig._gridSize;
            const row = Math.floor(index / sig._gridSize);
            const mirrored = column >= sig._halfColumns ? sig._gridSize - 1 - column : column;
            const bit = row * sig._halfColumns + mirrored;
            const nibbleIndex = Math.floor(bit / 4);
            if (nibbleIndex >= signature.length)
                return false;
            const nibble = parseInt(signature.charAt(nibbleIndex), 16);
            return ((nibble >> (bit % 4)) & 1) === 1;
        }

        implicitWidth: Metrics.iconSize
        implicitHeight: Metrics.iconSize

        Grid {
            anchors.centerIn: parent
            columns: sig._gridSize
            rows: sig._gridSize
            spacing: sig._cellSpacing

            Repeater {
                model: sig._gridSize * sig._gridSize

                Rectangle {
                    required property int index

                    width: sig._cellSize
                    height: sig._cellSize
                    radius: Math.max(1, width * 0.25)
                    color: Theme.accent
                    opacity: sig.cellInked(index) ? 1 : 0.15
                }
            }
        }
    }

    Connections {
        target: profileHeader.profilesBridge

        function onProfilesChanged() {
            profileHeader.profileRows = profileHeader.profilesBridge ? profileHeader.profilesBridge.availableProfiles() : [];
        }
    }

    Timer {
        id: settingsEditRefresh

        interval: 250
        onTriggered: profileHeader.profileRows = profileHeader.profilesBridge ? profileHeader.profilesBridge.availableProfiles() : []
    }

    Connections {
        target: PlacementContext.settings

        function onSettingsChanged() {
            settingsEditRefresh.restart();
        }

        function onEditorSettingsChanged() {
            settingsEditRefresh.restart();
        }
    }

    Item {
        id: switcherRow

        objectName: "profileSwitcherRow"
        visible: profileHeader.profileRows.length > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: Metrics.space8
        anchors.rightMargin: Metrics.space8
        implicitHeight: profileCombo.implicitHeight

        Item {
            id: markSlot

            objectName: "profileSwitcherMark"
            visible: profileHeader.profileRows.length > 0
            anchors.verticalCenter: parent.verticalCenter
            x: profileHeader.compact ? Math.round((parent.width - width) / 2) : Metrics.space8
            width: Metrics.iconSize
            height: Metrics.iconSize
            z: 1

            SwitcherIdenticon {
                anchors.fill: parent
                visible: profileHeader.activeRow !== null
                signature: profileHeader.activeRow ? profileHeader.activeRow.signature : ""
            }

            Icon {
                anchors.centerIn: parent
                visible: profileHeader.activeRow === null
                name: "user"
                size: Metrics.iconSmall
                color: Theme.muted
            }

            Rectangle {
                objectName: "profileSwitcherModifiedDot"
                visible: profileHeader.activeRow !== null && profileHeader.activeRow.modified
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.rightMargin: -Metrics.space2
                anchors.topMargin: -Metrics.space2
                width: Metrics.space6
                height: width
                radius: width / 2
                color: Theme.warning
                border.width: Metrics.lineWidth
                border.color: Theme.sidebar
            }
        }

        Style.ComboBox {
            id: profileCombo

            objectName: "profileSwitcherCombo"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: profileHeader.compact ? 0 : markSlot.x + markSlot.width + Metrics.space8
            anchors.verticalCenter: parent.verticalCenter
            opacity: profileHeader.compact ? 0 : 1
            model: profileHeader.profileRows.map(r => r.name)
            displayText: profileHeader.activeRow ? profileHeader.activeRow.name : PlacementI18n.i18n("No profile")
            Accessible.name: PlacementI18n.i18n("Active profile")

            Binding {
                target: profileCombo
                property: "currentIndex"
                value: profileHeader.activeIndex
                when: !profileCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }

            Binding {
                target: profileCombo.popup
                property: "width"
                value: Math.max(profileCombo.width, 196)
                restoreMode: Binding.RestoreNone
            }

            onModelChanged: {
                if (!popup.visible)
                    currentIndex = profileHeader.activeIndex;
            }
            onActivated: index => {
                const row = profileHeader.profileRows[index];
                if (!row || !profileHeader.profilesBridge) {
                    profileCombo.currentIndex = profileHeader.activeIndex;
                    return;
                }
                if (profileHeader.unsavedChanges) {
                    profileHeader._pendingProfileId = row.id;
                    profileHeader._pendingProfileName = row.name;
                    profileCombo.currentIndex = profileHeader.activeIndex;
                    switchConfirmPopup.open();
                    return;
                }
                if (!profileHeader.profilesBridge.activateProfile(row.id))
                    profileCombo.currentIndex = profileHeader.activeIndex;
            }
        }
    }

    T.Popup {
        id: switchConfirmPopup

        objectName: "profileSwitcherConfirmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: T.Overlay.overlay
        anchors.centerIn: T.Overlay.overlay
        width: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(switchConfirmCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : switchConfirmCard.implicitWidth);
        }
        height: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(switchConfirmCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : switchConfirmCard.implicitHeight);
        }

        onOpened: switchConfirmCard.forceActiveFocus()
        onClosed: {
            profileHeader._pendingProfileId = "";
            profileHeader._pendingProfileName = "";
            if (!profileCombo.popup.visible)
                profileCombo.currentIndex = profileHeader.activeIndex;
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: switchConfirmCard

            objectName: "profileSwitcherConfirmCard"
            width: switchConfirmPopup.width
            title: PlacementI18n.i18n("Use this profile?")
            text: PlacementI18n.i18n("You have unsaved changes. Switching to \"%1\" replaces them.", profileHeader._pendingProfileName)
            acceptText: PlacementI18n.i18n("Use profile")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!switchConfirmPopup.opened)
                    return;
                if (profileHeader.profilesBridge && profileHeader._pendingProfileId !== "")
                    profileHeader.profilesBridge.activateProfile(profileHeader._pendingProfileId);
                switchConfirmPopup.close();
            }
            onRejected: switchConfirmPopup.close()
        }
    }
}
