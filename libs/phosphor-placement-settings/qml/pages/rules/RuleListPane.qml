// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Left pane of the split-view Rules page.
 *
 * Houses rule search, quick status/source filter (`All`, `Active`, `Included`),
 * multi-select category filter menu, the priority-ordered rule list (user rules
 * above built-in Included rules), empty-filter message, and the New rule button.
 */
Rectangle {
    id: pane

    required property var rules
    required property QtObject controller
    required property var sectionDescriptors
    required property int totalRuleCount
    property string selectedRuleId: ""
    property string searchText: ""
    property string quickFilter: "all"
    property bool monitorFilterActive: false
    property Flickable hostFlickable: null
    /// Multi-select excluded filter keys owned by the FilterMenuButton.
    readonly property var excludedFilters: rulesFilterButton.excluded

    signal searchTextEdited(string text)
    signal quickFilterPicked(string mode)
    signal selectRequested(string ruleId)
    signal toggleRequested(string ruleId, bool enabled)
    signal duplicateRequested(string ruleId)
    signal deleteRequested(string ruleId)
    signal addRuleRequested
    signal clearFiltersRequested

    function clearSearchAndFilters(): void {
        rulesFilterButton.reset();
    }

    objectName: "ruleListPane"
    radius: Metrics.radiusCard
    color: Theme.card
    implicitWidth: 280
    implicitHeight: headerCol.implicitHeight + Metrics.space12 + Metrics.space8 + listContentHeight + footerBar.implicitHeight

    readonly property real listContentHeight: Math.max(120, pane.rules.length > 0 ? sectionList.implicitHeight + Metrics.space8 : emptyFilterCol.implicitHeight + Metrics.space24)

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ── Search + Filter controls ──
        ColumnLayout {
            id: headerCol

            Layout.fillWidth: true
            Layout.leftMargin: Metrics.space12
            Layout.rightMargin: Metrics.space12
            Layout.topMargin: Metrics.space12
            Layout.bottomMargin: Metrics.space8
            spacing: Metrics.space8

            RowLayout {
                Layout.fillWidth: true
                spacing: Metrics.space6

                FindShortcut {
                    field: rulesSearchField
                }

                SearchField {
                    id: rulesSearchField

                    objectName: "rulesSearchField"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 100
                    placeholderText: PlacementI18n.i18n("Search rules…")
                    Accessible.name: PlacementI18n.i18n("Search rules")
                    onTextChanged: pane.searchTextEdited(text)

                    Binding {
                        target: rulesSearchField
                        property: "text"
                        value: pane.searchText
                        restoreMode: Binding.RestoreNone
                    }
                }

                FilterMenuButton {
                    id: rulesFilterButton

                    objectName: "rulesFilterButton"
                    menuTitle: PlacementI18n.i18nc("@title:menu", "Filter Rules")
                    externalFilterActive: pane.searchText.length > 0 || pane.quickFilter !== "all" || pane.monitorFilterActive
                    onResetTriggered: pane.clearFiltersRequested()
                    groups: [[
                            {
                                "key": "src:system",
                                "label": PlacementI18n.i18nc("@option:check filter rules by source", "System")
                            },
                            {
                                "key": "src:user",
                                "label": PlacementI18n.i18nc("@option:check filter rules by source", "User-created")
                            }
                        ], pane.sectionDescriptors.filter(function (s) {
                            return s.value !== RuleModel.System;
                        }).map(function (s) {
                            return {
                                "key": s.value,
                                "label": s.label
                            };
                        }), [
                            {
                                "key": "status:active",
                                "label": PlacementI18n.i18nc("@option:check filter rules by status", "Active")
                            },
                            {
                                "key": "status:disabled",
                                "label": PlacementI18n.i18nc("@option:check filter rules by status", "Disabled")
                            }
                        ]]
                }
            }

            Segmented {
                id: sourceFilter

                objectName: "rulesSourceFilter"
                label: PlacementI18n.i18n("Show")
                options: [
                    {
                        "value": "all",
                        "text": PlacementI18n.i18nc("@option:radio show all rules", "All")
                    },
                    {
                        "value": "active",
                        "text": PlacementI18n.i18nc("@option:radio show enabled rules only", "Active")
                    },
                    {
                        "value": "system",
                        "text": PlacementI18n.i18nc("@option:radio show built-in rules only", "Included")
                    }
                ]
                onPicked: val => pane.quickFilterPicked(String(val || "all"))

                Binding {
                    target: sourceFilter
                    property: "value"
                    value: pane.quickFilter
                    restoreMode: Binding.RestoreNone
                }
            }
        }

        // ── Priority-ordered rule list ──
        Flickable {
            id: listFlick

            objectName: "ruleListFlickable"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 120
            contentWidth: width
            contentHeight: pane.rules.length > 0 ? sectionList.implicitHeight + Metrics.space8 : emptyFilterCol.implicitHeight + Metrics.space24
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height

            T.ScrollBar.vertical: Style.ScrollBar {}

            RuleSectionList {
                id: sectionList

                x: Metrics.space6
                y: Metrics.space2
                width: listFlick.width - 2 * Metrics.space6 - (listFlick.contentHeight > listFlick.height ? Metrics.space8 : 0)
                visible: pane.rules.length > 0
                rules: pane.rules
                controller: pane.controller
                selectedRuleId: pane.selectedRuleId
                reorderingEnabled: true
                hostFlickable: pane.hostFlickable
                rowPadding: Metrics.space6
                onSelectRequested: ruleId => pane.selectRequested(ruleId)
                onToggleRequested: (ruleId, enabled) => pane.toggleRequested(ruleId, enabled)
                onDuplicateRequested: ruleId => pane.duplicateRequested(ruleId)
                onDeleteRequested: ruleId => pane.deleteRequested(ruleId)
            }

            Column {
                id: emptyFilterCol

                objectName: "ruleListFilterEmpty"
                anchors.centerIn: parent
                width: Math.max(0, listFlick.width - 2 * Metrics.space16)
                visible: pane.rules.length === 0 && pane.totalRuleCount > 0
                spacing: Metrics.space8

                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    textFormat: Text.PlainText
                    text: PlacementI18n.i18n("No rules match the current filter")
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textBody
                    font.weight: Metrics.weightBody
                }

                PushButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    flat: true
                    text: PlacementI18n.i18n("Clear filter")
                    onClicked: pane.clearSearchAndFilters()
                }
            }
        }

        // ── Footer: New rule button ──
        Item {
            id: footerBar

            Layout.fillWidth: true
            implicitHeight: newRuleButton.implicitHeight + 2 * Metrics.space12 + Metrics.lineWidth

            Rectangle {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: Metrics.lineWidth
                color: Theme.line
            }

            PushButton {
                id: newRuleButton

                objectName: "addRuleButton"
                anchors.left: parent.left
                anchors.leftMargin: Metrics.space12
                anchors.verticalCenter: parent.verticalCenter
                text: PlacementI18n.i18n("New rule")
                icon.name: "plus"
                Accessible.name: PlacementI18n.i18n("Add a new rule")
                onClicked: pane.addRuleRequested()
            }
        }
    }
}
