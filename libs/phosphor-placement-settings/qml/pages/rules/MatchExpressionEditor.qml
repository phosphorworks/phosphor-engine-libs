// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Recursive match-expression tree editor (the "WHEN" block).
 *
 * A match node is either a **leaf** `{ field, op, value }` or a **composite**
 * `{ all: [...] }` / `{ any: [...] }` / `{ none: [...] }`. This component
 * renders one node: a leaf delegates to MatchLeafEditor; a composite renders
 * a kind selector plus a child list, each child recursively a
 * MatchExpressionEditor.
 *
 * A leaf at the ROOT also gets Add condition / Add group buttons, which wrap
 * it into an `all` group holding the original condition plus the new one.
 *
 * Two-way: any edit emits `nodeEdited(updatedNode)`; the parent owns the tree.
 */
ColumnLayout {
    id: matchEditor

    /// The match node JSON: a leaf or a composite.
    required property var node
    /// The RuleController, threaded down for leaf field/operator lists.
    required property QtObject controller
    /// The page controller, threaded into MatchLeafEditor so picker-kind
    /// leaves (screen / activity) can populate their dropdowns.
    required property QtObject appSettings
    /// Cached `controller.matchFields()` from `RuleEditorBody`.
    required property var matchFieldOptions
    /// Widest operator label in pixels, measured once in RuleEditorBody.
    required property real widestOperatorTextWidth
    /// True when this node may be removed (the root cannot).
    property bool removable: false
    /// The whole rule's match.
    property var ruleMatch: matchEditor.node
    /// Nesting level of this node, 0 at the root.
    property int depth: 0
    /// `MatchExpression::kMaxParseDepth`.
    readonly property int _maxParseDepth: 32
    readonly property bool _canAddLeafHere: matchEditor.depth + 1 <= matchEditor._maxParseDepth
    readonly property bool _canAddGroup: matchEditor.depth + 2 <= matchEditor._maxParseDepth
    readonly property bool _isLeaf: Boolean(matchEditor.node && matchEditor.node.field !== undefined)
    readonly property string _compositeKind: {
        if (!matchEditor.node)
            return "all";

        if (matchEditor.node.any !== undefined)
            return "any";

        if (matchEditor.node.none !== undefined)
            return "none";

        return "all";
    }
    readonly property var _children: matchEditor.node ? (matchEditor.node[matchEditor._compositeKind] || []) : []
    readonly property bool _canAddCondition: matchEditor.matchFieldOptions ? matchEditor.matchFieldOptions.length > 0 : false
    readonly property var _conditionPickerItems: {
        const list = (matchEditor.matchFieldOptions || []).filter(o => o && o.wire);
        return list.map(o => ({
                    "id": String(o.wire),
                    "name": String(o.label || o.wire),
                    "category": String(o.category || ""),
                    "categoryOrder": (o.categoryOrder !== undefined && o.categoryOrder !== null && isFinite(Number(o.categoryOrder))) ? Number(o.categoryOrder) : Infinity,
                    "description": String(o.description || "")
                }));
    }
    property bool _pickerPromotesRoot: false

    signal nodeEdited(var updatedNode)
    signal removeRequested

    function _seededLeafForField(fieldWire: string): var {
        const list = matchEditor.matchFieldOptions || [];
        let entry;
        for (let i = 0; i < list.length; ++i) {
            if (list[i] && list[i].wire === fieldWire) {
                entry = list[i];
                break;
            }
        }
        const ops = entry !== undefined && matchEditor.controller ? matchEditor.controller.operatorsForField(entry.value) : [];
        const opWire = ops.length > 0 ? String(ops[0].wire || "") : "";
        const kind = entry !== undefined ? String(entry.valueKind || "string") : "string";
        const seedValue = kind === "bool" ? false : (kind === "number" ? 0 : "");
        return {
            "field": fieldWire,
            "op": opWire,
            "value": seedValue
        };
    }

    function _openAddConditionPicker(anchor: Item, promoteRoot: bool): void {
        if (addConditionPicker.visible && addConditionPicker.anchorItem === anchor) {
            addConditionPicker.close();
            return;
        }
        matchEditor._pickerPromotesRoot = promoteRoot;
        addConditionPicker.openAt(anchor);
    }

    function _emitChildren(kind: string, children: var): void {
        const next = {};
        next[kind] = children;
        matchEditor.nodeEdited(next);
    }

    function _replaceChild(index: int, updated: var): void {
        const children = matchEditor._children.slice();
        children[index] = updated;
        matchEditor._emitChildren(matchEditor._compositeKind, children);
    }

    function _removeChild(index: int): void {
        const children = matchEditor._children.slice();
        children.splice(index, 1);
        matchEditor._emitChildren(matchEditor._compositeKind, children);
    }

    function _blankLeaf(): var {
        return {
            "field": "",
            "op": "",
            "value": ""
        };
    }

    function _addLeafChild(leafObj: var): void {
        const children = matchEditor._children.slice();
        children.push(leafObj !== undefined ? leafObj : matchEditor._blankLeaf());
        matchEditor._emitChildren(matchEditor._compositeKind, children);
    }

    function _addGroupChild(): void {
        const children = matchEditor._children.slice();
        children.push({
            "all": []
        });
        matchEditor._emitChildren(matchEditor._compositeKind, children);
    }

    function _promoteRootToGroup(sibling: var): void {
        matchEditor.nodeEdited({
            "all": [matchEditor.node, sibling]
        });
    }

    function _changeKind(newKind: string): void {
        matchEditor._emitChildren(newKind, matchEditor._children);
    }

    function clearEditorFocus(): void {
        if (leafLoader.item) {
            if (typeof leafLoader.item.clearEditorFocus === "function")
                leafLoader.item.clearEditorFocus();
            else if (typeof leafLoader.item.clearSpinFocus === "function")
                leafLoader.item.clearSpinFocus();
        }
        if (compositeLoader.item && typeof compositeLoader.item.clearEditorFocus === "function")
            compositeLoader.item.clearEditorFocus();
    }

    spacing: Metrics.space8

    // ── Leaf node ──
    Loader {
        id: leafLoader

        Layout.fillWidth: true
        active: matchEditor._isLeaf
        visible: active

        sourceComponent: MatchLeafEditor {
            node: matchEditor.node
            controller: matchEditor.controller
            appSettings: matchEditor.appSettings
            fieldOptions: matchEditor.matchFieldOptions
            widestOperatorTextWidth: matchEditor.widestOperatorTextWidth
            ruleMatch: matchEditor.ruleMatch
            removable: matchEditor.removable
            onLeafChanged: updated => {
                matchEditor.nodeEdited(updated);
            }
            onRemoveRequested: matchEditor.removeRequested()
        }
    }

    // ── Leaf ROOT: the promote-to-group affordance ──
    Loader {
        Layout.fillWidth: true
        active: matchEditor._isLeaf && !matchEditor.removable
        visible: active

        sourceComponent: RowLayout {
            spacing: Metrics.space8

            Item {
                Layout.preferredWidth: Metrics.iconSmall
            }

            PushButton {
                id: promoteAddButton

                objectName: "promoteAddConditionButton"
                text: PlacementI18n.i18n("Add condition")
                icon.name: "plus"
                flat: true
                enabled: matchEditor._canAddCondition && matchEditor._canAddLeafHere
                Accessible.name: PlacementI18n.i18n("Add a second condition, grouping it with this one")
                onClicked: matchEditor._openAddConditionPicker(promoteAddButton, true)
            }

            PushButton {
                objectName: "promoteAddGroupButton"
                text: PlacementI18n.i18n("Add group")
                icon.name: "plus"
                flat: true
                enabled: matchEditor._canAddCondition && matchEditor._canAddGroup
                Accessible.name: PlacementI18n.i18n("Add a condition group alongside this condition")
                onClicked: matchEditor._promoteRootToGroup({
                    "all": []
                })
            }

            Item {
                Layout.fillWidth: true
            }
        }
    }

    // ── Composite node ──
    Loader {
        id: compositeLoader

        Layout.fillWidth: true
        active: !matchEditor._isLeaf
        visible: active

        sourceComponent: ColumnLayout {
            function clearEditorFocus(): void {
                for (let i = 0; i < childRepeater.count; ++i) {
                    const loader = childRepeater.itemAt(i);
                    if (loader && loader.item && typeof loader.item.clearEditorFocus === "function")
                        loader.item.clearEditorFocus();
                }
            }

            spacing: Metrics.space8

            RowLayout {
                Layout.fillWidth: true
                spacing: Metrics.space8

                Item {
                    Layout.preferredWidth: Metrics.iconSmall
                }

                Segmented {
                    id: kindSegmented

                    objectName: "matchGroupKindSegmented"
                    label: PlacementI18n.i18n("Conditions to match")
                    options: [
                        {
                            "value": "all",
                            "text": PlacementI18n.i18nc("composite match where every child must match", "All")
                        },
                        {
                            "value": "any",
                            "text": PlacementI18n.i18nc("composite match where at least one child must match", "Any")
                        },
                        {
                            "value": "none",
                            "text": PlacementI18n.i18nc("composite match where no child may match", "None")
                        }
                    ]
                    onPicked: pickedValue => {
                        const chosen = String(pickedValue || "all");
                        if (chosen !== matchEditor._compositeKind)
                            matchEditor._changeKind(chosen);
                    }

                    Binding {
                        target: kindSegmented
                        property: "value"
                        value: matchEditor._compositeKind
                        restoreMode: Binding.RestoreNone
                    }
                }

                Item {
                    Layout.fillWidth: true
                }

                IconButton {
                    id: removeGroupButton

                    objectName: "removeGroupButton"
                    visible: matchEditor.removable
                    iconName: "trash"
                    text: PlacementI18n.i18n("Remove this condition group")
                    onClicked: {
                        matchEditor.clearEditorFocus();
                        matchEditor.removeRequested();
                    }

                    Style.ToolTip {
                        text: PlacementI18n.i18n("Remove group")
                        visible: removeGroupButton.visible && (removeGroupButton.hovered || removeGroupButton.activeFocus)
                        delay: 500
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Metrics.space6
                spacing: Metrics.space12

                Rectangle {
                    Layout.fillHeight: true
                    Layout.preferredWidth: Metrics.lineWidth
                    color: Theme.line
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Metrics.space8

                    Repeater {
                        id: childRepeater

                        model: matchEditor._children.length

                        Loader {
                            id: childLoader

                            required property int index

                            Layout.fillWidth: true
                            Component.onCompleted: {
                                setSource("MatchExpressionEditor.qml", {
                                    "node": Qt.binding(function () {
                                        return matchEditor._children[childLoader.index];
                                    }),
                                    "controller": matchEditor.controller,
                                    "appSettings": matchEditor.appSettings,
                                    "matchFieldOptions": Qt.binding(function () {
                                        return matchEditor.matchFieldOptions;
                                    }),
                                    "widestOperatorTextWidth": Qt.binding(function () {
                                        return matchEditor.widestOperatorTextWidth;
                                    }),
                                    "ruleMatch": Qt.binding(function () {
                                        return matchEditor.ruleMatch;
                                    }),
                                    "removable": true,
                                    "depth": matchEditor.depth + 1
                                });
                            }

                            Connections {
                                function onNodeEdited(updated) {
                                    matchEditor._replaceChild(childLoader.index, updated);
                                }

                                function onRemoveRequested() {
                                    matchEditor._removeChild(childLoader.index);
                                }

                                target: childLoader.item
                            }
                        }
                    }

                    RowLayout {
                        spacing: Metrics.space8

                        PushButton {
                            id: groupAddConditionButton

                            objectName: "addConditionButton"
                            text: PlacementI18n.i18n("Add condition")
                            icon.name: "plus"
                            flat: true
                            enabled: matchEditor._canAddCondition && matchEditor._canAddLeafHere
                            Accessible.name: PlacementI18n.i18n("Add a condition to this group")
                            onClicked: matchEditor._openAddConditionPicker(groupAddConditionButton, false)
                        }

                        PushButton {
                            objectName: "addGroupButton"
                            text: PlacementI18n.i18n("Add group")
                            icon.name: "plus"
                            flat: true
                            enabled: matchEditor._canAddCondition && matchEditor._canAddGroup
                            Accessible.name: PlacementI18n.i18n("Add a nested condition group")
                            onClicked: matchEditor._addGroupChild()
                        }
                    }
                }
            }
        }
    }

    RuleVocabularyPicker {
        id: addConditionPicker

        objectName: "addConditionPicker"
        anchorItem: matchEditor
        items: matchEditor._conditionPickerItems
        searchPlaceholder: PlacementI18n.i18n("Search conditions")
        emptyText: PlacementI18n.i18n("No matching conditions")
        onPicked: fieldWire => {
            const seeded = matchEditor._seededLeafForField(fieldWire);
            if (matchEditor._pickerPromotesRoot)
                matchEditor._promoteRootToGroup(seeded);
            else
                matchEditor._addLeafChild(seeded);
        }
    }
}
