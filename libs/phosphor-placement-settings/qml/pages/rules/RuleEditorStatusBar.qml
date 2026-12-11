// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings

/**
 * @brief The slot-priority helper hint, the completeness gate, the semantic
 *        validation messages and the placement-mode inert-action hint.
 *
 * Lives in the footer of both `RuleEditorSheet` and `AddRuleWizard` so the
 * messaging surface stays identical between the create and edit flows.
 * Bound to a `RuleEditorBody` via the consumer's working-rule props.
 */
ColumnLayout {
    id: root

    /// True iff the working rule is currently saveable. It drives whether the
    /// Information completeness gate ("Add at least one action…") fires.
    required property bool canSave
    /// Per-rule validation issues from the controller's
    /// `validationIssuesForJson`. Each entry: `{ code, actionIndex,
    /// actionType, actionLabel, message }`. Non-empty triggers the Warning
    /// message.
    required property var validationIssues
    /// The working rule itself, read to disambiguate the completeness
    /// message between "no actions", "action without a type" and "blank
    /// match leaf".
    required property var workingRule
    /// Translated hint naming actions a placement-mode condition keeps from
    /// applying (RuleController::modeScopedInertHint). Empty hides it. It
    /// informs and never blocks Save.
    required property string modeScopedHint
    /// True when at least one action is still a type-less placeholder (the
    /// user added it but hasn't picked a type). Drives a distinct completeness
    /// hint so the message doesn't misreport it as a blank condition.
    readonly property bool _someActionMissingType: {
        var a = root.workingRule.actions;
        if (!a)
            return false;

        for (var i = 0; i < a.length; ++i) {
            if (!a[i] || a[i].type === undefined || String(a[i].type).length === 0)
                return true;
        }
        return false;
    }

    spacing: Kirigami.Units.smallSpacing

    // Helper hint. Pinned in the consumer's footer so a tall rule (many
    // conditions / actions) can't push it out of view on a small window.
    // `Layout.preferredWidth: 0` is the canonical anti-binding-loop guard
    // for wrap-text labels inside OverlaySheet/Dialog implicit-height
    // chains. Without it the host complains about implicitHeight loops.
    Label {
        Layout.fillWidth: true
        Layout.preferredWidth: 0
        wrapMode: Text.WordWrap
        font.italic: true
        opacity: 0.6
        text: PlacementI18n.i18n("The first rule (by priority) to fill each action slot wins that slot. Actions in different slots stack.")
    }

    // Completeness gate, shown when Save is blocked for a structural
    // reason (missing action / blank leaf) that is NOT a semantic
    // validation issue.
    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.preferredWidth: 0
        type: Kirigami.MessageType.Information
        visible: !root.canSave && root.validationIssues.length === 0
        text: {
            if (!root.workingRule.actions || root.workingRule.actions.length === 0)
                return PlacementI18n.i18n("Add at least one action before saving.");

            if (root._someActionMissingType)
                return PlacementI18n.i18n("Choose a type for every action before saving.");

            return PlacementI18n.i18n("Every condition needs a value before this rule can be saved.");
        }
    }

    // Semantic-validation surface. It lifts the rule library's diagnostics into the
    // editor. Each line is localized here from the issue `code` (the lib's
    // `message` is English-only and for logging, as PhosphorRules::Rule.h says). Save is
    // also gated on this list via canSave.
    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.preferredWidth: 0
        type: Kirigami.MessageType.Warning
        visible: root.validationIssues.length > 0
        text: {
            if (root.validationIssues.length === 0)
                return "";

            // Issue codes mirror PhosphorRules::ValidationIssue::Code:
            //   0 = ContextActionWithWindowMatch (the action never fires)
            //   1 = TerminalActionWithEffectActions (the action may not apply)
            //   2 = DuplicateSlotActions (only one of the duplicates applies)
            //   3 = IncompleteActionPayload (the action would be dropped on save)
            var lines = [];
            for (var i = 0; i < root.validationIssues.length; ++i) {
                var issue = root.validationIssues[i];
                // Prefer the friendly picker label the controller resolves per
                // issue; older payload shapes without it fall back to the wire
                // token.
                var name = issue.actionLabel && issue.actionLabel.length > 0 ? issue.actionLabel : issue.actionType;
                if (issue.code === 1) {
                    lines.push("• " + PlacementI18n.i18n("Action “%1” may not take effect because this rule also has an exclusion that stops the rest of the rule from applying. Put the exclusion on a separate rule.", name));
                } else if (issue.code === 2) {
                    lines.push("• " + PlacementI18n.i18n("Action “%1” is a duplicate. An earlier action of the same type on this rule already sets it, so only one of them takes effect.", name));
                } else if (issue.code === 3) {
                    lines.push("• " + PlacementI18n.i18n("Action “%1” is not filled in yet. Choose a value for it, or remove the action. Otherwise it is dropped when the rule is saved.", name));
                } else {
                    lines.push("• " + PlacementI18n.i18n("Action “%1” is a context action, but the rule matches window properties, so it never fires.", name));
                }
            }
            var heading = root.validationIssues.length === 1 ? PlacementI18n.i18n("This rule has a problem:") : PlacementI18n.i18n("This rule has problems:");
            return heading + "\n" + lines.join("\n");
        }
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        Layout.preferredWidth: 0
        type: Kirigami.MessageType.Information
        visible: root.modeScopedHint.length > 0
        text: root.modeScopedHint
    }
}
