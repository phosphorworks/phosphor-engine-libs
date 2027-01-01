// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Drag- and keyboard-reorderable list of RuleRow items for the
 *        split-view rule list pane.
 *
 * Separates user rules from built-in (managed) rules with a subtle "Included"
 * heading, registers `"rule:<id>"` search anchors with any enclosing
 * `SettingsFlickable`, and commits drag/keyboard/menu reorders through
 * `controller.moveRule`.
 */
Item {
    id: root

    /// The rule entries, as `[{ ruleId, name, enabled, ... }, ...]`.
    required property var rules
    /// The RuleController. Owns `moveRule` for reorder commits.
    required property QtObject controller
    /// Currently selected rule UUID in the split view.
    property string selectedRuleId: ""
    property bool reorderingEnabled: true
    /// Optional explicit SettingsFlickable host for search-anchor registration.
    property Flickable hostFlickable: null
    /// Horizontal padding forwarded to each RuleRow.
    property real rowPadding: Metrics.space6

    property bool _destroying: false

    signal selectRequested(string ruleId)
    signal toggleRequested(string ruleId, bool enabled)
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

    Component.onDestruction: root._destroying = true

    Layout.fillWidth: true
    Layout.preferredHeight: listColumn.implicitHeight
    implicitWidth: listColumn.implicitWidth
    implicitHeight: listColumn.implicitHeight

    Column {
        id: listColumn

        width: parent.width
        spacing: Metrics.space2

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
                readonly property bool _startsIncludedSection: _isManaged && (rowWrapper.index === 0 || !_prevManaged)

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
                on_RuleIdChanged: rowWrapper._syncAnchor()
                Component.onDestruction: {
                    const host = root._findAnchorHost();
                    if (host && host.searchAnchorsClosed !== true && rowWrapper._registeredAnchor.length > 0)
                        host.unregisterSearchAnchor(rowWrapper._registeredAnchor, rowWrapper);
                }

                // Built-in / Included section divider & label when managed rules start.
                Column {
                    visible: rowWrapper._startsIncludedSection
                    width: parent.width
                    topPadding: rowWrapper.index > 0 ? Metrics.space8 : Metrics.space4
                    bottomPadding: Metrics.space4
                    spacing: Metrics.space8

                    Rectangle {
                        visible: rowWrapper.index > 0
                        x: Metrics.space6
                        width: parent.width - 2 * Metrics.space6
                        height: Metrics.lineWidth
                        color: Theme.line
                    }

                    Text {
                        objectName: "includedRulesHeading"
                        x: Metrics.space10
                        width: parent.width - 2 * Metrics.space10
                        text: PlacementI18n.i18nc("@title:group built-in rules section heading", "Included")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textLabel
                        font.weight: Metrics.weightStrong
                    }
                }

                RuleRow {
                    id: ruleRow

                    width: parent.width
                    leftPadding: root.rowPadding
                    rightPadding: root.rowPadding
                    selected: rowWrapper._ruleId.length > 0 && rowWrapper._ruleId === root.selectedRuleId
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
                    reorderingEnabled: root.reorderingEnabled
                    canMoveUp: root.reorderingEnabled && !rowWrapper._isManaged && rowWrapper.index > 0 && !rowWrapper._prevManaged
                    canMoveDown: root.reorderingEnabled && !rowWrapper._isManaged && root.rules && rowWrapper.index + 1 < root.rules.length && !rowWrapper._nextManaged

                    onSelectRequested: {
                        if (rowWrapper._ruleId.length > 0)
                            root.selectRequested(rowWrapper._ruleId);
                    }
                    onToggleRequested: en => {
                        if (rowWrapper._ruleId.length > 0)
                            root.toggleRequested(rowWrapper._ruleId, en);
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
