// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Import and open-folder section for the per-mode library pages.
// View-mode aware: 0 = Snapping Layouts, 1 = Auto Tile Algorithms,
// 2 = Scrolling Templates.
SettingSection {
    id: root

    required property int viewMode
    required property QtObject library
    property string searchAnchor: "manageLayouts"
    property bool collapsible: true
    property bool expanded: true

    signal requestImportLayout
    signal requestImportFromConfig(string sourceId)
    signal requestImportSourceFile(var source)
    signal requestOpenLayoutsFolder
    signal requestImportAlgorithm
    signal requestOpenAlgorithmsFolder
    signal requestImportTemplate
    signal requestOpenTemplatesFolder

    readonly property bool _snapping: viewMode === 0
    readonly property bool _templates: viewMode === 2

    objectName: "layoutManageCard"
    width: parent ? parent.width : 0
    text: _templates ? PlacementI18n.i18n("User templates") : (_snapping ? PlacementI18n.i18n("User layouts") : PlacementI18n.i18n("User algorithms"))

    trailing: IconButton {
        objectName: "layoutManageToggleButton"
        visible: root.collapsible
        iconName: root.expanded ? "chevronDown" : "chevronRight"
        text: root.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
        onClicked: root.expanded = !root.expanded
    }

    Column {
        width: parent.width
        visible: !root.collapsible || root.expanded
        spacing: Metrics.gapLoose

        Text {
            width: parent.width
            text: root._templates ? PlacementI18n.i18n("Drop a template file here to import it, or use the buttons below. Your templates live under your data directory.") : (root._snapping ? PlacementI18n.i18n("Drop a layout file here to import it, or use the buttons below. User layouts live under your data directory.") : PlacementI18n.i18n("Drop a Luau algorithm file here to import it, or use the buttons below. User algorithms live under your data directory."))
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

            objectName: "layoutManageDropZone"
            width: parent.width
            iconName: "download"
            text: root._templates ? PlacementI18n.i18n("Drop a template file here") : (root._snapping ? PlacementI18n.i18n("Drop a layout file here") : PlacementI18n.i18n("Drop an algorithm file here"))
            onDropped: urls => {
                if (!urls || urls.length === 0)
                    return;
                const path = FileUrl.toLocalFile(urls[0]);
                if (root._templates) {
                    root.library.importTemplate(path);
                } else if (root._snapping) {
                    root.library.importLayout(path);
                } else {
                    if (root.library.importAlgorithm(path))
                        PlacementWindow.showToast(root, PlacementI18n.i18n("Algorithm imported"));
                }
            }

            Row {
                spacing: Metrics.gap

                PushButton {
                    id: snappingImportButton

                    objectName: "layoutImportMenuButton"
                    visible: root._snapping
                    text: PlacementI18n.i18n("Import")
                    icon.name: "download"
                    onClicked: importMenu.popup()

                    Style.Menu {
                        id: importMenu

                        objectName: "layoutImportMenu"
                        property var _sources: []
                        property var _configAvailable: ({})

                        margins: Metrics.space8
                        onVisibleChanged: PlacementWindow.holdHistoryInput(root, importMenu, visible)
                        Component.onDestruction: PlacementWindow.holdHistoryInput(root, importMenu, false)

                        function _take(item: var): void {
                            for (let i = 0; i < importMenu.count; ++i) {
                                if (importMenu.itemAt(i) === item) {
                                    importMenu.takeItem(i);
                                    return;
                                }
                            }
                        }

                        onAboutToShow: {
                            const sources = root.library.layoutImportSources();
                            const available = {};
                            for (let i = 0; i < sources.length; ++i)
                                available[sources[i].id] = root.library.layoutImportConfigAvailable(sources[i].id);
                            importMenu._configAvailable = available;
                            importMenu._sources = sources;
                        }

                        Style.MenuItem {
                            text: PlacementI18n.i18n("Import Layout File…")
                            iconName: "file"
                            onTriggered: root.requestImportLayout()
                        }

                        Style.MenuSeparator {
                            visible: importMenu._sources.length > 0
                            height: importMenu._sources.length > 0 ? implicitHeight : 0
                        }

                        Instantiator {
                            model: importMenu._sources

                            delegate: QtObject {
                                required property var modelData

                                readonly property Style.MenuItem configItem: Style.MenuItem {
                                    text: modelData.importLabel
                                    iconName: "download"
                                    enabled: importMenu._configAvailable[modelData.id] === true
                                    onTriggered: root.requestImportFromConfig(modelData.id)
                                }
                                readonly property Style.MenuItem fileItem: Style.MenuItem {
                                    text: modelData.fileLabel
                                    iconName: "folder"
                                    onTriggered: root.requestImportSourceFile(modelData)
                                }
                            }

                            onObjectAdded: function (index: int, object: var): void {
                                if (object.modelData.importLabel.length > 0)
                                    importMenu.addItem(object.configItem);
                                if (object.modelData.fileLabel.length > 0)
                                    importMenu.addItem(object.fileItem);
                            }
                            onObjectRemoved: function (index: int, object: var): void {
                                importMenu._take(object.configItem);
                                importMenu._take(object.fileItem);
                            }
                        }
                    }
                }

                PushButton {
                    objectName: "algorithmImportButton"
                    visible: !root._snapping && !root._templates
                    text: PlacementI18n.i18n("Import")
                    icon.name: "download"
                    onClicked: root.requestImportAlgorithm()
                }

                PushButton {
                    objectName: "templateImportButton"
                    visible: root._templates
                    text: PlacementI18n.i18n("Import")
                    icon.name: "download"
                    onClicked: root.requestImportTemplate()
                }

                PushButton {
                    objectName: "openLibraryFolderButton"
                    text: PlacementI18n.i18n("Open Folder")
                    icon.name: "folder"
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
}
