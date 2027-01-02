// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings
import "../../js/FocusReason.js" as FocusReason

// The sets. A set holds the animations, the decorations and the overlays of one moment, and the
// user can put them back later. "Use" is an edit like any other: "Discard" takes it back.
Column {
    id: root

    /// The LibrarySets of the module.
    required property QtObject bridge
    property var sets: root.bridge.availableSets()
    readonly property alias saveArea: saveGroup
    readonly property alias importArea: dropZone

    /// Before the list changes: the page keeps its scroll position.
    signal aboutToRebuild

    function _partsText(set: var): string {
        const parts = [];
        if (set.animations)
            parts.push(PlacementI18n.i18nc("@info a part of a set, inside a list", "animations"));
        if (set.surfaces > 0)
            parts.push(PlacementI18n.i18ncp("@info the decorated surfaces in a set, inside a list", "%n surface", "%n surfaces", set.surfaces));
        if (set.overlays > 0)
            parts.push(PlacementI18n.i18nc("@info a part of a set, inside a list", "overlay"));
        const text = parts.join(", ");
        return text.charAt(0).toUpperCase() + text.slice(1);
    }

    function _save(overwrite: bool): void {
        if (!root.bridge.saveCurrentAsSet(nameField.text.trim(), overwrite))
            return;
        // Without a name the button is off, and an item that is off has no focus.
        if (saveButton.activeFocus)
            nameField.forceActiveFocus(FocusReason.handOn(saveButton));
        nameField.text = "";
    }

    function _requestSave(): void {
        if (!saveButton.enabled)
            return;
        const taken = root.bridge.existingSetName(nameField.text.trim());
        if (taken === "") {
            root._save(false);
            return;
        }
        replaceQuestion.name = taken;
        replaceQuestion.ask(saveButton);
    }

    // A change of the list makes all rows again. The same button of the same set keeps the focus,
    // or that of the next row when the set is gone.
    function _focusPlace(): var {
        for (let i = 0; i < rows.count; ++i) {
            const row = rows.itemAt(i) as SetRow;
            const button = row ? row.focusedButton() : null;
            if (button)
                return {
                    "id": row.modelData.id,
                    "index": i,
                    "button": button.objectName,
                    "reason": FocusReason.handOn(button)
                };
        }
        return null;
    }

    function _takeFocus(place: var): void {
        const same = root.sets.findIndex(set => set.id === place.id);
        const row = rows.itemAt(same >= 0 ? same : Math.min(place.index, rows.count - 1)) as SetRow;
        (row ? row.buttonFor(place.button) : nameField).forceActiveFocus(place.reason);
    }

    spacing: Metrics.gapSection

    Connections {
        target: root.bridge

        function onSetsChanged() {
            const place = root._focusPlace();
            root.aboutToRebuild();
            root.sets = root.bridge.availableSets();
            if (place)
                root._takeFocus(place);
        }
    }

    SettingGroup {
        id: saveGroup

        width: parent.width

        SettingRow {
            text: PlacementI18n.i18nc("@label the values that the app has now", "Current settings")

            Row {
                spacing: Metrics.space8

                Style.TextField {
                    id: nameField

                    objectName: "librarySetName"
                    width: 170
                    height: Metrics.controlHeight
                    placeholderText: PlacementI18n.i18nc("@info:placeholder", "Name")
                    Accessible.name: PlacementI18n.i18n("Set name")
                    Keys.onReturnPressed: event => {
                        event.accepted = true;
                        if (!event.isAutoRepeat)
                            root._requestSave();
                    }
                    Keys.onEnterPressed: event => {
                        event.accepted = true;
                        if (!event.isAutoRepeat)
                            root._requestSave();
                    }
                }

                PushButton {
                    id: saveButton

                    objectName: "librarySaveSet"
                    text: PlacementI18n.i18n("Save")
                    Accessible.name: PlacementI18n.i18n("Save set")
                    enabled: nameField.text.trim().length > 0
                    onClicked: root._requestSave()
                }
            }
        }
    }

    SettingGroup {
        width: parent.width
        visible: root.sets.length > 0

        Repeater {
            id: rows

            model: root.sets

            SetRow {}
        }
    }

    DropZone {
        id: dropZone

        objectName: "libraryDropSet"
        width: parent.width
        text: PlacementI18n.i18nc("@info", "Drop set file here")
        onDropped: urls => {
            for (const url of urls)
                root.bridge.importSet(url.toString());
        }

        PushButton {
            objectName: "librarySelectSet"
            text: PlacementI18n.i18nc("@action:button", "Select file")
            onClicked: importDialog.open()
        }
    }

    component SetRow: SettingRow {
        id: row

        required property var modelData

        function focusedButton(): Item {
            return [use, more, remove].find(button => button.activeFocus) ?? null;
        }

        // The active set has no button "Use".
        function buttonFor(name: string): Item {
            return [use, more, remove].find(button => button.visible && button.objectName === name) ?? more;
        }

        objectName: "librarySet_" + modelData.id
        text: String(modelData.name || "")

        Row {
            spacing: Metrics.space8

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: root._partsText(row.modelData)
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            Chip {
                anchors.verticalCenter: parent.verticalCenter
                visible: row.modelData.active === true
                text: PlacementI18n.i18nc("@info the app has the values of this set", "Active")
                iconName: "check"
                tone: "accent"
            }

            PushButton {
                id: use

                objectName: "librarySetUse"
                anchors.verticalCenter: parent.verticalCenter
                visible: row.modelData.active !== true
                text: PlacementI18n.i18nc("@action:button take the values of this set", "Use")
                Accessible.name: PlacementI18n.i18nc("@action:button %1 is the name of a set", "Use %1", row.text)
                onClicked: root.bridge.applySet(row.modelData.id)
            }

            TipIconButton {
                id: more

                objectName: "librarySetMore"
                anchors.verticalCenter: parent.verticalCenter
                iconName: "more"
                text: PlacementI18n.i18nc("@action:button %1 is the name of a set", "More actions for %1", row.text)
                onClicked: {
                    menu.focusReason = FocusReason.handOn(more);
                    menu.popup(more, 0, more.height + Metrics.space4);
                }

                Style.Menu {
                    id: menu

                    property int focusReason: Qt.OtherFocusReason
                    property bool renames: false

                    function askName(): void {
                        menu.renames = false;
                        renameQuestion.setId = row.modelData.id;
                        renameQuestion.ask(more, row.text, menu.focusReason);
                    }

                    margins: Metrics.space8
                    onAboutToShow: menu.renames = false
                    // The question opens after the menu, so only one of them has the keyboard. A menu that
                    // closes with no choice gives the focus back to its button, with the earlier reason.
                    onClosed: {
                        if (menu.renames)
                            menu.askName();
                        else if (more.activeFocus)
                            FocusReason.give(more, menu.focusReason);
                    }
                    onVisibleChanged: PlacementWindow.holdHistoryInput(root, menu, visible)
                    Component.onDestruction: PlacementWindow.holdHistoryInput(root, menu, false)

                    Style.MenuItem {
                        objectName: "librarySetRename"
                        text: PlacementI18n.i18nc("@action:inmenu", "Rename")
                        iconName: "edit"
                        onTriggered: {
                            menu.renames = menu.visible;
                            if (!menu.visible)
                                menu.askName();
                        }
                    }

                    Style.MenuItem {
                        objectName: "librarySetExport"
                        text: PlacementI18n.i18nc("@action:inmenu", "Export")
                        iconName: "upload"
                        onTriggered: {
                            exportDialog.setId = row.modelData.id;
                            exportDialog.open();
                        }
                    }
                }
            }

            TipIconButton {
                id: remove

                objectName: "librarySetDelete"
                anchors.verticalCenter: parent.verticalCenter
                iconName: "close"
                text: PlacementI18n.i18nc("@action:button %1 is the name of a curve or a set", "Delete %1", row.text)
                onClicked: {
                    deleteQuestion.setId = row.modelData.id;
                    deleteQuestion.name = row.text;
                    deleteQuestion.ask(remove);
                }
            }
        }
    }

    LibraryQuestion {
        id: replaceQuestion

        property string name

        objectName: "libraryReplaceSet"
        host: root
        title: PlacementI18n.i18n("Replace set?")
        text: PlacementI18n.i18n("“%1” already exists. Saving replaces what it currently holds.", replaceQuestion.name)
        acceptText: PlacementI18n.i18n("Replace")
        defaultAnswer: "reject"
        onConfirmed: root._save(true)
    }

    LibraryQuestion {
        id: deleteQuestion

        property string setId
        property string name

        objectName: "libraryDeleteSet"
        host: root
        title: PlacementI18n.i18n("Delete set?")
        text: PlacementI18n.i18n("“%1” will be permanently removed.", deleteQuestion.name)
        acceptText: PlacementI18n.i18n("Delete")
        defaultAnswer: "reject"
        onConfirmed: root.bridge.removeSet(deleteQuestion.setId)
    }

    LibraryQuestion {
        id: renameQuestion

        property string setId

        objectName: "libraryRenameSet"
        host: root
        title: PlacementI18n.i18nc("@title:window", "Rename set")
        acceptText: PlacementI18n.i18n("Save")
        asksName: true
        nameLabel: PlacementI18n.i18n("Set name")
        nameUsable: name => root.bridge.canRenameSet(renameQuestion.setId, name.trim())
        onConfirmed: name => root.bridge.renameSet(renameQuestion.setId, name)
    }

    FileDialog {
        id: importDialog

        title: PlacementI18n.i18n("Import Set")
        nameFilters: [PlacementI18n.i18n("Set files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: root.bridge.importSet(selectedFile.toString())
    }

    FileDialog {
        id: exportDialog

        property string setId

        title: PlacementI18n.i18n("Export Set")
        nameFilters: [PlacementI18n.i18n("Set files (*.json)"), PlacementI18n.i18n("All files (*)")]
        defaultSuffix: "json"
        fileMode: FileDialog.SaveFile
        onAccepted: root.bridge.exportSet(exportDialog.setId, FileUrl.toLocalFile(selectedFile))
    }
}
