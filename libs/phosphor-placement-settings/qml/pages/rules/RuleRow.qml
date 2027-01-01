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
 * @brief One selectable rule row in the split-view priority list.
 *
 * Shows a drag grip (for user rules), rule name and concise summary,
 * optional validation/inert markers, a live enable switch, and an overflow
 * menu (move up/down, duplicate, delete). Clicking selects the rule in the
 * detail pane without modifying or dirtying it.
 */
Item {
    id: row

    /// Per-rule fields from RuleController::rulesSnapshot().
    /// NOTE: Keep exactly these 11 `required property` declarations in the root
    /// scope (`rulesSnapshotFeedsEveryRuleRowRequiredProperty`).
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

    /// True when this row is currently selected in the split-view detail pane.
    property bool selected: false
    /// True for built-in managed System rules (non-deletable, pinned at bottom).
    property bool managed: false
    /// Reorder capabilities supplied by RuleSectionList.
    property bool reorderingEnabled: false
    property bool canMoveUp: false
    property bool canMoveDown: false
    /// Horizontal padding inside the row.
    property real leftPadding: Metrics.space6
    property real rightPadding: Metrics.space6

    readonly property string _displayLabel: row.ruleName.length > 0 ? row.ruleName : row.matchSummary
    readonly property string _subtitle: {
        if (row.ruleName.length > 0) {
            if (row.actionSummary.length > 0)
                return row.actionSummary;
            return row.matchSummary;
        }
        return row.actionSummary;
    }
    property string _dragRuleId: ""

    signal selectRequested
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
    implicitWidth: Math.max(200, headerRow.implicitWidth + row.leftPadding + row.rightPadding)
    implicitHeight: Math.max(Metrics.listRowHeight + Metrics.space6, headerRow.implicitHeight + Metrics.space12)

    // Full-row click-to-select and keyboard reorder surface behind controls.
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
        Accessible.role: Accessible.ListItem
        Accessible.name: row._displayLabel
        Accessible.description: row._subtitle
        Accessible.selected: row.selected
        onClicked: row.selectRequested()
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
            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                event.accepted = true;
                row.selectRequested();
            }
        }

        background: Rectangle {
            radius: Metrics.radiusControl
            color: row.selected ? Theme.selected : headerButton.hovered ? Theme.hover : "transparent"

            Behavior on color {
                Tint {}
            }

            Rectangle {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: 3
                height: Math.max(0, parent.height - Metrics.space16)
                radius: 1.5
                color: Theme.accent
                visible: row.selected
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
        anchors.leftMargin: row.leftPadding + Metrics.space8
        anchors.rightMargin: row.rightPadding + Metrics.space6
        anchors.verticalCenter: parent.verticalCenter
        spacing: Metrics.space6

        // Drag handle (hidden on managed rules; narrow footprint for sidebar).
        Item {
            id: gripHandle

            property real _used: 0

            objectName: "ruleGripHandle"
            visible: row.reorderingEnabled && !row.managed
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredWidth: Metrics.iconSmall
            Layout.preferredHeight: Metrics.targetMin

            Icon {
                anchors.centerIn: parent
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
                    const stepHeight = Math.max(Metrics.listRowHeight, row.height);
                    const steps = Math.trunc((translation.y - gripHandle._used) / stepHeight);
                    if (steps === 0)
                        return;
                    gripHandle._used += steps * stepHeight;
                    row.moveRuleRequested(row._dragRuleId || row.ruleId, steps, "");
                }
            }
        }

        ColumnLayout {
            id: nameColumn

            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: Metrics.space2

            RowLayout {
                Layout.fillWidth: true
                spacing: Metrics.space4

                Text {
                    id: nameLabel

                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: row._displayLabel
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: row.selected ? Theme.accent : Theme.text
                    opacity: row.ruleEnabled ? 1 : Theme.disabled
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textRow
                    font.weight: row.selected ? Metrics.weightStrong : Metrics.weightBody

                    Behavior on color {
                        Tint {}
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
                        text: PlacementI18n.i18np("This rule has %n validation issue. Select the rule to see the details.", "This rule has %n validation issues. Select the rule to see the details.", row.validationIssueCount)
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
            }

            Text {
                id: subtitleLabel

                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: row._subtitle.length > 0
                text: row._subtitle
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.muted
                opacity: row.ruleEnabled ? 1 : Theme.disabled
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textCaption
                font.weight: Metrics.weightBody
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
                    objectName: "ruleMenuDuplicate"
                    iconName: "copy"
                    text: PlacementI18n.i18n("Duplicate rule")
                    onTriggered: {
                        moreMenu._returnFocusTarget = null;
                        Qt.callLater(function () {
                            if (!row || row.Window.window === null)
                                return;
                            if (moreMenuButton.visible && moreMenuButton.enabled && moreMenuButton.Window.window !== null)
                                moreMenuButton.forceActiveFocus(Qt.OtherFocusReason);
                            row.duplicateRequested();
                        });
                    }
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
