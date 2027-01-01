// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Right pane of the split-view Rules page: live inline rule editor
 *        for user rules and read-only inspector for built-in (managed) rules.
 *
 * Selecting a rule loads its JSON without mutating or dirtying RuleController.
 * User edits validate synchronously and stage live into RuleController when
 * valid, or register an invalid-draft block so Apply cannot silently commit
 * an incomplete or broken rule while Discard still reverts cleanly.
 */
ColumnLayout {
    id: detail

    required property QtObject controller
    required property QtObject appSettings
    required property var matchFieldOptions
    required property var actionTypeOptions
    /// Selected rule UUID, or empty when no rule is selected.
    property string ruleId: ""
    /// True when the selected rule is a read-only built-in (managed) rule.
    property bool isManaged: false
    /// Localized section label for the selected rule's header badge.
    property string sectionLabel: ""
    /// True in narrow-window mode so the header shows a Back button to return
    /// to the rule list.
    property bool showBackButton: false
    /// True when the page has rules, used to pick the right empty-state copy.
    property bool hasRules: false

    /// Working copy of the selected rule.
    property var _workingRule: ({})
    /// True while loading a rule from the controller (never triggers staging).
    property bool _syncingFromModel: false
    /// True while our own live edit is committing to RuleController, so the
    /// synchronous dataChanged bounce does not reset focus or cursor position.
    property bool _stagingSelfEdit: false
    /// True while the inline editor holds an incomplete or invalid draft that
    /// has not yet been written into RuleModel.
    property bool hasLocalInvalidDraft: false

    readonly property string displayName: {
        const name = detail._workingRule && detail._workingRule.name ? String(detail._workingRule.name) : "";
        if (name.length > 0)
            return name;
        return PlacementI18n.i18n("Untitled rule");
    }

    signal backRequested
    signal duplicateRequested(string ruleId)
    signal deleteRequested(string ruleId, string ruleName)

    /// Load @p id from RuleController without marking the controller dirty.
    function loadRule(id: string): void {
        detail._syncingFromModel = true;
        try {
            const hadInvalidDraft = detail.hasLocalInvalidDraft;
            detail.hasLocalInvalidDraft = false;
            if (hadInvalidDraft && detail.controller)
                detail.controller.clearInvalidDraft();
            if (id && id.length > 0 && detail.controller) {
                const raw = detail.controller.ruleJson(id);
                detail._workingRule = raw && raw.id ? JSON.parse(JSON.stringify(raw)) : ({});
            } else {
                detail._workingRule = ({});
            }
            if (inlineEditorLoader.item)
                inlineEditorLoader.item.revalidateNow();
        } finally {
            detail._syncingFromModel = false;
        }
    }

    /// Update only the enabled flag in place so a list-row switch toggle does
    /// not discard an in-progress invalid inline draft.
    function syncEnabledFromList(enabled: bool): void {
        detail._syncingFromModel = true;
        try {
            const next = Object.assign({}, detail._workingRule);
            next.enabled = enabled;
            detail._workingRule = next;
        } finally {
            detail._syncingFromModel = false;
        }
    }

    /// Update only the priority in place so a list reorder does not discard an
    /// in-progress invalid inline draft or let fixing the draft revert its new
    /// priority.
    function syncPriorityFromModel(): void {
        if (!detail.ruleId || detail.ruleId.length === 0 || !detail.controller)
            return;
        const raw = detail.controller.ruleJson(detail.ruleId);
        if (!raw || !raw.id || raw.priority === undefined)
            return;
        if (detail._workingRule && detail._workingRule.priority === raw.priority)
            return;
        detail._syncingFromModel = true;
        try {
            const next = Object.assign({}, detail._workingRule);
            next.priority = raw.priority;
            detail._workingRule = next;
        } finally {
            detail._syncingFromModel = false;
        }
    }

    /// Refresh from the model after an external change (live switch toggle,
    /// drag-reorder priority update, discard/revert). Skips self-edits so
    /// typing never loses focus or cursor position.
    function syncFromModel(forceReload: bool): void {
        if (detail._stagingSelfEdit)
            return;
        if (detail.hasLocalInvalidDraft && !forceReload)
            return;
        if (!detail.ruleId || detail.ruleId.length === 0) {
            detail.loadRule("");
            return;
        }
        const raw = detail.controller ? detail.controller.ruleJson(detail.ruleId) : ({});
        if (!raw || !raw.id) {
            detail.loadRule("");
            return;
        }
        const fresh = JSON.parse(JSON.stringify(raw));
        if (!forceReload && JSON.stringify(fresh) === JSON.stringify(detail._workingRule))
            return;
        detail._syncingFromModel = true;
        try {
            const hadInvalidDraft = detail.hasLocalInvalidDraft;
            detail.hasLocalInvalidDraft = false;
            if (hadInvalidDraft && detail.controller)
                detail.controller.clearInvalidDraft();
            detail._workingRule = fresh;
            if (inlineEditorLoader.item)
                inlineEditorLoader.item.revalidateNow();
        } finally {
            detail._syncingFromModel = false;
        }
    }

    function _draftErrorMessage(body: Item): string {
        if (!body)
            return PlacementI18n.i18n("Fix the problems in the selected rule before applying.");
        if (body.validationIssues && body.validationIssues.length > 0)
            return PlacementI18n.i18n("Fix the validation problems in “%1” before applying.", detail.displayName);
        if (!detail._workingRule.actions || detail._workingRule.actions.length === 0)
            return PlacementI18n.i18n("Add at least one action to “%1” before applying.", detail.displayName);
        return PlacementI18n.i18n("Complete all conditions and actions in “%1” before applying.", detail.displayName);
    }

    function _handleInlineEdit(next: var): void {
        if (detail._syncingFromModel || detail.isManaged || detail.ruleId.length === 0)
            return;
        if (JSON.stringify(detail._workingRule) === JSON.stringify(next))
            return;

        detail._workingRule = next;
        const body = inlineEditorLoader.item;
        const valid = body ? body.revalidateNow() : false;
        if (valid) {
            let staged = false;
            detail._stagingSelfEdit = true;
            try {
                staged = detail.controller.updateRuleFromJson(next);
                if (staged) {
                    detail.hasLocalInvalidDraft = false;
                    detail.controller.clearInvalidDraft();
                }
            } finally {
                detail._stagingSelfEdit = false;
            }
            if (!staged) {
                detail.hasLocalInvalidDraft = true;
                detail.controller.setInvalidDraft(detail.ruleId, detail._draftErrorMessage(body));
            }
        } else {
            detail.hasLocalInvalidDraft = true;
            detail.controller.setInvalidDraft(detail.ruleId, detail._draftErrorMessage(body));
        }
    }

    function _toggleRuleEnabled(checked: bool): void {
        if (detail._syncingFromModel || detail.ruleId.length === 0)
            return;
        if (detail.isManaged) {
            detail.controller.setRuleEnabled(detail.ruleId, checked);
            detail.syncFromModel(true);
            return;
        }
        const next = Object.assign({}, detail._workingRule);
        next.enabled = checked;
        detail._handleInlineEdit(next);
    }

    objectName: "ruleDetailPane"
    spacing: Metrics.space16

    // ── Empty selection state (filtered out or no selection) ──
    EmptyState {
        objectName: "detailEmptyState"
        Layout.fillWidth: true
        Layout.topMargin: Metrics.space32
        visible: detail.ruleId.length === 0
        iconName: detail.hasRules ? "search" : "edit"
        text: detail.hasRules ? PlacementI18n.i18n("Select a rule to inspect or edit") : PlacementI18n.i18n("No rules yet")
    }

    // ── Detail Header ──
    GridLayout {
        id: detailHeader

        objectName: "ruleDetailHeader"
        Layout.fillWidth: true
        visible: detail.ruleId.length > 0
        columnSpacing: Metrics.space8
        rowSpacing: Metrics.space8

        RowLayout {
            id: actionsRow

            Layout.row: 0
            Layout.column: detail.showBackButton ? 0 : 1
            Layout.fillWidth: detail.showBackButton
            spacing: Metrics.space8

            PushButton {
                id: backButton

                objectName: "detailBackButton"
                visible: detail.showBackButton
                flat: true
                icon.name: "back"
                text: PlacementI18n.i18n("Rules")
                Accessible.name: PlacementI18n.i18n("Back to rules list")
                onClicked: detail.backRequested()
            }

            Item {
                visible: detail.showBackButton
                Layout.fillWidth: true
            }

            Style.Switch {
                id: headerEnabledSwitch

                objectName: "detailEnabledSwitch"
                Layout.alignment: Qt.AlignVCenter
                Accessible.name: PlacementI18n.i18n("Enable rule %1", detail.displayName)
                onToggled: detail._toggleRuleEnabled(checked)

                Binding {
                    target: headerEnabledSwitch
                    property: "checked"
                    value: detail._workingRule && detail._workingRule.enabled !== false
                    restoreMode: Binding.RestoreNone
                }
            }

            PushButton {
                id: duplicateButton

                objectName: "detailDuplicateButton"
                Layout.alignment: Qt.AlignVCenter
                flat: !detail.isManaged
                highlighted: detail.isManaged
                icon.name: "copy"
                text: PlacementI18n.i18n("Duplicate")
                Accessible.name: PlacementI18n.i18n("Duplicate rule %1", detail.displayName)
                onClicked: detail.duplicateRequested(detail.ruleId)
            }

            IconButton {
                id: deleteButton

                objectName: "detailDeleteButton"
                Layout.alignment: Qt.AlignVCenter
                visible: !detail.isManaged
                enabled: !detail.isManaged
                iconName: "trash"
                text: PlacementI18n.i18n("Delete rule %1", detail.displayName)
                onClicked: detail.deleteRequested(detail.ruleId, detail.displayName)

                Style.ToolTip {
                    visible: deleteButton.visible && (deleteButton.hovered || deleteButton.activeFocus)
                    delay: 500
                    text: PlacementI18n.i18n("Delete rule")
                }
            }
        }

        RowLayout {
            id: titleRow

            Layout.row: detail.showBackButton ? 1 : 0
            Layout.column: 0
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: Metrics.space8

            Text {
                id: titleLabel

                objectName: "detailRuleTitle"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: detail.displayName
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.text
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textHeading
                font.weight: Metrics.weightStrong
            }

            Chip {
                objectName: "detailSectionChip"
                visible: detail.sectionLabel.length > 0
                Layout.alignment: Qt.AlignVCenter
                text: detail.sectionLabel
                tone: "accent"
            }

            Chip {
                objectName: "detailReadOnlyBadge"
                visible: detail.isManaged
                Layout.alignment: Qt.AlignVCenter
                text: PlacementI18n.i18n("Built-in")
            }
        }
    }

    // ── Built-in read-only notice ──
    InlineMessage {
        objectName: "builtInRuleNotice"
        Layout.fillWidth: true
        visible: detail.ruleId.length > 0 && detail.isManaged
        text: PlacementI18n.i18n("Built-in rules are read-only. Duplicate this rule to create an editable copy.")

        PushButton {
            objectName: "builtInDuplicateButton"
            text: PlacementI18n.i18n("Duplicate")
            onClicked: detail.duplicateRequested(detail.ruleId)
        }
    }

    // ── Editable inline form (user rules) ──
    Loader {
        id: inlineEditorLoader

        Layout.fillWidth: true
        active: detail.ruleId.length > 0 && !detail.isManaged
        visible: active
        sourceComponent: RuleEditorBody {
            objectName: "inlineRuleEditorBody"
            controller: detail.controller
            appSettings: detail.appSettings
            showEnabledToggle: false
            workingRule: detail._workingRule
            onWorkingRuleEdited: next => detail._handleInlineEdit(next)
        }
    }

    Loader {
        id: statusBarLoader

        Layout.fillWidth: true
        active: detail.ruleId.length > 0 && !detail.isManaged && inlineEditorLoader.item !== null
        visible: active
        sourceComponent: RuleEditorStatusBar {
            objectName: "inlineRuleStatusBar"
            canSave: inlineEditorLoader.item ? inlineEditorLoader.item.canSave : true
            validationIssues: inlineEditorLoader.item ? inlineEditorLoader.item.validationIssues : []
            workingRule: detail._workingRule
            modeScopedHint: inlineEditorLoader.item ? inlineEditorLoader.item.modeScopedHint : ""
        }
    }

    // ── Read-only inspector (built-in rules) ──
    Loader {
        id: readOnlyLoader

        Layout.fillWidth: true
        active: detail.ruleId.length > 0 && detail.isManaged
        visible: active
        sourceComponent: Column {
            width: readOnlyLoader.width
            spacing: Metrics.space20

            SettingSection {
                width: parent.width
                text: PlacementI18n.i18n("When")

                Rectangle {
                    width: parent.width
                    height: matchView.implicitHeight + 2 * Metrics.space12
                    radius: Metrics.radiusCard
                    color: Theme.card

                    MatchExpressionView {
                        id: matchView

                        objectName: "builtInMatchView"
                        x: Metrics.padCard
                        y: Metrics.space12
                        width: parent.width - 2 * Metrics.padCard
                        matchJson: (detail._workingRule && detail._workingRule.match) ? detail._workingRule.match : ({
                                "all": []
                            })
                        controller: detail.controller
                        matchFieldOptions: detail.matchFieldOptions
                        appSettings: detail.appSettings
                    }
                }
            }

            SettingSection {
                width: parent.width
                text: PlacementI18n.i18n("Then")

                Rectangle {
                    width: parent.width
                    height: actionsView.implicitHeight + 2 * Metrics.space12
                    radius: Metrics.radiusCard
                    color: Theme.card

                    ActionListView {
                        id: actionsView

                        objectName: "builtInActionsView"
                        x: Metrics.padCard
                        y: Metrics.space12
                        width: parent.width - 2 * Metrics.padCard
                        actionsJson: (detail._workingRule && detail._workingRule.actions) ? detail._workingRule.actions : []
                        actionTypeOptions: detail.actionTypeOptions
                        appSettings: detail.appSettings
                    }
                }
            }
        }
    }
}
