// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Reusable rule-authoring form: name / enabled / priority / WHEN
 *        match tree / THEN action list.
 *
 * Lives inside both the inline detail pane (`RuleDetailPane`) and the create
 * wizard (`AddRuleWizard`), so the actual editing UI is defined once. The
 * hosts scroll it.
 *
 * Owns the working-rule mutation: callers seed `workingRule`, the body emits
 * each edit, and consumers attach the `canSave` / `validationIssues`
 * derivations onto their own save button.
 */
Column {
    id: root

    /// The RuleController, threaded into the recursive editors.
    required property var controller
    /// The page controller, threaded into the leaf and action
    /// editors so the picker-kind params (screen / activity / layout) can
    /// populate their dropdowns instead of showing raw ids.
    required property var appSettings
    /// Show the enabled switch beside the Name field. Hosts that surface the
    /// toggle in their own header (such as the split-view detail header) set
    /// this to false to avoid duplicating the switch.
    property bool showEnabledToggle: true
    /// Working copy of the rule being edited. Consumers BIND this to
    /// their staging state (e.g. `workingRule: sheet._workingRule`); the
    /// body emits `workingRuleEdited(next)` on every field change and
    /// the host updates its staging value, which the binding then
    /// propagates back into this property. This preserves the binding
    /// instead of breaking it.
    ///
    /// The previous shape did `root.workingRule = next` inside `_patch`,
    /// which BROKE the binding on the first edit. Subsequent host
    /// re-seeds (for example when `RuleDetailPane` selects another rule) then
    /// failed to propagate, leaving the body stuck on the previously-
    /// edited rule. Signal-based propagation keeps the host as the
    /// single source of truth.
    property var workingRule: ({})
    /// Emitted whenever the body mutates a field. The host should
    /// update its staging state from `next` (the host's binding into
    /// `workingRule` then propagates the new value back into us).
    signal workingRuleEdited(var next)
    /// Stable empty-match fallback. It is a single allocation, so binding
    /// MatchExpressionEditor.node to it does not churn the node identity on
    /// every binding evaluation.
    readonly property var _emptyMatch: ({
            "all": []
        })
    /// Controller authoring metadata, cached on construction because
    /// actionTypes() / matchFields() allocate fresh QVariantLists on every
    /// call. Repeaters down the tree key off these so binding them through
    /// a property keeps the recompute fan-out tight. The catalog
    /// invalidation signal lets a plugin-driven controller refresh the
    /// cache at runtime; static-catalog controllers (the common case)
    /// just never fire it.
    property var _actionTypeOptions: root.controller.actionTypes()
    property var _matchFieldOptions: root.controller.matchFields()
    /// Widest operator label across the FULL operator vocabulary, in pixels.
    /// MatchLeafEditor sizes its operator dropdown to this (not to the current
    /// field's operator subset) so the operator column lines up on every
    /// condition row and doesn't resize when the field changes. Measured HERE
    /// rather than in the leaf: the sweep is field-independent, so every leaf
    /// in the tree was recomputing the identical answer. This is the same reason the
    /// two option tables above are cached at this level.
    property real _widestOperatorTextWidth: 0

    /// Measure every operator label (the full vocabulary, via
    /// controller.allOperators()) and cache the widest in pixels. The label set
    /// is static per catalog, so this runs on load, on font change, and on a
    /// catalog refresh.
    function _recalcOperatorWidth() {
        var ops = root.controller ? root.controller.allOperators() : [];
        var maxW = 0;
        for (var i = 0; i < ops.length; ++i) {
            opMetrics.text = ops[i].label || "";
            maxW = Math.max(maxW, opMetrics.advanceWidth);
        }
        root._widestOperatorTextWidth = maxW;
    }

    // Non-visual measurer for _recalcOperatorWidth(), with the font of the
    // operator dropdown.
    TextMetrics {
        id: opMetrics

        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightStrong
        onFontChanged: root._recalcOperatorWidth()
    }

    Connections {
        function onAuthoringCatalogueChanged() {
            root._actionTypeOptions = root.controller.actionTypes();
            root._matchFieldOptions = root.controller.matchFields();
            root._recalcOperatorWidth();
        }
        target: root.controller
        ignoreUnknownSignals: true
    }
    /// Debounced cache of the most recent validation pass. The binding
    /// below recomputes on every keystroke (workingRule churns through
    /// JSON clones from `_patch`); the controller's
    /// `validationIssuesForJson` walks the full match tree + action list
    /// and is non-trivial on a tall rule. Debouncing through a 50 ms
    /// Timer collapses bursts of edits (held key, fast paste) into one
    /// validation pass without making the status-bar feel laggy.
    property var validationIssues: []
    /// Non-blocking hint from `modeScopedInertHint`: names the actions a
    /// placement-mode condition keeps from ever applying. Refreshed with
    /// validationIssues but deliberately NOT part of canSave, because such
    /// a rule is valid and its other actions still apply.
    property string modeScopedHint: ""

    /// Recompute validation issues and mode-scoped hints synchronously,
    /// stopping any pending debounce timer, and return whether the rule can
    /// be saved right now. Hosts call this before accepting so a Save click
    /// inside the 50 ms debounce window cannot accept an invalid rule.
    function revalidateNow(): bool {
        validationTimer.stop();
        root.validationIssues = root.controller.validationIssuesForJson(root.workingRule);
        root.modeScopedHint = root.controller.modeScopedInertHint(root.workingRule);
        return root.canSave;
    }

    onWorkingRuleChanged: validationTimer.restart()
    Component.onCompleted: {
        // Seed the cache so the consumer's footer doesn't flash a
        // "no issues" state on first paint before the 50 ms timer fires.
        root.revalidateNow();
        root._recalcOperatorWidth();
    }

    Timer {
        id: validationTimer

        interval: 50
        repeat: false
        onTriggered: root.revalidateNow()
    }
    /// True iff the working rule is structurally complete (≥1 action,
    /// every leaf filled) AND semantically clean (no action/match domain
    /// mismatches). The consumer's Save button binds its `enabled` to this.
    readonly property bool canSave: root.workingRule.actions !== undefined && root.workingRule.actions.length > 0 && root._actionsAllHaveType(root.workingRule.actions) && root._matchHasFilledLeaves(root.workingRule.match) && root.validationIssues.length === 0

    /// True iff every action carries a non-empty type. A freshly-added action
    /// is a type-less placeholder ("Choose…" in the picker) until the user
    /// picks one, so block saving that incomplete action. `validationIssuesForJson`
    /// drops every issue raised against a type-less slot (the library's
    /// co-located-exclusion check does flag them, with no action name to print),
    /// so this completeness gate is what blocks the save. An action that HAS a
    /// type but an unfilled param is the other half and arrives as an
    /// IncompleteActionPayload validation issue, which canSave gates on below.
    function _actionsAllHaveType(actions) {
        if (actions === undefined || actions === null)
            return false;
        for (var i = 0; i < actions.length; ++i) {
            if (!actions[i] || actions[i].type === undefined || String(actions[i].type).length === 0)
                return false;
        }
        return true;
    }

    function _patch(key, value) {
        // Shallow clone via Object.assign, because we replace `key`'s value
        // wholesale on the next line. A deep clone (JSON.parse +
        // JSON.stringify) would be O(rule-size) on every text-field
        // edit; shallow is O(top-level-keys) and equivalent for this
        // use case.
        //
        // Emit the edited copy via workingRuleEdited rather than
        // assigning back to root.workingRule. Direct assignment
        // breaks the host's `workingRule: host._workingRule` binding,
        // and subsequent host re-seeds would never reach us.
        var next = Object.assign({}, root.workingRule);
        next[key] = value;
        root.workingRuleEdited(next);
    }

    /// Hard recursion-depth cap. A malformed or malicious rule with a
    /// cyclic composite (or just absurdly nested) would otherwise
    /// stack-overflow on every keystroke through `canSave`. 64 is
    /// generous for any human-authored rule.
    readonly property int _maxMatchDepth: 64

    /// True if every leaf predicate in @p node is complete: a non-empty field,
    /// a non-empty operator, and a non-empty value. A freshly-added leaf seeds
    /// all three empty, and an empty-string value would match an empty-string
    /// id (e.g. the guided `ScreenId == ""` seed). Block saving either.
    function _matchHasFilledLeaves(node, depth) {
        if (depth === undefined)
            depth = 0;
        if (depth > root._maxMatchDepth)
            return false;
        if (!node)
            return true;

        if (node.field !== undefined) {
            // A freshly-added condition seeds an empty field / operator; block
            // save until the user picks a field (which auto-seeds a valid
            // operator) and fills the value.
            if (String(node.field).length === 0)
                return false;
            if (node.op === undefined || String(node.op).length === 0)
                return false;

            var v = node.value;
            if (v === undefined || v === null)
                return false;

            return String(v).length > 0;
        }
        // Composite: recurse into whichever child list is present. Empty
        // `all` is the legitimate catch-all (always-true), but empty `any`
        // (matches nothing) and empty `none` (matches everything) are
        // degenerate, so block save.
        var children;
        if (node.any !== undefined) {
            children = node.any;
            if (!children || children.length === 0)
                return false;
        } else if (node.none !== undefined) {
            children = node.none;
            if (!children || children.length === 0)
                return false;
        } else {
            children = node.all || [];
        }
        for (var i = 0; i < children.length; ++i) {
            if (!root._matchHasFilledLeaves(children[i], depth + 1))
                return false;
        }
        return true;
    }

    spacing: Metrics.space20

    SettingGroup {
        width: parent.width

        SettingRow {
            text: PlacementI18n.i18n("Name")

            Row {
                spacing: Metrics.space12

                Style.TextField {
                    id: ruleNameField

                    function _commitName(): void {
                        const stored = root.workingRule.name || "";
                        if (text !== stored)
                            root._patch("name", text);
                    }

                    objectName: "ruleNameField"
                    width: 220
                    height: Metrics.controlHeight
                    placeholderText: PlacementI18n.i18n("Optional rule name")
                    Accessible.name: PlacementI18n.i18n("Rule name")
                    onTextEdited: ruleNameField._commitName()
                    onEditingFinished: ruleNameField._commitName()

                    Binding {
                        target: ruleNameField
                        property: "text"
                        value: root.workingRule.name || ""
                        restoreMode: Binding.RestoreNone
                    }
                }

                Style.Switch {
                    id: enabledSwitch

                    objectName: "ruleEnabledSwitch"
                    visible: root.showEnabledToggle
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: PlacementI18n.i18n("Rule enabled")
                    onToggled: root._patch("enabled", checked)

                    Binding {
                        target: enabledSwitch
                        property: "checked"
                        value: root.workingRule.enabled !== false
                        restoreMode: Binding.RestoreNone
                    }
                }
            }
        }

        // The value is a position in one global list, and the higher value wins.
        // Reordering rules on the Rules page renumbers them by list order, so a
        // value set here holds only until the next reorder.
        SettingRow {
            text: PlacementI18n.i18n("Priority")

            Style.SpinBox {
                id: prioritySpin

                objectName: "rulePrioritySpin"
                Accessible.name: PlacementI18n.i18n("Rule priority. Higher rules are evaluated first.")
                from: 0
                to: 100000
                onValueModified: root._patch("priority", value)

                Binding {
                    target: prioritySpin
                    property: "value"
                    value: root.workingRule.priority || 0
                    restoreMode: Binding.RestoreNone
                }

                Style.ToolTip {
                    delay: 500
                    text: PlacementI18n.i18n("Higher priority is evaluated first. Reordering rules on the Rules page renumbers them by list order.")
                    visible: prioritySpin.hovered
                }
            }
        }
    }

    SettingSection {
        text: PlacementI18n.i18n("When")

        EditorCard {
            MatchExpressionEditor {
                width: parent.width
                node: root.workingRule.match || root._emptyMatch
                controller: root.controller
                appSettings: root.appSettings
                matchFieldOptions: root._matchFieldOptions
                widestOperatorTextWidth: root._widestOperatorTextWidth
                removable: false
                onNodeEdited: updated => root._patch("match", updated)
            }
        }
    }

    SettingSection {
        text: PlacementI18n.i18n("Then")

        EditorCard {
            ActionListEditor {
                width: parent.width
                actions: root.workingRule.actions || []
                controller: root.controller
                actionTypeOptions: root._actionTypeOptions
                appSettings: root.appSettings
                matchIsContextOnly: root.controller.matchIsContextOnly(root.workingRule.match || root._emptyMatch)
                onActionsEdited: updated => root._patch("actions", updated)
            }
        }
    }

    component EditorCard: Rectangle {
        default property alias content: inner.data

        width: parent.width
        height: inner.implicitHeight + 2 * Metrics.space12
        radius: Metrics.radiusCard
        color: Theme.card

        Column {
            id: inner

            x: Metrics.padCard
            y: Metrics.space12
            width: parent.width - 2 * Metrics.padCard
        }
    }
}
