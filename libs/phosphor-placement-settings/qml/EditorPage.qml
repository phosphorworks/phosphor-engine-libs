// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Layout editor settings: keyboard shortcuts, snapping, fill on drop, and
// background opacity.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject shortcuts: root.controller && root.controller.parts ? root.controller.parts.shortcuts : null
    readonly property QtObject _values: root.controller ? root.controller.values : null

    property int _rev: 0
    property string _shortcutError: ""

    signal _cancelShortcutCaptures

    readonly property var _editorShortcutEntries: [
        {
            "anchor": "editorDuplicateShortcut",
            "title": PlacementI18n.i18n("Duplicate zone")
        },
        {
            "anchor": "editorSplitHorizontalShortcut",
            "title": PlacementI18n.i18n("Split horizontally")
        },
        {
            "anchor": "editorSplitVerticalShortcut",
            "title": PlacementI18n.i18n("Split vertically")
        },
        {
            "anchor": "editorFillShortcut",
            "title": PlacementI18n.i18n("Fill space")
        }
    ]

    readonly property var _modifierOptions: [
        {
            "text": PlacementI18n.i18nc("@item:inlistbox no modifier key selected", "None"),
            "value": 0
        },
        {
            "text": PlacementI18n.i18n("Shift"),
            "value": (1 << 25)
        },
        {
            "text": PlacementI18n.i18n("Ctrl"),
            "value": (1 << 26)
        },
        {
            "text": PlacementI18n.i18n("Alt"),
            "value": (1 << 27)
        },
        {
            "text": PlacementI18n.i18n("Meta"),
            "value": (1 << 28)
        }
    ]

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _meta(anchor: string): var {
        return root.controller ? root.controller.meta(anchor) : ({});
    }

    function _boolValue(anchor: string): bool {
        void root._rev;
        return root._values ? Boolean(root._values[anchor]) : false;
    }

    function _intValue(anchor: string): int {
        void root._rev;
        return root._values ? Math.round(Number(root._values[anchor] ?? 0)) : 0;
    }

    function _stringValue(anchor: string): string {
        void root._rev;
        return root._values ? String(root._values[anchor] ?? "") : "";
    }

    function _percentValue(anchor: string): int {
        void root._rev;
        if (!root._values)
            return 0;
        return Math.round(Number(root._values[anchor] ?? 0) * 100);
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root.controller || !root._values)
            return false;
        const meta = root.controller.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _setValue(anchor: string, value): void {
        if (root._values)
            root._values[anchor] = value;
    }

    function _reset(anchor: string): void {
        if (root.controller)
            root.controller.resetAnchors([anchor]);
    }

    function _modifierIndex(value: int): int {
        for (let i = 0; i < root._modifierOptions.length; ++i) {
            if (root._modifierOptions[i].value === value)
                return i;
        }
        return 0;
    }

    function _applyEditorShortcut(fieldItem, anchor: string, rawSeq: string): void {
        const previous = root._stringValue(anchor);
        if (rawSeq === "") {
            root._shortcutError = PlacementI18n.i18n("Editor shortcuts cannot be cleared.");
            if (fieldItem)
                fieldItem.sequence = previous;
            return;
        }
        const canon = root.shortcuts ? root.shortcuts.canonical(rawSeq) : rawSeq.trim();
        if (canon === "") {
            root._shortcutError = PlacementI18n.i18n("That key cannot be used in a shortcut.");
            if (fieldItem)
                fieldItem.sequence = previous;
            return;
        }
        for (let i = 0; i < root._editorShortcutEntries.length; ++i) {
            const other = root._editorShortcutEntries[i];
            if (other.anchor === anchor)
                continue;
            const otherSeq = root._stringValue(other.anchor);
            const otherCanon = root.shortcuts ? root.shortcuts.canonical(otherSeq) : otherSeq.trim();
            if (otherCanon === canon) {
                root._shortcutError = PlacementI18n.i18n("%1 is already used by %2.", canon, other.title);
                if (fieldItem)
                    fieldItem.sequence = previous;
                return;
            }
        }
        root._shortcutError = "";
        root._setValue(anchor, canon);
        if (fieldItem)
            fieldItem.sequence = canon;
    }

    Connections {
        target: root.controller

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    component EditorShortcutRow: SettingRow {
        id: shortcutRow

        required property string anchor
        readonly property string searchAnchor: shortcutRow.anchor
        readonly property string currentSeq: root._stringValue(shortcutRow.anchor)

        objectName: "row_" + shortcutRow.anchor
        modified: root._isModified(shortcutRow.anchor)
        onReset: {
            shortcutField.capturing = false;
            root._shortcutError = "";
            root._reset(shortcutRow.anchor);
        }

        Component.onCompleted: scroller.registerSearchAnchor(shortcutRow.searchAnchor, shortcutRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(shortcutRow.searchAnchor, shortcutRow)

        Connections {
            target: root

            function on_CancelShortcutCaptures() {
                shortcutField.capturing = false;
            }
        }

        ShortcutField {
            id: shortcutField

            property bool _heldBlock: false

            objectName: "shortcut_" + shortcutRow.anchor
            label: shortcutRow.text
            Keys.onShortcutOverride: event => {
                if (capturing)
                    event.accepted = true;
            }
            onVisibleChanged: {
                if (!visible && capturing)
                    capturing = false;
            }
            onCapturingChanged: {
                if (capturing)
                    root._shortcutError = "";
                if (capturing && root.shortcuts && root.shortcuts.canBlock() && !_heldBlock) {
                    _heldBlock = root.shortcuts.setBlocked(true);
                } else if (!capturing && _heldBlock) {
                    _heldBlock = false;
                    if (root.shortcuts)
                        root.shortcuts.setBlocked(false);
                }
            }
            Component.onDestruction: {
                if (_heldBlock && root.shortcuts) {
                    _heldBlock = false;
                    root.shortcuts.setBlocked(false);
                }
            }
            onCaptured: seq => root._applyEditorShortcut(shortcutField, shortcutRow.anchor, seq)

            Binding {
                target: shortcutField
                property: "sequence"
                value: shortcutRow.currentSeq
                when: !shortcutField.capturing
                restoreMode: Binding.RestoreNone
            }
        }
    }

    component EditorPercentRow: SettingRow {
        id: percentRow

        required property string anchor
        readonly property string searchAnchor: percentRow.anchor
        readonly property var meta: root._meta(percentRow.anchor)

        objectName: "row_" + percentRow.anchor
        modified: root._isModified(percentRow.anchor)
        onReset: root._reset(percentRow.anchor)

        Component.onCompleted: scroller.registerSearchAnchor(percentRow.searchAnchor, percentRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(percentRow.searchAnchor, percentRow)

        Style.Slider {
            id: percentSlider

            objectName: "slider_" + percentRow.anchor
            from: Math.round(Number(percentRow.meta.minimum ?? 0) * 100)
            to: Math.round(Number(percentRow.meta.maximum ?? 1) * 100)
            stepSize: 1
            decimals: 0
            suffix: PlacementI18n.i18nc("percent unit", "%")
            Accessible.name: percentRow.text
            onMoved: root._setValue(percentRow.anchor, Math.round(value) / 100)

            Binding {
                target: percentSlider
                property: "value"
                value: root._percentValue(percentRow.anchor)
                when: !percentSlider.pressed
                restoreMode: Binding.RestoreNone
            }
        }
    }

    component EditorModifierRow: SettingRow {
        id: modifierRow

        required property string anchor
        readonly property string searchAnchor: modifierRow.anchor

        objectName: "row_" + modifierRow.anchor
        modified: root._isModified(modifierRow.anchor)
        onReset: root._reset(modifierRow.anchor)

        Component.onCompleted: scroller.registerSearchAnchor(modifierRow.searchAnchor, modifierRow)
        Component.onDestruction: scroller.unregisterSearchAnchor(modifierRow.searchAnchor, modifierRow)

        Style.ComboBox {
            id: modifierCombo

            objectName: "combo_" + modifierRow.anchor
            width: 160
            model: root._modifierOptions.map(o => o.text)
            Accessible.name: modifierRow.text
            onModelChanged: {
                if (!popup.visible && count > 0)
                    currentIndex = root._modifierIndex(root._intValue(modifierRow.anchor));
            }
            onActivated: idx => {
                if (idx >= 0 && idx < root._modifierOptions.length)
                    root._setValue(modifierRow.anchor, root._modifierOptions[idx].value);
            }

            Binding {
                target: modifierCombo
                property: "currentIndex"
                value: root._modifierIndex(root._intValue(modifierRow.anchor))
                when: !modifierCombo.popup.visible
                restoreMode: Binding.RestoreNone
            }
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

            // ── Keyboard Shortcuts ───────────────────────────────────────
            SettingSection {
                id: shortcutsSection

                readonly property string searchAnchor: "editorShortcuts"

                objectName: "sectionEditorShortcuts"
                text: PlacementI18n.i18n("Keyboard shortcuts")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, shortcutsSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, shortcutsSection)

                InlineMessage {
                    objectName: "editorShortcutError"
                    width: parent.width
                    visible: root._shortcutError !== ""
                    kind: "warning"
                    text: root._shortcutError
                    dismissable: true
                    onDismissed: root._shortcutError = ""
                }

                SettingGroup {
                    width: parent.width

                    EditorShortcutRow {
                        anchor: "editorDuplicateShortcut"
                        text: PlacementI18n.i18n("Duplicate zone")
                    }

                    EditorShortcutRow {
                        anchor: "editorSplitHorizontalShortcut"
                        text: PlacementI18n.i18n("Split horizontally")
                    }

                    EditorShortcutRow {
                        anchor: "editorSplitVerticalShortcut"
                        text: PlacementI18n.i18n("Split vertically")
                    }

                    EditorShortcutRow {
                        anchor: "editorFillShortcut"
                        text: PlacementI18n.i18n("Fill space")
                    }

                    SettingRow {
                        id: resetShortcutsRow

                        readonly property string searchAnchor: "editorResetShortcuts"

                        objectName: "rowEditorResetShortcuts"
                        text: PlacementI18n.i18n("Reset shortcuts")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, resetShortcutsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, resetShortcutsRow)

                        Style.Button {
                            objectName: "editorResetShortcutsButton"
                            text: PlacementI18n.i18n("Reset to defaults")
                            Accessible.name: PlacementI18n.i18n("Reset editor shortcuts to defaults")
                            onClicked: {
                                root._cancelShortcutCaptures();
                                root._shortcutError = "";
                                if (root.controller)
                                    root.controller.resetSection("editorShortcuts");
                            }
                        }
                    }
                }
            }

            // ── Snapping ─────────────────────────────────────────────────
            SettingSection {
                id: snappingSection

                readonly property string searchAnchor: "editorSnapping"

                objectName: "sectionEditorSnapping"
                text: PlacementI18n.i18n("Snapping")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, snappingSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, snappingSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: gridSnappingRow

                        readonly property string anchor: "editorGridSnapping"
                        readonly property string searchAnchor: anchor

                        objectName: "row_editorGridSnapping"
                        text: PlacementI18n.i18n("Grid snapping")
                        modified: root._isModified(anchor)
                        onReset: root._reset(anchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, gridSnappingRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, gridSnappingRow)

                        Style.Switch {
                            id: gridSnappingSwitch

                            objectName: "switch_editorGridSnapping"
                            Accessible.name: PlacementI18n.i18n("Enable grid snapping")
                            onToggled: root._setValue(gridSnappingRow.anchor, checked)

                            Binding {
                                target: gridSnappingSwitch
                                property: "checked"
                                value: root._boolValue(gridSnappingRow.anchor)
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: edgeSnappingRow

                        readonly property string anchor: "editorEdgeSnapping"
                        readonly property string searchAnchor: anchor

                        objectName: "row_editorEdgeSnapping"
                        text: PlacementI18n.i18n("Snap to zone edges")
                        modified: root._isModified(anchor)
                        onReset: root._reset(anchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, edgeSnappingRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, edgeSnappingRow)

                        Style.Switch {
                            id: edgeSnappingSwitch

                            objectName: "switch_editorEdgeSnapping"
                            Accessible.name: PlacementI18n.i18n("Snap to zone edges")
                            onToggled: root._setValue(edgeSnappingRow.anchor, checked)

                            Binding {
                                target: edgeSnappingSwitch
                                property: "checked"
                                value: root._boolValue(edgeSnappingRow.anchor)
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    EditorPercentRow {
                        anchor: "editorSnapIntervalX"
                        text: PlacementI18n.i18n("Horizontal step")
                    }

                    EditorPercentRow {
                        anchor: "editorSnapIntervalY"
                        text: PlacementI18n.i18n("Vertical step")
                    }

                    EditorModifierRow {
                        anchor: "editorSnapOverrideModifier"
                        text: PlacementI18n.i18n("Key to bypass snapping")
                    }
                }
            }

            // ── Fill on Drop ─────────────────────────────────────────────
            SettingSection {
                id: fillOnDropSection

                readonly property string searchAnchor: "editorFillOnDrop"

                objectName: "sectionEditorFillOnDrop"
                text: PlacementI18n.i18n("Fill free space on drop")
                active: root._values ? Boolean(root._values.editorFillOnDrop) : false

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, fillOnDropSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, fillOnDropSection)

                trailing: Style.Switch {
                    id: fillOnDropSwitch

                    objectName: "switch_editorFillOnDrop"
                    Accessible.name: PlacementI18n.i18n("Fill free space on drop")
                    onToggled: {
                        if (root.controller && root.controller.values)
                            root.controller.values.editorFillOnDrop = checked;
                    }

                    Binding {
                        target: fillOnDropSwitch
                        property: "checked"
                        value: root.controller && root.controller.values ? Boolean(root.controller.values.editorFillOnDrop) : false
                        restoreMode: Binding.RestoreNone
                    }
                }

                SettingGroup {
                    width: parent.width

                    EditorModifierRow {
                        anchor: "editorFillOnDropModifier"
                        text: PlacementI18n.i18n("Key to fill free space")
                    }
                }
            }

            // ── Appearance ───────────────────────────────────────────────
            SettingSection {
                id: appearanceSection

                readonly property string searchAnchor: "editorAppearance"

                objectName: "sectionEditorAppearance"
                text: PlacementI18n.i18n("Appearance")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, appearanceSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, appearanceSection)

                SettingGroup {
                    width: parent.width

                    EditorPercentRow {
                        anchor: "editorBackgroundOpacity"
                        text: PlacementI18n.i18n("Background opacity")
                    }
                }
            }
        }
    }
}
