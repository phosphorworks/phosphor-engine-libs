// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief A "bring your own files" section: description, drop zone, result
 *        banner, and the Import / Open Folder actions.
 *
 * Shared by the shader browser and the shader sets pages. The host supplies
 * the copy and the actions. `importFn` takes the dropped or chosen URL and
 * returns the outcome (a bool or the stored name), which drives the result
 * banner.
 */
SettingSection {
    id: card

    /// Section title (alias to SettingSection.text for caller compatibility).
    property alias headerText: card.text
    /// Optional search anchor id registered by the host page.
    property string searchAnchor: ""
    /// Whether the section can collapse.
    property bool collapsible: true
    /// Expanded state (also recognized by SettingsFlickable.revealAnchor).
    property bool expanded: true

    /// Called with a URL (dropped, or chosen in the host's file dialog).
    /// Returns a bool or the stored name ("" on failure).
    required property var importFn
    /// Opens the destination folder in the file manager. Null hides the button.
    property var openFolderFn: null
    /// Opens the host's file dialog. Null hides the Import button.
    property var openImportDialogFn: null

    property string description: ""
    property string idleText: ""
    property string hoverText: ""
    property string idleIcon: "download"
    property string hoverIcon: "upload"
    property real iconSize: Metrics.iconLarge
    property real dropZoneHeight: 0
    /// Given the imported item's name, the banner text for each outcome.
    required property var successTextFn
    /// Null when the host's import already reports every failure itself.
    property var failureTextFn: null

    property string importButtonText: PlacementI18n.i18n("Import…")
    property string importButtonAccessibleName: ""
    property string openFolderAccessibleName: ""

    /// Show the outcome of importing @p url, given what `importFn` returned.
    function showResult(result: var, url: var): void {
        const storedName = typeof result === "string" ? result : "";
        const ok = result === true || storedName.length > 0;
        if (!ok && card.failureTextFn === null) {
            autoHideTimer.stop();
            resultBanner.visible = false;
            return;
        }
        let name = storedName;
        if (name.length === 0) {
            const trimmed = String(url).replace(/\/+$/, "");
            try {
                name = decodeURIComponent(trimmed.split("/").pop());
            } catch (e) {
                name = trimmed.split("/").pop();
            }
        }
        if (name.length === 0)
            name = PlacementI18n.i18nc("@item fallback name for a file with no usable name", "the file");

        resultBanner.kind = ok ? "success" : "error";
        resultBanner.text = ok ? card.successTextFn(name) : card.failureTextFn(name);
        resultBanner.visible = true;
        autoHideTimer.restart();
    }

    width: parent ? parent.width : Metrics.pageWidth

    trailing: IconButton {
        objectName: "importCardToggleButton"
        visible: card.collapsible
        iconName: card.expanded ? "chevronDown" : "chevronRight"
        text: card.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
        onClicked: card.expanded = !card.expanded
    }

    Column {
        width: parent.width
        visible: !card.collapsible || card.expanded
        spacing: Metrics.gapLoose

        Text {
            width: parent.width
            visible: text.length > 0
            text: card.description
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textBody
            font.weight: Metrics.weightBody
            lineHeight: Metrics.lineBody
            lineHeightMode: Text.FixedHeight
        }

        DropZone {
            id: dropZone

            objectName: "importDropZone"
            width: parent.width
            height: Math.max(implicitHeight, card.dropZoneHeight)
            iconName: card.idleIcon
            text: card.idleText
            onDropped: urls => {
                if (!urls || urls.length === 0)
                    return;
                card.showResult(card.importFn(urls[0]), urls[0]);
            }

            Row {
                spacing: Metrics.gap
                visible: card.openImportDialogFn !== null || card.openFolderFn !== null

                PushButton {
                    objectName: "importDialogButton"
                    visible: card.openImportDialogFn !== null
                    text: card.importButtonText
                    icon.name: "download"
                    Accessible.name: card.importButtonAccessibleName.length > 0 ? card.importButtonAccessibleName : card.importButtonText
                    onClicked: {
                        if (card.openImportDialogFn)
                            card.openImportDialogFn();
                    }
                }

                PushButton {
                    objectName: "openFolderButton"
                    visible: card.openFolderFn !== null
                    flat: card.openImportDialogFn !== null
                    text: PlacementI18n.i18n("Open Folder")
                    icon.name: "folder"
                    Accessible.name: card.openFolderAccessibleName.length > 0 ? card.openFolderAccessibleName : text
                    onClicked: {
                        if (card.openFolderFn)
                            card.openFolderFn();
                    }
                }
            }
        }

        InlineMessage {
            id: resultBanner

            objectName: "importResultBanner"
            width: parent.width
            visible: false
            kind: "success"
            dismissable: true
            onDismissed: {
                autoHideTimer.stop();
                resultBanner.visible = false;
            }

            Timer {
                id: autoHideTimer

                interval: 6000
                onTriggered: resultBanner.visible = false
            }
        }
    }
}
