// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief Import / open-folder card for the per-mode library pages.
 *
 * Mirrors the shader browser's "User shaders" card: a drop-zone for installing
 * by drag-and-drop plus an Open Folder action, with the explicit import sources
 * as buttons. View-mode aware. Snapping view imports layout JSON and offers
 * the layout import sources of the host, Tiling view imports Luau algorithms, and
 * Scrolling Templates view imports template JSON.
 *
 * The drop-zone imports the dropped file directly via the library part; the
 * dialog-backed sources (file pickers) are surfaced as signals the page wires to
 * its FileDialogs.
 */
// Deliberately a plain SettingsCard rather than an ImportDropCard, which the
// shader browser and the sets pages share. ImportDropCard drives its result
// banner from an importFn that RETURNS whether the import worked, and
// importLayout is fire-and-forget: it reports through the page's
// layoutOperationFailed toast instead. Its Import affordance is also a menu
// (layout file, and the config and file of each import source of the host),
// not a single button. Reshaping
// either side to fit would cost more than the duplication saves.
SettingsCard {
    id: root

    // 0 = Snapping Layouts, 1 = Auto Tile Algorithms, 2 = Scrolling Templates.
    // Required, matching LayoutBrowserPage: a silent default would hand a
    // forgetful future host the snapping strings and the import menu.
    required property int viewMode
    /// The LayoutLibrary part of the page: the imports and the import sources.
    required property QtObject library

    signal requestImportLayout
    /// The user asked for the config import of the import source @p sourceId.
    signal requestImportFromConfig(string sourceId)
    /// The user asked for a file of the import source @p source (a map of
    /// LayoutLibrary.layoutImportSources()).
    signal requestImportSourceFile(var source)
    signal requestOpenLayoutsFolder
    signal requestImportAlgorithm
    signal requestOpenAlgorithmsFolder
    signal requestImportTemplate
    signal requestOpenTemplatesFolder

    readonly property bool _snapping: viewMode === 0
    readonly property bool _templates: viewMode === 2

    Layout.fillWidth: true
    headerText: _templates ? PlacementI18n.i18n("User templates") : (_snapping ? PlacementI18n.i18n("User layouts") : PlacementI18n.i18n("User algorithms"))
    searchAnchor: "manageLayouts"
    collapsible: true

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.largeSpacing
            text: root._templates ? PlacementI18n.i18n("Drop a template file here to import it, or use the buttons below. Your templates live under your data directory.") : (root._snapping ? PlacementI18n.i18n("Drop a layout file here to import it, or use the buttons below. User layouts live under your data directory.") : PlacementI18n.i18n("Drop a Luau algorithm file here to import it, or use the buttons below. User algorithms live under your data directory."))
            wrapMode: Text.WordWrap
            color: Kirigami.Theme.disabledTextColor
        }

        FileDropZone {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.largeSpacing
            idleText: root._templates ? PlacementI18n.i18n("Drop a template file here") : (root._snapping ? PlacementI18n.i18n("Drop a layout file here") : PlacementI18n.i18n("Drop an algorithm file here"))
            hoverText: root._templates ? PlacementI18n.i18n("Release to import template") : (root._snapping ? PlacementI18n.i18n("Release to import layout") : PlacementI18n.i18n("Release to import algorithm"))
            onFileDropped: function (url) {
                var path = FileUrl.toLocalFile(url);
                if (root._templates) {
                    // Fire-and-forget like importLayout: failures toast
                    // through layoutOperationFailed, success rebuilds via
                    // the scrollingTemplatesChanged refresh.
                    root.library.importTemplate(path);
                } else if (root._snapping) {
                    // importLayout is fire-and-forget: success → layoutsChanged
                    // rebuild, failure → layoutOperationFailed toast (both
                    // handled by the page, matching the import-dialog path).
                    root.library.importLayout(path);
                } else {
                    // Success only, matching the import dialog: a failure
                    // toasts through algorithmOperationFailed, which carries
                    // the reason a dropped file was refused.
                    if (root.library.importAlgorithm(path))
                        PlacementWindow.showToast(root, PlacementI18n.i18n("Algorithm imported"));
                }
            }
        }

        // Explicit sources + Open Folder.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.largeSpacing
            spacing: Kirigami.Units.smallSpacing

            // Snapping: Import menu (layout file and the import sources of the host).
            Button {
                visible: root._snapping
                text: PlacementI18n.i18n("Import")
                icon.name: "document-import"
                onClicked: importMenu.popup()

                Menu {
                    id: importMenu

                    objectName: "layoutImportMenu"

                    // layoutImportConfigAvailable() is a non-reactive
                    // Q_INVOKABLE, so a plain `enabled:` binding samples it
                    // once at creation. Read the sources and their state again
                    // each time the menu opens, mirroring LayoutFilterBar's
                    // _refreshHasPriorityOrder.
                    property var _sources: []
                    property var _configAvailable: ({})

                    onAboutToShow: {
                        const sources = root.library.layoutImportSources();
                        const available = {};
                        for (const source of sources)
                            available[source.id] = root.library.layoutImportConfigAvailable(source.id);
                        importMenu._configAvailable = available;
                        importMenu._sources = sources;
                    }

                    MenuItem {
                        text: PlacementI18n.i18n("Import Layout File…")
                        icon.name: "document-open"
                        onTriggered: root.requestImportLayout()
                    }

                    MenuSeparator {
                        visible: importMenu._sources.length > 0
                    }

                    function _take(item) {
                        for (let i = 0; i < importMenu.count; ++i) {
                            if (importMenu.itemAt(i) === item) {
                                importMenu.takeItem(i);
                                return;
                            }
                        }
                    }

                    // The items of each source, in the order of the sources:
                    // the config import, then the file import, when the
                    // source has them. A new list of sources rebuilds every
                    // item in model order, so appending keeps the pairs
                    // together.
                    Instantiator {
                        model: importMenu._sources

                        delegate: QtObject {
                            required property var modelData

                            readonly property MenuItem configItem: MenuItem {
                                text: modelData.importLabel
                                icon.name: "document-import"
                                enabled: importMenu._configAvailable[modelData.id] === true
                                onTriggered: root.requestImportFromConfig(modelData.id)
                            }
                            readonly property MenuItem fileItem: MenuItem {
                                text: modelData.fileLabel
                                icon.name: "document-open-folder"
                                onTriggered: root.requestImportSourceFile(modelData)
                            }
                        }

                        onObjectAdded: (index, object) => {
                            if (object.modelData.importLabel.length > 0)
                                importMenu.addItem(object.configItem);
                            if (object.modelData.fileLabel.length > 0)
                                importMenu.addItem(object.fileItem);
                        }
                        onObjectRemoved: (index, object) => {
                            importMenu._take(object.configItem);
                            importMenu._take(object.fileItem);
                        }
                    }
                }
            }

            // Tiling: single algorithm import (no import sources).
            Button {
                visible: !root._snapping && !root._templates
                text: PlacementI18n.i18n("Import")
                icon.name: "document-import"
                onClicked: root.requestImportAlgorithm()
            }

            // Templates: single JSON import.
            Button {
                visible: root._templates
                text: PlacementI18n.i18n("Import")
                icon.name: "document-import"
                onClicked: root.requestImportTemplate()
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                text: PlacementI18n.i18n("Open Folder")
                icon.name: "folder-open"
                flat: true
                Accessible.name: root._templates ? PlacementI18n.i18n("Open user templates directory") : (root._snapping ? PlacementI18n.i18n("Open user layouts directory") : PlacementI18n.i18n("Open user algorithms directory"))
                onClicked: {
                    if (root._templates)
                        root.requestOpenTemplatesFolder();
                    else if (root._snapping)
                        root.requestOpenLayoutsFolder();
                    else
                        root.requestOpenAlgorithmsFolder();
                }
            }
        }
    }
}
