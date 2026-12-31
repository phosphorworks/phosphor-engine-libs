// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief One saved set row in the ShaderSetsPage list.
 *
 * Displays the set name, optional description, active/apply control, inline
 * edit/export/delete icon buttons, and a metadata strip with coverage chips,
 * coverage count, and last-updated timestamp. Modal dialogs are lazily loaded
 * on first interaction.
 */
Item {
    id: row

    readonly property Item _overlay: T.Overlay.overlay

    required property var modelData
    required property var bridge
    /// token (e.g. "window") -> translated chip label.
    required property var coverageLabel
    /// count -> translated coverage count badge label.
    required property var coverageCountLabel
    /// name -> translated apply-confirmation subtitle.
    required property var applySubtitleFor

    readonly property string setName: modelData && modelData.name ? String(modelData.name) : ""
    readonly property string setDescription: modelData && modelData.description ? String(modelData.description) : ""
    readonly property bool isActive: Boolean(modelData && modelData.active === true)
    readonly property var coverageList: (modelData && modelData.coverage) ? modelData.coverage : []
    readonly property int coverageCount: (modelData && modelData.coverageCount) ? modelData.coverageCount : 0
    readonly property date modifiedDate: (modelData && modelData.modified !== undefined && modelData.modified !== null) ? modelData.modified : new Date(NaN)
    readonly property bool hasModifiedStamp: !isNaN(modifiedDate.getTime())

    property Item _dialogFocusReturn: null

    function _openDialog(loader: var, setup: var, returnFocus: Item): void {
        row._dialogFocusReturn = returnFocus;
        loader.active = true;
        if (setup && loader.item)
            setup(loader.item);
        if (loader.item)
            loader.item.open();
    }

    function _restoreFocus(): void {
        const target = row._dialogFocusReturn;
        if (target && target.visible && target.enabled)
            target.forceActiveFocus(Qt.OtherFocusReason);
    }

    objectName: row.setName.length > 0 ? ("shaderSetCard_" + row.setName) : "shaderSetCard"
    width: parent ? parent.width : Metrics.pageWidth
    implicitHeight: rowColumn.implicitHeight + 2 * Metrics.space12

    Accessible.role: Accessible.ListItem
    Accessible.name: {
        const count = row.coverageCountLabel(row.coverageCount);
        return row.isActive ? PlacementI18n.i18nc("@item accessible name of the currently applied set, with its coverage summary", "%1, active, %2", row.setName, count) : PlacementI18n.i18nc("@item accessible name of a saved set, with its coverage summary", "%1, %2", row.setName, count);
    }

    // Hairline separator between rows inside SettingGroup.
    Rectangle {
        width: parent.width
        height: Metrics.lineWidth
        color: Theme.line
        visible: row.parent !== null && row.parent.children[0] !== row
    }

    Column {
        id: rowColumn

        x: 0
        y: Metrics.space12
        width: parent.width
        spacing: Metrics.space8

        // ── Top line: name + description on left, state & actions on right ─
        Item {
            width: parent.width
            height: Math.max(titleColumn.implicitHeight, actionsRow.implicitHeight)

            Column {
                id: titleColumn

                anchors.left: parent.left
                anchors.right: actionsRow.left
                anchors.rightMargin: Metrics.space12
                anchors.verticalCenter: parent.verticalCenter
                spacing: Metrics.space2

                Text {
                    objectName: "setNameLabel"
                    width: parent.width
                    text: row.setName
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textBody
                    font.weight: Metrics.weightStrong
                }

                Text {
                    objectName: "setDescriptionLabel"
                    width: parent.width
                    visible: row.setDescription.length > 0
                    text: row.setDescription
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }
            }

            Row {
                id: actionsRow

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: Metrics.space6

                Chip {
                    objectName: "setActiveChip"
                    anchors.verticalCenter: parent.verticalCenter
                    visible: row.isActive
                    tone: "success"
                    iconName: "check"
                    text: PlacementI18n.i18nc("@label badge on the saved set matching the current state", "Active")
                }

                PushButton {
                    id: applyButton

                    objectName: "applySetButton"
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !row.isActive
                    icon.name: "check"
                    text: PlacementI18n.i18n("Apply")
                    Accessible.name: PlacementI18n.i18n("Apply set %1", row.setName)
                    onClicked: row._openDialog(applyConfirmLoader, null, applyButton)
                }

                IconButton {
                    id: editButton

                    objectName: "editSetButton"
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "edit"
                    text: PlacementI18n.i18n("Edit set %1", row.setName)
                    onClicked: row._openDialog(editDialogLoader, dlg => {
                        dlg.seed(row.setName, row.setDescription);
                    }, editButton)

                    Style.ToolTip {
                        visible: editButton.hovered
                        text: PlacementI18n.i18n("Edit set")
                        delay: 500
                    }
                }

                IconButton {
                    id: exportButton

                    objectName: "exportSetButton"
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "upload"
                    text: PlacementI18n.i18n("Export set %1", row.setName)
                    onClicked: row._openDialog(exportDialogLoader, null, exportButton)

                    Style.ToolTip {
                        visible: exportButton.hovered
                        text: PlacementI18n.i18n("Export set")
                        delay: 500
                    }
                }

                IconButton {
                    id: deleteButton

                    objectName: "deleteSetButton"
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "trash"
                    text: PlacementI18n.i18n("Delete set %1", row.setName)
                    onClicked: row._openDialog(deleteConfirmLoader, null, deleteButton)

                    Style.ToolTip {
                        visible: deleteButton.hovered
                        text: PlacementI18n.i18n("Delete set")
                        delay: 500
                    }
                }
            }
        }

        // ── Bottom metadata line: coverage chips, count, updated stamp ──
        Flow {
            width: parent.width
            spacing: Metrics.space6
            visible: row.coverageList.length > 0 || row.coverageCount > 0 || row.hasModifiedStamp

            Repeater {
                model: row.coverageList

                delegate: Chip {
                    id: coverageChip

                    required property string modelData

                    text: row.coverageLabel(coverageChip.modelData)
                }
            }

            Chip {
                objectName: "setCoverageCountChip"
                visible: row.coverageCount > 0
                text: row.coverageCountLabel(row.coverageCount)
            }

            Text {
                objectName: "setModifiedLabel"
                height: Math.max(22, implicitHeight)
                verticalAlignment: Text.AlignVCenter
                visible: row.hasModifiedStamp
                text: row.hasModifiedStamp ? PlacementI18n.i18n("Updated %1", row.modifiedDate.toLocaleString(Qt.locale(), Locale.ShortFormat)) : ""
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textCaption
                font.weight: Metrics.weightBody
            }
        }
    }

    // ── Lazy modal dialogs ──────────────────────────────────────────────
    Loader {
        id: applyConfirmLoader

        active: false

        sourceComponent: T.Popup {
            id: applyPopup

            function _confirmApply(): void {
                if (!applyPopup.opened)
                    return;
                if (row.bridge)
                    row.bridge.applySet(row.setName);
                applyPopup.close();
            }

            objectName: "applySetConfirmPopup"
            modal: true
            dim: true
            focus: true
            padding: 0
            closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
            parent: row._overlay ?? row
            anchors.centerIn: parent
            width: {
                const host = row._overlay ?? parent;
                return Math.min(440, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : 440);
            }
            height: {
                const host = row._overlay ?? parent;
                return Math.min(applyCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : applyCard.implicitHeight);
            }

            onOpened: applyCard.forceActiveFocus()
            onClosed: row._restoreFocus()
            onVisibleChanged: PlacementWindow.holdHistoryInput(row, applyPopup, visible)
            Component.onDestruction: PlacementWindow.holdHistoryInput(row, applyPopup, false)

            background: Item {}

            T.Overlay.modal: Rectangle {
                color: Theme.shade
            }

            contentItem: DialogCard {
                id: applyCard

                objectName: "applySetConfirmCard"
                width: applyPopup.width
                title: PlacementI18n.i18n("Apply set?")
                text: row.applySubtitleFor(row.setName)
                acceptText: PlacementI18n.i18n("Apply")
                rejectText: PlacementI18n.i18n("Cancel")
                onAccepted: applyPopup._confirmApply()
                onRejected: applyPopup.close()
            }
        }
    }

    Loader {
        id: deleteConfirmLoader

        active: false

        sourceComponent: T.Popup {
            id: deletePopup

            function _confirmDelete(): void {
                if (!deletePopup.opened)
                    return;
                if (row.bridge)
                    row.bridge.removeSet(row.setName);
                deletePopup.close();
            }

            objectName: "deleteSetConfirmPopup"
            modal: true
            dim: true
            focus: true
            padding: 0
            closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
            parent: row._overlay ?? row
            anchors.centerIn: parent
            width: {
                const host = row._overlay ?? parent;
                return Math.min(440, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : 440);
            }
            height: {
                const host = row._overlay ?? parent;
                return Math.min(deleteCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : deleteCard.implicitHeight);
            }

            onOpened: deleteCard.forceActiveFocus()
            onClosed: row._restoreFocus()
            onVisibleChanged: PlacementWindow.holdHistoryInput(row, deletePopup, visible)
            Component.onDestruction: PlacementWindow.holdHistoryInput(row, deletePopup, false)

            background: Item {}

            T.Overlay.modal: Rectangle {
                color: Theme.shade
            }

            contentItem: DialogCard {
                id: deleteCard

                objectName: "deleteSetConfirmCard"
                width: deletePopup.width
                title: PlacementI18n.i18n("Delete set?")
                text: PlacementI18n.i18n("“%1” will be permanently removed.", row.setName)
                acceptText: PlacementI18n.i18n("Delete")
                rejectText: PlacementI18n.i18n("Cancel")
                defaultAnswer: "reject"
                onAccepted: deletePopup._confirmDelete()
                onRejected: deletePopup.close()
            }
        }
    }

    Loader {
        id: editDialogLoader

        active: false

        sourceComponent: T.Popup {
            id: editPopup

            readonly property bool nameUsable: row.bridge ? row.bridge.canUseSetName(editNameField.text, row.setName) : false

            function seed(name: string, description: string): void {
                editNameField.text = name;
                editDescField.text = description;
            }

            function _commitEdit(): void {
                if (!editPopup.opened || !editPopup.nameUsable)
                    return;
                if (row.bridge)
                    row.bridge.updateSet(row.setName, editNameField.text.trim(), editDescField.text.trim());
                editPopup.close();
            }

            objectName: "editSetPopup"
            modal: true
            dim: true
            focus: true
            padding: 0
            closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
            parent: row._overlay ?? row
            anchors.centerIn: parent
            width: {
                const host = row._overlay ?? parent;
                return Math.min(440, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : 440);
            }
            height: {
                const host = row._overlay ?? parent;
                return Math.min(editCard.implicitHeight, host && host.height > 0 ? Math.max(220, host.height - 2 * Metrics.pageMargin) : editCard.implicitHeight);
            }

            onOpened: {
                editNameField.forceActiveFocus();
                editNameField.selectAll();
            }
            onClosed: row._restoreFocus()
            onVisibleChanged: PlacementWindow.holdHistoryInput(row, editPopup, visible)
            Component.onDestruction: PlacementWindow.holdHistoryInput(row, editPopup, false)

            background: Item {}

            T.Overlay.modal: Rectangle {
                color: Theme.shade
            }

            contentItem: DialogCard {
                id: editCard

                objectName: "editSetCard"
                width: editPopup.width
                title: PlacementI18n.i18n("Edit set")
                acceptText: PlacementI18n.i18n("Save")
                rejectText: PlacementI18n.i18n("Cancel")
                acceptEnabled: editPopup.nameUsable
                onAccepted: editPopup._commitEdit()
                onRejected: editPopup.close()

                Column {
                    width: parent.width
                    spacing: Metrics.space8

                    Style.TextField {
                        id: editNameField

                        objectName: "editSetNameField"
                        width: parent.width
                        placeholderText: PlacementI18n.i18n("Set name…")
                        Accessible.name: PlacementI18n.i18n("Set name")
                        Keys.onReturnPressed: event => {
                            if (event.isAutoRepeat) {
                                event.accepted = true;
                                return;
                            }
                            event.accepted = true;
                            editPopup._commitEdit();
                        }
                        Keys.onEnterPressed: event => {
                            if (event.isAutoRepeat) {
                                event.accepted = true;
                                return;
                            }
                            event.accepted = true;
                            editPopup._commitEdit();
                        }
                    }

                    Style.TextField {
                        id: editDescField

                        objectName: "editSetDescField"
                        width: parent.width
                        placeholderText: PlacementI18n.i18n("Description (optional)…")
                        Accessible.name: PlacementI18n.i18n("Set description")
                        Keys.onReturnPressed: event => {
                            if (event.isAutoRepeat) {
                                event.accepted = true;
                                return;
                            }
                            event.accepted = true;
                            editPopup._commitEdit();
                        }
                        Keys.onEnterPressed: event => {
                            if (event.isAutoRepeat) {
                                event.accepted = true;
                                return;
                            }
                            event.accepted = true;
                            editPopup._commitEdit();
                        }
                    }
                }
            }
        }
    }

    Loader {
        id: exportDialogLoader

        active: false

        sourceComponent: FileDialog {
            title: PlacementI18n.i18n("Export Set")
            nameFilters: [PlacementI18n.i18n("Set files (*.json)"), PlacementI18n.i18n("All files (*)")]
            defaultSuffix: "json"
            fileMode: FileDialog.SaveFile
            onAccepted: {
                if (row.bridge)
                    row.bridge.exportSet(row.setName, FileUrl.toLocalFile(selectedFile));
            }
        }
    }
}
