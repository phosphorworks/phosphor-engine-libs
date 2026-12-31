// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma ComponentBehavior: Bound

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Scrolling > Quick Shortcuts: assign scrolling templates to the nine
// Meta+Alt+digit quick-layout slots.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject quickSlots: root.controller && root.controller.parts ? root.controller.parts.quickLayoutSlots : null
    property int _slotRevision: 0

    readonly property var _templateOptions: {
        const items = [
            {
                "text": PlacementI18n.i18nc("the explicit no-layout choice", "None"),
                "value": ""
            }
        ];
        const raw = root.quickSlots && root.quickSlots.layouts ? root.quickSlots.layouts : [];
        const templates = [];
        for (let i = 0; i < raw.length; ++i) {
            const layout = raw[i];
            if (!layout)
                continue;
            const cat = root._layoutCategory(layout);
            if (cat !== 2)
                continue;
            templates.push({
                "text": String(layout.displayName || layout.name || layout.id || ""),
                "value": String(layout.id || "")
            });
        }
        templates.sort(function (a, b) {
            return a.text.localeCompare(b.text, undefined, {
                "sensitivity": "base"
            });
        });
        for (let j = 0; j < templates.length; ++j)
            items.push(templates[j]);
        return items;
    }

    onVisibleChanged: {
        if (visible)
            root._slotRevision = root._slotRevision + 1;
    }

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _layoutCategory(layout: var): int {
        if (!layout)
            return -1;
        if (layout.isScrollingTemplate === true)
            return 2;
        if (layout.category !== undefined)
            return Number(layout.category);
        if (layout.isAutotile === true)
            return 1;
        if (layout.isAutotile === false)
            return 0;
        return 0;
    }

    function _optionIndexForId(layoutId: string): int {
        if (!layoutId || layoutId === "")
            return 0;
        for (let i = 0; i < root._templateOptions.length; ++i) {
            if (root._templateOptions[i].value === layoutId)
                return i;
        }
        return -1;
    }

    function _setSlot(slotNumber: int, value: string): void {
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

    Connections {
        target: root.quickSlots

        function onSlotsChanged(): void {
            if (!root.visible)
                return;
            root._slotRevision = root._slotRevision + 1;
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            InlineMessage {
                width: parent.width
                kind: "info"
                text: PlacementI18n.i18n("Assign scrolling templates to keyboard shortcuts for quick switching.")
            }

            SettingSection {
                id: quickShortcutsSection

                readonly property string searchAnchor: "quickShortcuts"

                objectName: "sectionQuickShortcuts"
                text: PlacementI18n.i18n("Scrolling quick shortcuts")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, quickShortcutsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, quickShortcutsSection)

                SettingGroup {
                    width: parent.width

                    Repeater {
                        model: 9

                        SettingRow {
                            id: slotRow

                            required property int index
                            readonly property int slotNumber: slotRow.index + 1
                            readonly property string currentLayoutId: {
                                void root._slotRevision;
                                return root.quickSlots ? String(root.quickSlots.layoutId(slotRow.slotNumber) || "") : "";
                            }
                            readonly property string shortcutText: {
                                void root._slotRevision;
                                return root.quickSlots ? String(root.quickSlots.shortcut(slotRow.slotNumber) || "") : "";
                            }
                            readonly property var shortcutKeys: root._shortcutParts(slotRow.shortcutText)

                            objectName: "quickSlotRow_" + slotRow.slotNumber
                            text: PlacementI18n.i18n("Quick scrolling %1", slotRow.slotNumber)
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

                                Style.ComboBox {
                                    id: slotCombo

                                    objectName: "quickSlotCombo_" + slotRow.slotNumber
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 220
                                    model: root._templateOptions.map(o => o.text)
                                    Accessible.name: PlacementI18n.i18n("Scrolling template for quick shortcut %1", slotRow.slotNumber)
                                    displayText: slotCombo.currentIndex >= 0 ? slotCombo.currentText : (slotRow.currentLayoutId !== "" ? slotRow.currentLayoutId : PlacementI18n.i18nc("the explicit no-layout choice", "None"))
                                    onModelChanged: {
                                        if (!popup.visible && count > 0)
                                            currentIndex = root._optionIndexForId(slotRow.currentLayoutId);
                                    }
                                    onActivated: idx => {
                                        const entry = idx >= 0 && idx < root._templateOptions.length ? root._templateOptions[idx] : null;
                                        root._setSlot(slotRow.slotNumber, entry ? String(entry.value || "") : "");
                                    }

                                    Binding {
                                        target: slotCombo
                                        property: "currentIndex"
                                        value: root._optionIndexForId(slotRow.currentLayoutId)
                                        when: !slotCombo.popup.visible
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: slotCombo.popup
                                        property: "width"
                                        value: Math.max(slotCombo.width, 260)
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: slotCombo.popup
                                        property: "x"
                                        value: slotCombo.width - slotCombo.popup.width
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: slotCombo.popup
                                        property: "leftMargin"
                                        value: Metrics.space8
                                        restoreMode: Binding.RestoreNone
                                    }

                                    Binding {
                                        target: slotCombo.popup
                                        property: "rightMargin"
                                        value: Metrics.space8
                                        restoreMode: Binding.RestoreNone
                                    }
                                }

                                IconButton {
                                    objectName: "quickSlotClearButton_" + slotRow.slotNumber
                                    anchors.verticalCenter: parent.verticalCenter
                                    iconName: "close"
                                    enabled: slotRow.currentLayoutId !== ""
                                    text: PlacementI18n.i18n("Clear template for quick shortcut %1", slotRow.slotNumber)
                                    onClicked: {
                                        root._setSlot(slotRow.slotNumber, "");
                                        slotCombo.forceActiveFocus(Qt.TabFocusReason);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
