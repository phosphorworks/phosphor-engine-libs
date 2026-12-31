// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Drag- and keyboard-reorderable, variable-height list of RuleRow
 *        delegates.
 *
 * Preserves per-rule expansion state across model rebuilds, registers
 * `"rule:<id>"` search anchors with any enclosing `SettingsFlickable`, and
 * commits drag/keyboard/menu reorders through `controller.moveRule`.
 */
Item {
    id: root

    /// The rule entries, as `[{ ruleId, name, enabled, ... }, ...]`.
    required property var rules
    /// The RuleController. Supplies rule JSON for row expansion and owns
    /// `moveRule` for reorder commits.
    required property var controller
    required property var matchFieldOptions
    required property var actionTypeOptions
    property var appSettings: null
    property bool reorderingEnabled: true
    property bool showSectionBadge: false
    /// Optional explicit SettingsFlickable host for search-anchor registration.
    property var hostFlickable: null
    /// Horizontal padding forwarded to each RuleRow.
    property real rowPadding: Metrics.padCard

    /// Map of ruleId -> bool so expanded previews survive model rebuilds.
    property var _expandedIds: ({})
    /// Incremented whenever `rules` updates so expanded rows refresh in place.
    property int _rulesRev: 0
    property bool _destroying: false

    signal toggleRequested(string ruleId, bool enabled)
    signal editRequested(string ruleId)
    signal duplicateRequested(string ruleId)
    signal deleteRequested(string ruleId)

    /// Resolve the `beforeId` to hand `moveRule` for moving `list[from]` to
    /// slot `to`. `moveRule` inserts immediately BEFORE `beforeId` (empty = end).
    function beforeIdFor(list: var, from: int, to: int): string {
        if (from < to)
            return to + 1 < list.length ? list[to + 1].ruleId : "";
        return list[to].ruleId;
    }

    function _findAnchorHost(): var {
        if (root.hostFlickable && typeof root.hostFlickable.registerSearchAnchor === "function")
            return root.hostFlickable.searchAnchorsClosed === true ? null : root.hostFlickable;
        let p = root.parent;
        while (p) {
            if (typeof p.registerSearchAnchor === "function")
                return p.searchAnchorsClosed === true ? null : p;
            p = p.parent;
        }
        return null;
    }

    function _lastReorderableIndex(snapshot: var): int {
        let last = -1;
        for (let i = 0; i < snapshot.length; ++i) {
            if (snapshot[i] && snapshot[i].managed !== true)
                last = i;
        }
        return last;
    }

    function _focusRow(ruleId: string, focusKind: string): void {
        if (!root || root._destroying || root.Window.window === null)
            return;
        for (let i = 0; i < rowsRepeater.count; ++i) {
            const wrapper = rowsRepeater.itemAt(i);
            if (wrapper && wrapper._ruleId === ruleId) {
                if (focusKind === "header")
                    wrapper.focusHeader();
                else if (focusKind === "menu")
                    wrapper.focusMoreMenuButton();
                return;
            }
        }
    }

    function _moveRuleByDelta(ruleId: string, delta: int, focusKind: string): void {
        const snapshot = root.rules || [];
        if (!root.reorderingEnabled || !root.controller || !ruleId || delta === 0)
            return;
        let fromIndex = -1;
        for (let i = 0; i < snapshot.length; ++i) {
            if (snapshot[i] && String(snapshot[i].ruleId || "") === ruleId) {
                fromIndex = i;
                break;
            }
        }
        if (fromIndex < 0 || snapshot[fromIndex].managed === true)
            return;
        const maxIdx = root._lastReorderableIndex(snapshot);
        if (maxIdx <= 0)
            return;
        const toIndex = Math.max(0, Math.min(maxIdx, fromIndex + delta));
        if (toIndex === fromIndex)
            return;
        root.controller.moveRule(ruleId, root.beforeIdFor(snapshot, fromIndex, toIndex));
        if (focusKind === "header" || focusKind === "menu") {
            if (focusKind === "header")
                root._focusRow(ruleId, focusKind);
            Qt.callLater(function () {
                root._focusRow(ruleId, focusKind);
            });
        }
    }

    onRulesChanged: root._rulesRev = root._rulesRev + 1
    Component.onDestruction: root._destroying = true

    Layout.fillWidth: true
    Layout.preferredHeight: listColumn.implicitHeight
    implicitWidth: listColumn.implicitWidth
    implicitHeight: listColumn.implicitHeight

    Column {
        id: listColumn

        width: parent.width
        spacing: 0

        Repeater {
            id: rowsRepeater

            model: root.rules ? root.rules.length : 0

            delegate: Column {
                id: rowWrapper

                required property int index

                readonly property var _rule: (root.rules && rowWrapper.index < root.rules.length) ? root.rules[rowWrapper.index] : null
                readonly property string _ruleId: _rule ? String(_rule.ruleId || "") : ""
                readonly property bool _isManaged: Boolean(_rule && _rule.managed === true)
                readonly property bool _prevManaged: rowWrapper.index > 0 && root.rules && root.rules[rowWrapper.index - 1] && root.rules[rowWrapper.index - 1].managed === true
                readonly property bool _nextManaged: root.rules && rowWrapper.index + 1 < root.rules.length && root.rules[rowWrapper.index + 1] && root.rules[rowWrapper.index + 1].managed === true

                property string _registeredAnchor: ""

                function focusHeader(): bool {
                    return ruleRow.focusHeader();
                }

                function focusMoreMenuButton(): bool {
                    return ruleRow.focusMoreMenuButton();
                }

                function _syncAnchor(): void {
                    const host = root._findAnchorHost();
                    const nextAnchor = _ruleId.length > 0 ? ("rule:" + _ruleId) : "";
                    if (host && host.searchAnchorsClosed !== true && rowWrapper._registeredAnchor.length > 0 && rowWrapper._registeredAnchor !== nextAnchor)
                        host.unregisterSearchAnchor(rowWrapper._registeredAnchor, rowWrapper);
                    rowWrapper._registeredAnchor = nextAnchor;
                    if (host && host.searchAnchorsClosed !== true && nextAnchor.length > 0)
                        host.registerSearchAnchor(nextAnchor, rowWrapper);
                }

                width: listColumn.width
                spacing: 0

                Component.onCompleted: rowWrapper._syncAnchor()
                on_RuleIdChanged: {
                    rowWrapper._syncAnchor();
                    ruleRow.expanded = root._expandedIds[rowWrapper._ruleId] === true;
                }
                Component.onDestruction: {
                    const host = root._findAnchorHost();
                    if (host && host.searchAnchorsClosed !== true && rowWrapper._registeredAnchor.length > 0)
                        host.unregisterSearchAnchor(rowWrapper._registeredAnchor, rowWrapper);
                }

                Rectangle {
                    width: parent.width
                    height: Metrics.lineWidth
                    color: Theme.line
                    visible: rowWrapper.index > 0
                }

                RuleRow {
                    id: ruleRow

                    width: parent.width
                    leftPadding: root.rowPadding
                    rightPadding: root.rowPadding
                    ruleId: rowWrapper._rule ? String(rowWrapper._rule.ruleId || "") : ""
                    ruleName: rowWrapper._rule ? String(rowWrapper._rule.name || "") : ""
                    ruleEnabled: rowWrapper._rule ? Boolean(rowWrapper._rule.enabled) : false
                    matchSummary: rowWrapper._rule ? String(rowWrapper._rule.matchSummary || "") : ""
                    actionSummary: rowWrapper._rule ? String(rowWrapper._rule.actionSummary || "") : ""
                    conditionCount: rowWrapper._rule ? Number(rowWrapper._rule.conditionCount || 0) : 0
                    actionCount: rowWrapper._rule ? Number(rowWrapper._rule.actionCount || 0) : 0
                    isComposite: rowWrapper._rule ? Boolean(rowWrapper._rule.isComposite) : false
                    validationIssueCount: rowWrapper._rule ? Number(rowWrapper._rule.validationIssueCount || 0) : 0
                    inertAnimationActionCount: rowWrapper._rule ? Number(rowWrapper._rule.inertAnimationActionCount || 0) : 0
                    priority: rowWrapper._rule ? Number(rowWrapper._rule.priority || 0) : 0
                    managed: rowWrapper._isManaged
                    sectionLabel: root.showSectionBadge && rowWrapper._rule ? String(rowWrapper._rule.sectionLabel || "") : ""
                    controller: root.controller
                    matchFieldOptions: root.matchFieldOptions
                    actionTypeOptions: root.actionTypeOptions
                    appSettings: root.appSettings
                    ruleRevision: root._rulesRev
                    reorderingEnabled: root.reorderingEnabled
                    canMoveUp: root.reorderingEnabled && !rowWrapper._isManaged && rowWrapper.index > 0 && !rowWrapper._prevManaged
                    canMoveDown: root.reorderingEnabled && !rowWrapper._isManaged && root.rules && rowWrapper.index + 1 < root.rules.length && !rowWrapper._nextManaged

                    Component.onCompleted: expanded = root._expandedIds[rowWrapper._ruleId] === true
                    onExpandedChanged: {
                        if (rowWrapper._ruleId.length > 0)
                            root._expandedIds[rowWrapper._ruleId] = expanded;
                    }
                    onToggleRequested: en => {
                        if (rowWrapper._ruleId.length > 0)
                            root.toggleRequested(rowWrapper._ruleId, en);
                    }
                    onEditRequested: {
                        if (rowWrapper._ruleId.length > 0)
                            root.editRequested(rowWrapper._ruleId);
                    }
                    onDuplicateRequested: {
                        if (rowWrapper._ruleId.length > 0)
                            root.duplicateRequested(rowWrapper._ruleId);
                    }
                    onDeleteRequested: {
                        if (rowWrapper._ruleId.length > 0)
                            root.deleteRequested(rowWrapper._ruleId);
                    }
                    onMoveRuleRequested: (ruleId, delta, focusKind) => root._moveRuleByDelta(ruleId, delta, focusKind)
                }
            }
        }
    }
}
