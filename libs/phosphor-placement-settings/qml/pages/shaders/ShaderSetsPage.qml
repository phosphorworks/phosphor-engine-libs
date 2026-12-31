// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

/**
 * @brief Domain-agnostic "Sets" page, shared by the Sets pages under
 *        Animations, Decorations and Overlays.
 *
 * A set bundles pack chains or assignments into one shareable JSON file.
 * Applying a set merges covered paths and leaves uncovered paths unchanged.
 */
SettingsFlickable {
    id: root

    readonly property Item _overlay: T.Overlay.overlay

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    /// The set store of the domain (ShaderSetStore).
    readonly property var bridge: root.controller.parts.sets
    readonly property bool _needsSave: Boolean(root.controller && root.controller.parts && root.controller.parts.dirty && root.controller.parts.dirty.needsSave)

    // ── Page copy ───────────────────────────────────────────────────────
    property string infoBannerText: ""
    property string saveDescription: ""
    property string importDescription: PlacementI18n.i18n("Sets are single JSON files under your data directory. Drop a set file here to import it, or use the buttons below.")
    property string emptyStateText: PlacementI18n.i18n("No sets saved yet.")
    property string nameFieldAccessibleName: PlacementI18n.i18n("Set name")
    property string descriptionFieldAccessibleName: PlacementI18n.i18n("Set description")
    /// token (e.g. "window") -> translated coverage-chip label.
    required property var coverageLabel
    /// count -> translated coverage count badge label.
    required property var coverageCountLabel
    /// name -> translated apply-confirmation subtitle.
    required property var applySubtitleFor
    /// Search deep-link anchors (listed in the module metadata).
    property string saveAnchor: ""
    property string importAnchor: ""
    property string savedAnchor: ""

    property var setsList: bridge ? bridge.availableSets() : []

    function _save(overwrite: bool): void {
        if (!root.bridge)
            return;
        if (root.bridge.saveCurrentAsSet(nameField.text.trim(), descField.text.trim(), overwrite)) {
            nameField.text = "";
            descField.text = "";
        }
    }

    function _requestSave(): void {
        if (!saveButton.enabled)
            return;
        const taken = root.bridge ? root.bridge.existingSetName(nameField.text.trim()) : "";
        if (taken.length > 0) {
            replaceConfirm.takenName = taken;
            replaceConfirm.open();
            return;
        }
        root._save(false);
    }

    objectName: "shaderSetsPage"
    contentWidth: width
    naturalContentHeight: content.implicitHeight + 2 * Metrics.pageMargin
    clip: true

    onSetsListChanged: root.holdContentHeight()

    Connections {
        target: root.bridge

        function onSetsChanged() {
            root.setsList = root.bridge ? root.bridge.availableSets() : [];
        }

        function onToastRequested(text) {
            PlacementWindow.showToast(root, text);
        }
    }

    Column {
        id: content

        x: root.centeredContentX
        y: Metrics.space8
        width: root.centeredContentWidth
        spacing: Metrics.gapSection

        InlineMessage {
            objectName: "shaderSetsInfoBanner"
            width: parent.width
            kind: "info"
            visible: root.infoBannerText.length > 0
            text: root.infoBannerText
        }

        // ── Save current state ──────────────────────────────────────────
        SettingSection {
            id: saveSection

            property bool expanded: false

            objectName: "saveSetSection"
            width: parent.width
            text: PlacementI18n.i18n("Save current state")

            Component.onCompleted: {
                expanded = root.setsList.length === 0;
                if (root.saveAnchor.length > 0)
                    root.registerSearchAnchor(root.saveAnchor, saveSection);
            }
            Component.onDestruction: {
                if (root.saveAnchor.length > 0)
                    root.unregisterSearchAnchor(root.saveAnchor, saveSection);
            }

            trailing: IconButton {
                objectName: "saveSectionToggleButton"
                iconName: saveSection.expanded ? "chevronDown" : "chevronRight"
                text: saveSection.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
                onClicked: saveSection.expanded = !saveSection.expanded
            }

            SettingGroup {
                width: parent.width
                visible: saveSection.expanded

                Item {
                    width: parent.width
                    implicitHeight: saveFormColumn.implicitHeight + 2 * Metrics.space16

                    Column {
                        id: saveFormColumn

                        x: 0
                        y: Metrics.space16
                        width: parent.width
                        spacing: Metrics.space12

                        Text {
                            width: parent.width
                            visible: root.saveDescription.length > 0
                            text: root.saveDescription
                            textFormat: Text.PlainText
                            wrapMode: Text.WordWrap
                            color: Theme.muted
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textBody
                            font.weight: Metrics.weightBody
                            lineHeight: Metrics.lineBody
                            lineHeightMode: Text.FixedHeight
                        }

                        InlineMessage {
                            objectName: "unsavedChangesCaptureNotice"
                            width: parent.width
                            kind: "info"
                            visible: root._needsSave
                            text: PlacementI18n.i18n("This captures your current values, including the changes you have not saved yet.")
                        }

                        Style.TextField {
                            id: nameField

                            objectName: "saveSetNameField"
                            width: parent.width
                            placeholderText: PlacementI18n.i18n("Set name…")
                            Accessible.name: root.nameFieldAccessibleName
                            Keys.onReturnPressed: event => {
                                if (event.isAutoRepeat) {
                                    event.accepted = true;
                                    return;
                                }
                                event.accepted = true;
                                root._requestSave();
                            }
                            Keys.onEnterPressed: event => {
                                if (event.isAutoRepeat) {
                                    event.accepted = true;
                                    return;
                                }
                                event.accepted = true;
                                root._requestSave();
                            }
                        }

                        Style.TextField {
                            id: descField

                            objectName: "saveSetDescField"
                            width: parent.width
                            placeholderText: PlacementI18n.i18n("Description (optional)…")
                            Accessible.name: root.descriptionFieldAccessibleName
                            Keys.onReturnPressed: event => {
                                if (event.isAutoRepeat) {
                                    event.accepted = true;
                                    return;
                                }
                                event.accepted = true;
                                root._requestSave();
                            }
                            Keys.onEnterPressed: event => {
                                if (event.isAutoRepeat) {
                                    event.accepted = true;
                                    return;
                                }
                                event.accepted = true;
                                root._requestSave();
                            }
                        }

                        Item {
                            width: parent.width
                            height: saveButton.implicitHeight

                            PushButton {
                                id: saveButton

                                objectName: "saveSetButton"
                                anchors.right: parent.right
                                highlighted: true
                                icon.name: "save"
                                text: PlacementI18n.i18n("Save")
                                Accessible.name: PlacementI18n.i18n("Save set")
                                enabled: nameField.text.trim().length > 0
                                onClicked: root._requestSave()
                            }
                        }
                    }
                }
            }
        }

        // ── Import card ─────────────────────────────────────────────────
        ImportDropCard {
            id: importCard

            objectName: "importSetCard"
            width: parent.width
            headerText: PlacementI18n.i18n("User sets")
            searchAnchor: root.importAnchor
            description: root.importDescription
            idleText: PlacementI18n.i18nc("@info drop-zone idle label", "Drop a set file here to import it")
            hoverText: PlacementI18n.i18nc("@info drop-zone hover label", "Release to import the set")
            idleIcon: "file"
            hoverIcon: "download"
            importFn: url => root.bridge ? root.bridge.importSet(url) : false
            openImportDialogFn: () => importDialog.open()
            openFolderFn: root.bridge ? () => root.bridge.openSetsDirectory() : null
            importButtonAccessibleName: PlacementI18n.i18n("Import a set from a file")
            openFolderAccessibleName: PlacementI18n.i18n("Open the sets folder")
            successTextFn: name => PlacementI18n.i18nc("@info set import success", "Imported set “%1”.", name)
            failureTextFn: name => PlacementI18n.i18nc("@info set import failure", "Could not import “%1”. The file must be a set saved from this page.", name)

            Component.onCompleted: {
                if (root.importAnchor.length > 0)
                    root.registerSearchAnchor(root.importAnchor, importCard);
            }
            Component.onDestruction: {
                if (root.importAnchor.length > 0)
                    root.unregisterSearchAnchor(root.importAnchor, importCard);
            }
        }

        // ── Saved sets list ─────────────────────────────────────────────
        SettingSection {
            id: savedSection

            objectName: "savedSetsSection"
            width: parent.width
            text: PlacementI18n.i18n("Saved sets")

            Component.onCompleted: {
                if (root.savedAnchor.length > 0)
                    root.registerSearchAnchor(root.savedAnchor, savedSection);
            }
            Component.onDestruction: {
                if (root.savedAnchor.length > 0)
                    root.unregisterSearchAnchor(root.savedAnchor, savedSection);
            }

            trailing: Text {
                objectName: "savedSetsCountLabel"
                text: root.setsList.length === 1 ? PlacementI18n.i18n("1 set") : PlacementI18n.i18n("%1 sets", root.setsList.length)
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            EmptyState {
                objectName: "emptySetsState"
                width: parent.width
                visible: root.setsList.length === 0
                iconName: "layers"
                text: root.emptyStateText
            }

            SettingGroup {
                width: parent.width
                visible: root.setsList.length > 0

                Repeater {
                    model: root.setsList

                    delegate: ShaderSetCard {
                        width: parent ? parent.width : content.width
                        bridge: root.bridge
                        coverageLabel: root.coverageLabel
                        coverageCountLabel: root.coverageCountLabel
                        applySubtitleFor: root.applySubtitleFor
                    }
                }
            }
        }
    }

    // ── Replace confirmation modal ──────────────────────────────────────
    T.Popup {
        id: replaceConfirm

        property string takenName: ""

        function _confirmReplace(): void {
            if (!replaceConfirm.opened)
                return;
            root._save(true);
            replaceConfirm.close();
        }

        objectName: "replaceSetConfirmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(440, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : 440);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(replaceConfirmCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : replaceConfirmCard.implicitHeight);
        }

        onOpened: replaceConfirmCard.forceActiveFocus()
        onClosed: {
            if (saveButton.visible && saveButton.enabled)
                saveButton.forceActiveFocus(Qt.OtherFocusReason);
        }
        onVisibleChanged: PlacementWindow.holdHistoryInput(root, replaceConfirm, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, replaceConfirm, false)

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: replaceConfirmCard

            objectName: "replaceSetConfirmCard"
            width: replaceConfirm.width
            title: PlacementI18n.i18n("Replace set?")
            text: PlacementI18n.i18n("“%1” already exists. Saving replaces what it currently holds.", replaceConfirm.takenName)
            acceptText: PlacementI18n.i18n("Replace")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"
            onAccepted: replaceConfirm._confirmReplace()
            onRejected: replaceConfirm.close()
        }
    }

    FileDialog {
        id: importDialog

        title: PlacementI18n.i18n("Import Set")
        nameFilters: [PlacementI18n.i18n("Set files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            if (!root.bridge)
                return;
            const path = FileUrl.toLocalFile(selectedFile);
            importCard.showResult(root.bridge.importSet(path), selectedFile);
        }
    }
}
