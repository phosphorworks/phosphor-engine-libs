// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import "../../js/SearchAnchorHelpers.js" as SearchAnchors
import org.phosphor.placementsettings

// Quick layout slots section: assigns layouts, algorithms, or scrolling
// templates to the nine Meta+Alt+digit quick-layout keyboard shortcuts.
SettingSection {
    id: root

    required property QtObject quickSlots
    readonly property int viewMode: quickSlots ? quickSlots.mode : 0
    property int slotRevision: 0
    property string searchAnchor: "quickShortcuts"
    property bool collapsible: true
    property bool expanded: true

    function setSlot(slotNumber: int, value: string): void {
        if (!root.quickSlots)
            return;
        if (root.quickSlots.layoutId(slotNumber) === value)
            return;
        root.quickSlots.setLayoutId(slotNumber, value);
    }

    function _shortcutParts(shortcut: string): var {
        const trimmed = shortcut.trim();
        if (trimmed === "")
            return [];
        return trimmed.split("+").map(s => s.trim()).filter(s => s.length > 0);
    }

    objectName: "quickLayoutSlotsCard"
    width: parent ? parent.width : 0
    text: root.viewMode === 2 ? PlacementI18n.i18n("Scrolling quick shortcuts") : (root.viewMode === 1 ? PlacementI18n.i18n("Tiling quick shortcuts") : PlacementI18n.i18n("Snapping quick shortcuts"))

    onVisibleChanged: {
        if (visible)
            root.slotRevision = root.slotRevision + 1;
    }

    Component.onCompleted: Qt.callLater(function () {
        if (typeof root === "undefined" || !root)
            return;
        const pg = SearchAnchors.pageFor(root);
        if (pg)
            pg.registerSearchAnchor(root.searchAnchor, root);
    })
    Component.onDestruction: {
        const pg = SearchAnchors.pageFor(root);
        if (pg)
            pg.unregisterSearchAnchor(root.searchAnchor, root);
    }

    Connections {
        target: root.quickSlots

        function onSlotsChanged() {
            if (!root.visible)
                return;
            root.slotRevision = root.slotRevision + 1;
        }
    }

    trailing: IconButton {
        objectName: "quickSlotsToggleButton"
        visible: root.collapsible
        iconName: root.expanded ? "chevronDown" : "chevronRight"
        text: root.expanded ? PlacementI18n.i18n("Collapse") : PlacementI18n.i18n("Expand")
        onClicked: root.expanded = !root.expanded
    }

    SettingGroup {
        width: parent.width
        visible: !root.collapsible || root.expanded

        Repeater {
            model: 9

            SettingRow {
                id: slotRow

                required property int index
                readonly property int slotNumber: slotRow.index + 1
                readonly property string currentLayoutId: {
                    void root.slotRevision;
                    return root.quickSlots ? String(root.quickSlots.layoutId(slotRow.slotNumber) || "") : "";
                }
                readonly property string shortcutText: {
                    void root.slotRevision;
                    return root.quickSlots ? String(root.quickSlots.shortcut(slotRow.slotNumber) || "") : "";
                }
                readonly property var shortcutKeys: root._shortcutParts(slotRow.shortcutText)

                objectName: "quickSlotRow_" + slotRow.slotNumber
                text: root.viewMode === 2 ? PlacementI18n.i18n("Quick scrolling %1", slotRow.slotNumber) : (root.viewMode === 1 ? PlacementI18n.i18n("Quick tiling %1", slotRow.slotNumber) : PlacementI18n.i18n("Quick snapping %1", slotRow.slotNumber))
                Accessible.description: slotRow.shortcutText !== "" ? PlacementI18n.i18nc("%1 is a keyboard shortcut such as Meta+Alt+1", "Shortcut %1, used on monitors in this mode", slotRow.shortcutText) : PlacementI18n.i18n("No shortcut assigned")

                Row {
                    spacing: Metrics.space8

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: slotRow.shortcutKeys.length > 0
                        spacing: Metrics.space4

                        Repeater {
                            model: slotRow.shortcutKeys

                            Keycap {
                                required property string modelData

                                text: modelData
                            }
                        }
                    }

                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: slotRow.shortcutKeys.length === 0
                        text: PlacementI18n.i18n("No shortcut")
                        textFormat: Text.PlainText
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textCaption
                        font.weight: Metrics.weightBody
                    }

                    LayoutComboBox {
                        id: slotLayoutCombo

                        objectName: "quickSlotCombo_" + slotRow.slotNumber
                        anchors.verticalCenter: parent.verticalCenter
                        width: 220
                        appSettings: root.quickSlots
                        noneText: PlacementI18n.i18nc("the explicit no-layout choice", "None")
                        showPreview: true
                        layoutFilter: root.viewMode === 2 ? 2 : (root.viewMode === 1 ? 1 : 0)
                        resolvedDefaultId: ""
                        Accessible.name: root.viewMode === 2 ? PlacementI18n.i18n("Scrolling template for quick shortcut %1", slotRow.slotNumber) : (root.viewMode === 1 ? PlacementI18n.i18n("Tiling algorithm for quick shortcut %1", slotRow.slotNumber) : PlacementI18n.i18n("Zone layout for quick shortcut %1", slotRow.slotNumber))
                        currentLayoutId: slotRow.currentLayoutId
                        // A slot can have a layout that is no longer installed. It shows the id.
                        displayText: currentIndex >= 0 ? currentText : slotRow.currentLayoutId.replace(/^autotile:/, "")
                        onActivated: idx => {
                            const entry = model[idx];
                            root.setSlot(slotRow.slotNumber, entry ? String(entry.value || "") : "");
                        }
                    }

                    IconButton {
                        id: clearButton

                        objectName: "quickSlotClearButton_" + slotRow.slotNumber
                        anchors.verticalCenter: parent.verticalCenter
                        iconName: "close"
                        enabled: slotLayoutCombo.currentLayoutId !== ""
                        text: root.viewMode === 2 ? PlacementI18n.i18n("Clear template for quick shortcut %1", slotRow.slotNumber) : PlacementI18n.i18n("Clear layout for quick shortcut %1", slotRow.slotNumber)
                        onClicked: {
                            root.setSlot(slotRow.slotNumber, "");
                            slotLayoutCombo.clearSelection();
                            slotLayoutCombo.forceActiveFocus(Qt.TabFocusReason);
                        }

                        Style.ToolTip {
                            delay: 500
                            visible: clearButton.hovered
                            text: root.viewMode === 2 ? PlacementI18n.i18n("Clear template") : PlacementI18n.i18n("Clear layout")
                        }
                    }
                }
            }
        }
    }
}
