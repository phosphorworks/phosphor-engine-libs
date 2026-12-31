// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief One rule row in the flat RulesPage priority list.
 *
 * Layout: optional grip · enabled switch · status markers · name + match
 * summary · chips (section, composite, condition count, action count,
 * priority) · chevron · action summary · edit / duplicate / delete / overflow
 * menu. Clicking the header expands a read-only WHEN/THEN preview
 * (`MatchExpressionView` + `ActionListView`).
 */
Item {
    id: row

    /// Per-rule fields from RuleController::rulesSnapshot().
    /// NOTE: Keep exactly these 11 `required property` declarations in the root
    /// scope before the inline expansion body (`rulesSnapshotFeedsEveryRuleRowRequiredProperty`).
    required property string ruleId
    required property string ruleName
    required property bool ruleEnabled
    required property string matchSummary
    required property string actionSummary
    required property int conditionCount
    required property int actionCount
    required property bool isComposite
    required property int validationIssueCount
    required property int inertAnimationActionCount
    required property int priority

    /// True for app-managed System rules (seeded baseline defaults). They are
    /// non-deletable and pinned to the bottom of the list.
    property bool managed: false
    /// Localized section name shown as an accent chip. Empty hides the chip.
    property string sectionLabel: ""
    /// RuleController. Needed to resolve a rule's match/action JSON on demand
    /// for the expansion view. `null` disables expansion.
    property var controller: null
    /// Cached `controller.matchFields()` threaded down from RulesPage.
    property var matchFieldOptions: []
    /// Cached `controller.actionTypes()` threaded down from RulesPage.
    property var actionTypeOptions: []
    /// Composite app-settings surface threaded down to ActionListView.
    property var appSettings: null
    /// Expansion state of the read-only WHEN/THEN preview.
    property bool expanded: false
    /// Bumped by RuleSectionList when the rule snapshot updates so an already
    /// expanded row refreshes its preview in place.
    property int ruleRevision: 0
    /// Reorder capabilities supplied by RuleSectionList.
    property bool reorderingEnabled: false
    property bool canMoveUp: false
    property bool canMoveDown: false
    /// Horizontal padding inside the row (0 when hosted inside SettingGroup,
    /// Metrics.padCard when standalone).
    property real leftPadding: Metrics.padCard
    property real rightPadding: Metrics.padCard

    readonly property real actionSummaryMinWidth: 96
    readonly property real actionSummaryMaxWidth: 288
    readonly property bool _expandable: row.controller !== null
    readonly property string _displayLabel: row.ruleName.length > 0 ? row.ruleName : row.matchSummary
    property string _dragRuleId: ""

    signal editRequested
    signal duplicateRequested
    signal deleteRequested
    // Parameter named `ruleEnabled` for symmetry with the `ruleEnabled`
    // property (avoids shadowing Item.enabled).
    signal toggleRequested(bool ruleEnabled)
    /// Move `ruleId` by `delta` slots (-1 up, +1 down). `focusKind` is
    /// `"header"`, `"menu"`, or `""` (drag).
    signal moveRuleRequested(string ruleId, int delta, string focusKind)

    function focusHeader(): bool {
        if (headerButton.Window.window === null || !headerButton.visible || !headerButton.enabled)
            return false;
        headerButton.forceActiveFocus(Qt.OtherFocusReason);
        return headerButton.activeFocus;
    }

    function focusMoreMenuButton(): bool {
        if (moreMenuButton.Window.window === null || !moreMenuButton.visible || !moreMenuButton.enabled)
            return false;
        moreMenuButton.forceActiveFocus(Qt.OtherFocusReason);
        return moreMenuButton.activeFocus;
    }

    objectName: "ruleRow_" + row.ruleId
    implicitWidth: headerRow.implicitWidth + row.leftPadding + row.rightPadding
    implicitHeight: headerContainer.implicitHeight + reveal.height

    // ── Header row ──
    Item {
        id: headerContainer

        width: parent.width
        implicitHeight: Math.max(Metrics.rowHeight, headerRow.implicitHeight + 2 * Metrics.space8)
        height: implicitHeight

        // Full-row click-to-expand and keyboard reorder surface behind controls.
        T.AbstractButton {
            id: headerButton

            Keys.forwardTo: HeldKeys

            objectName: "ruleHeaderButton"
            anchors.fill: parent
            anchors.leftMargin: row.leftPadding
            anchors.rightMargin: row.rightPadding
            anchors.topMargin: Metrics.space2
            anchors.bottomMargin: Metrics.space2
            hoverEnabled: true
            activeFocusOnTab: true
            focusPolicy: Qt.StrongFocus
            Accessible.role: Accessible.Button
            Accessible.name: row._displayLabel
            Accessible.description: row._expandable ? (row.expanded ? PlacementI18n.i18n("Expanded") : PlacementI18n.i18n("Collapsed")) : ""
            onClicked: {
                if (row._expandable)
                    row.expanded = !row.expanded;
            }
            Keys.onPressed: event => {
                if (event.isAutoRepeat) {
                    if ((event.modifiers & Qt.AltModifier) && (event.key === Qt.Key_Up || event.key === Qt.Key_Down))
                        event.accepted = true;
                    return;
                }
                if (row.reorderingEnabled && !row.managed && (event.modifiers & Qt.AltModifier)) {
                    if (event.key === Qt.Key_Up && row.canMoveUp) {
                        event.accepted = true;
                        row.moveRuleRequested(row.ruleId, -1, "header");
                        return;
                    }
                    if (event.key === Qt.Key_Down && row.canMoveDown) {
                        event.accepted = true;
                        row.moveRuleRequested(row.ruleId, 1, "header");
                        return;
                    }
                }
                if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) && row._expandable) {
                    event.accepted = true;
                    row.expanded = !row.expanded;
                }
            }

            background: Rectangle {
                radius: Metrics.radiusControl
                color: headerButton.hovered ? Theme.hover : "transparent"

                Behavior on color {
                    Tint {}
                }

                FocusRing {
                    target: headerButton
                    around: parent.radius
                    anchors.margins: 0
                }
            }
        }

        RowLayout {
            id: headerRow

            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: row.leftPadding
            anchors.rightMargin: row.rightPadding
            anchors.verticalCenter: parent.verticalCenter
            spacing: Metrics.space8

            // Drag handle (reserved width on managed rows too for alignment).
            Item {
                id: gripHandle

                property real _used: 0

                objectName: "ruleGripHandle"
                visible: row.reorderingEnabled
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: Metrics.iconSmall + Metrics.space4
                Layout.preferredHeight: Metrics.targetMin
                opacity: row.managed ? 0 : 1

                Icon {
                    anchors.centerIn: parent
                    visible: !row.managed
                    name: "grip"
                    size: Metrics.iconSmall
                    color: gripDrag.active || gripHover.hovered ? Theme.text : Theme.muted
                }

                HoverHandler {
                    id: gripHover

                    enabled: !row.managed
                    cursorShape: gripDrag.active ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                }

                DragHandler {
                    id: gripDrag

                    enabled: row.reorderingEnabled && (!row.managed || gripDrag.active)
                    target: null
                    xAxis.enabled: false
                    onActiveChanged: {
                        gripHandle._used = 0;
                        row._dragRuleId = active ? row.ruleId : "";
                    }
                    onTranslationChanged: {
                        if (!active)
                            return;
                        const steps = Math.trunc((translation.y - gripHandle._used) / Metrics.rowHeight);
                        if (steps === 0)
                            return;
                        gripHandle._used += steps * Metrics.rowHeight;
                        row.moveRuleRequested(row._dragRuleId || row.ruleId, steps, "");
                    }
                }
            }

            Style.Switch {
                id: enabledSwitch

                objectName: "ruleEnabledSwitch"
                Layout.alignment: Qt.AlignVCenter
                Accessible.name: row.ruleEnabled ? PlacementI18n.i18n("Disable rule %1", row._displayLabel) : PlacementI18n.i18n("Enable rule %1", row._displayLabel)
                onToggled: row.toggleRequested(checked)

                Binding {
                    target: enabledSwitch
                    property: "checked"
                    value: row.ruleEnabled
                    restoreMode: Binding.RestoreNone
                }
            }

            // Validation warning marker.
            Item {
                id: warningBadge

                objectName: "ruleValidationBadge"
                visible: row.validationIssueCount > 0
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: Metrics.iconSmall
                Layout.preferredHeight: Metrics.iconSmall
                activeFocusOnTab: visible
                Accessible.role: Accessible.AlertMessage
                Accessible.name: PlacementI18n.i18np("%n validation issue", "%n validation issues", row.validationIssueCount)
                Accessible.description: warningTip.text

                FocusRing {
                    target: warningBadge
                    around: Metrics.radiusInner
                    visible: warningBadge.activeFocus
                }

                Icon {
                    anchors.centerIn: parent
                    name: "warning"
                    size: Metrics.iconSmall
                    color: Theme.warning
                }

                HoverHandler {
                    id: warningHover
                }

                Style.ToolTip {
                    id: warningTip

                    objectName: "ruleValidationToolTip"
                    visible: warningBadge.visible && (warningHover.hovered || warningBadge.activeFocus)
                    delay: 500
                    width: Math.min(Metrics.sidePanelWidth, (warningBadge.Window.window ? Math.max(0, warningBadge.Window.window.width - 2 * Metrics.space16) : Metrics.sidePanelWidth))
                    text: PlacementI18n.i18np("This rule has %n validation issue. Open the editor to see the details.", "This rule has %n validation issues. Open the editor to see the details.", row.validationIssueCount)
                }
            }

            // Inert animation action marker.
            Item {
                id: inertBadge

                objectName: "ruleInertBadge"
                visible: row.inertAnimationActionCount > 0
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: Metrics.iconSmall
                Layout.preferredHeight: Metrics.iconSmall
                activeFocusOnTab: visible
                Accessible.role: Accessible.StaticText
                Accessible.name: PlacementI18n.i18np("%n animation action that cannot run", "%n animation actions that cannot run", row.inertAnimationActionCount)
                Accessible.description: inertTip.text

                FocusRing {
                    target: inertBadge
                    around: Metrics.radiusInner
                    visible: inertBadge.activeFocus
                }

                Icon {
                    anchors.centerIn: parent
                    name: "info"
                    size: Metrics.iconSmall
                    color: Theme.accent
                }

                HoverHandler {
                    id: inertHover
                }

                Style.ToolTip {
                    id: inertTip

                    objectName: "ruleInertToolTip"
                    visible: inertBadge.visible && (inertHover.hovered || inertBadge.activeFocus)
                    delay: 500
                    width: Math.min(Metrics.sidePanelWidth, (inertBadge.Window.window ? Math.max(0, inertBadge.Window.window.width - 2 * Metrics.space16) : Metrics.sidePanelWidth))
                    text: PlacementI18n.i18np("This rule has %n animation action naming an event that does not belong to a window, so it never runs. Rules match windows.", "This rule has %n animation actions naming events that do not belong to a window, so they never run. Rules match windows.", row.inertAnimationActionCount)
                }
            }

            ColumnLayout {
                id: nameColumn

                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: Metrics.space2

                Text {
                    Layout.fillWidth: true
                    text: row._displayLabel
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.text
                    opacity: row.ruleEnabled ? 1 : Theme.disabled
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textBody
                    font.weight: Metrics.weightStrong
                }

                Text {
                    Layout.fillWidth: true
                    text: row.matchSummary
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.muted
                    opacity: row.ruleEnabled ? 1 : Theme.disabled
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textCaption
                    font.weight: Metrics.weightBody
                    visible: row.ruleName.length > 0
                }
            }

            Chip {
                visible: row.sectionLabel.length > 0
                Layout.alignment: Qt.AlignVCenter
                text: row.sectionLabel
                tone: "accent"
            }

            Chip {
                visible: row.isComposite
                Layout.alignment: Qt.AlignVCenter
                text: PlacementI18n.i18nc("Badge shown when the rule's match is a composite expression", "Composite")
            }

            Chip {
                visible: row.isComposite
                Layout.alignment: Qt.AlignVCenter
                text: PlacementI18n.i18np("%n Condition", "%n Conditions", row.conditionCount)
            }

            Chip {
                visible: row.actionCount > 1
                Layout.alignment: Qt.AlignVCenter
                text: PlacementI18n.i18np("%n Action", "%n Actions", row.actionCount)
            }

            Chip {
                Layout.alignment: Qt.AlignVCenter
                text: row.managed ? PlacementI18n.i18nc("Priority badge for a managed baseline rule that always sorts last", "Lowest priority") : PlacementI18n.i18nc("Badge showing the rule's raw priority integer", "Priority %1", row.priority)
            }

            Icon {
                Layout.alignment: Qt.AlignVCenter
                name: "chevronRight"
                size: Metrics.iconSmall
                color: headerButton.hovered ? Theme.text : Theme.muted
                rotation: row.expanded ? 90 : 0

                Behavior on rotation {
                    SnapSpring {}
                }
            }

            // Action summary: preferred/max 288px, shrinks down to 96px on narrow
            // hosts so badges and action buttons never overflow the row.
            Text {
                Layout.alignment: Qt.AlignVCenter
                Layout.fillWidth: true
                Layout.minimumWidth: row.actionSummaryMinWidth
                Layout.maximumWidth: row.actionSummaryMaxWidth
                Layout.preferredWidth: row.actionSummaryMaxWidth
                text: row.actionSummary
                textFormat: Text.PlainText
                elide: Text.ElideRight
                maximumLineCount: 2
                wrapMode: Text.WordWrap
                color: Theme.text
                opacity: row.ruleEnabled ? 1 : Theme.disabled
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textBody
                font.weight: Metrics.weightStrong
            }

            IconButton {
                id: editButton

                objectName: "ruleEditButton"
                Layout.alignment: Qt.AlignVCenter
                iconName: "edit"
                text: PlacementI18n.i18n("Edit rule %1", row._displayLabel)
                onClicked: row.editRequested()

                Style.ToolTip {
                    visible: editButton.visible && (editButton.hovered || editButton.activeFocus)
                    delay: 500
                    text: PlacementI18n.i18n("Edit rule")
                }
            }

            IconButton {
                id: duplicateButton

                objectName: "ruleDuplicateButton"
                Layout.alignment: Qt.AlignVCenter
                iconName: "copy"
                text: PlacementI18n.i18n("Duplicate rule %1", row._displayLabel)
                onClicked: row.duplicateRequested()

                Style.ToolTip {
                    visible: duplicateButton.visible && (duplicateButton.hovered || duplicateButton.activeFocus)
                    delay: 500
                    text: PlacementI18n.i18n("Duplicate rule")
                }
            }

            Item {
                id: deleteButtonWrap

                Layout.alignment: Qt.AlignVCenter
                implicitWidth: deleteButton.implicitWidth
                implicitHeight: deleteButton.implicitHeight

                IconButton {
                    id: deleteButton

                    objectName: "ruleDeleteButton"
                    anchors.fill: parent
                    enabled: !row.managed
                    iconName: "trash"
                    text: PlacementI18n.i18n("Delete rule %1", row._displayLabel)
                    onClicked: row.deleteRequested()
                }

                HoverHandler {
                    id: deleteWrapHover
                }

                Style.ToolTip {
                    visible: deleteButtonWrap.visible && (deleteWrapHover.hovered || deleteButton.activeFocus)
                    delay: 500
                    text: row.managed ? PlacementI18n.i18n("System rules can't be deleted") : PlacementI18n.i18n("Delete rule")
                }
            }

            IconButton {
                id: moreMenuButton

                objectName: "ruleMoreMenuButton"
                Layout.alignment: Qt.AlignVCenter
                iconName: "more"
                text: PlacementI18n.i18n("More actions for %1", row._displayLabel)
                onClicked: {
                    if (moreMenu.visible) {
                        moreMenu.close();
                        return;
                    }
                    moreMenu._returnFocusTarget = moreMenuButton;
                    moreMenu.popup(0, moreMenuButton.height + Metrics.space4);
                }

                Style.ToolTip {
                    visible: moreMenuButton.visible && !moreMenu.visible && (moreMenuButton.hovered || moreMenuButton.activeFocus)
                    delay: 500
                    text: PlacementI18n.i18n("More actions")
                }

                Style.Menu {
                    id: moreMenu

                    property Item _returnFocusTarget: null

                    objectName: "ruleMoreMenu"
                    margins: Metrics.space8
                    enter: Transition {}
                    exit: Transition {}
                    onVisibleChanged: PlacementWindow.holdHistoryInput(row, moreMenu, visible)
                    onClosed: {
                        const target = moreMenu._returnFocusTarget;
                        moreMenu._returnFocusTarget = null;
                        if (target && target.parent && target.Window.window !== null && target.visible && target.enabled)
                            target.forceActiveFocus(Qt.OtherFocusReason);
                    }
                    Component.onDestruction: PlacementWindow.holdHistoryInput(row, moreMenu, false)

                    Style.MenuItem {
                        objectName: "ruleMenuMoveUp"
                        visible: row.reorderingEnabled && !row.managed
                        height: visible ? implicitHeight : 0
                        enabled: row.canMoveUp
                        iconName: "arrowUp"
                        text: PlacementI18n.i18n("Move up")
                        onTriggered: {
                            moreMenu._returnFocusTarget = null;
                            moreMenu.close();
                            row.moveRuleRequested(row.ruleId, -1, "menu");
                        }
                    }

                    Style.MenuItem {
                        objectName: "ruleMenuMoveDown"
                        visible: row.reorderingEnabled && !row.managed
                        height: visible ? implicitHeight : 0
                        enabled: row.canMoveDown
                        iconName: "arrowDown"
                        text: PlacementI18n.i18n("Move down")
                        onTriggered: {
                            moreMenu._returnFocusTarget = null;
                            moreMenu.close();
                            row.moveRuleRequested(row.ruleId, 1, "menu");
                        }
                    }

                    Style.MenuItem {
                        objectName: "ruleMenuEdit"
                        iconName: "edit"
                        text: PlacementI18n.i18n("Edit rule")
                        onTriggered: {
                            // Clear return target so menu's exit-transition onClosed
                            // cannot steal focus from the newly-opened edit modal,
                            // and focus the menu button inside Qt.callLater right
                            // before opening the modal so it captures it cleanly.
                            moreMenu._returnFocusTarget = null;
                            Qt.callLater(function () {
                                if (!row || row.Window.window === null)
                                    return;
                                if (moreMenuButton.visible && moreMenuButton.enabled && moreMenuButton.Window.window !== null)
                                    moreMenuButton.forceActiveFocus(Qt.OtherFocusReason);
                                row.editRequested();
                            });
                        }
                    }

                    Style.MenuItem {
                        objectName: "ruleMenuDuplicate"
                        iconName: "copy"
                        text: PlacementI18n.i18n("Duplicate rule")
                        onTriggered: row.duplicateRequested()
                    }

                    Style.MenuItem {
                        objectName: "ruleMenuDelete"
                        visible: !row.managed
                        enabled: !row.managed
                        height: visible ? implicitHeight : 0
                        danger: true
                        iconName: "trash"
                        text: PlacementI18n.i18n("Delete rule")
                        onTriggered: {
                            // Clear return target so menu's exit-transition onClosed
                            // cannot steal focus from the delete confirmation modal,
                            // and focus the menu button inside Qt.callLater right
                            // before opening the modal so it captures it cleanly.
                            moreMenu._returnFocusTarget = null;
                            Qt.callLater(function () {
                                if (!row || row.Window.window === null)
                                    return;
                                if (moreMenuButton.visible && moreMenuButton.enabled && moreMenuButton.Window.window !== null)
                                    moreMenuButton.forceActiveFocus(Qt.OtherFocusReason);
                                row.deleteRequested();
                            });
                        }
                    }
                }
            }
        }
    }

    // ── Expandable read-only WHEN / THEN preview ──
    Item {
        id: reveal

        y: headerContainer.height
        width: parent.width
        height: row.expanded && expansionLoader.item ? (expansionLoader.item.implicitHeight + Metrics.space16) : 0
        clip: true
        visible: height > 0.5

        Behavior on height {
            enabled: !Motion.reduced

            FlowSpring {}
        }

        Loader {
            id: expansionLoader

            objectName: "ruleExpansionLoader"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: row.leftPadding + Metrics.space12
            anchors.rightMargin: row.rightPadding
            y: Metrics.space4
            active: row.expanded && row._expandable
            visible: active
            sourceComponent: expansionComponent
        }
    }

    // Lazily-loaded read-only preview of the rule's full match tree and action
    // list. `controller.ruleJson(ruleId)` returns a deep copy of the rule.
    Component {
        id: expansionComponent

        ColumnLayout {
            readonly property var _ruleJson: {
                void row.ruleRevision;
                return row.controller ? row.controller.ruleJson(row.ruleId) : ({});
            }

            spacing: Metrics.space6

            Chip {
                Layout.alignment: Qt.AlignLeft
                text: PlacementI18n.i18n("WHEN")
                tone: "accent"
            }

            MatchExpressionView {
                Layout.fillWidth: true
                matchJson: (parent._ruleJson && parent._ruleJson.match) ? parent._ruleJson.match : ({
                        "all": []
                    })
                controller: row.controller
                matchFieldOptions: row.matchFieldOptions
                appSettings: row.appSettings
            }

            Chip {
                Layout.alignment: Qt.AlignLeft
                Layout.topMargin: Metrics.space6
                text: PlacementI18n.i18n("THEN")
                tone: "accent"
            }

            ActionListView {
                Layout.fillWidth: true
                actionsJson: (parent._ruleJson && parent._ruleJson.actions) ? parent._ruleJson.actions : []
                actionTypeOptions: row.actionTypeOptions
                appSettings: row.appSettings
            }
        }
    }
}
