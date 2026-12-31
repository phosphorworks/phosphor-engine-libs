// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief The first step of a new rule: the starting points.
 *
 * The templates give a rule with its actions. The subjects give a rule with
 * one condition. `newRule()` makes the rule of the selected tile.
 */
Column {
    id: root

    /// The RuleController. It supplies `ruleTemplates()` and the
    /// `newEmptyRule(subject)` / `newRuleFromTemplate(id)` constructors.
    required property var controller
    property string selectedKind: ""
    property string selectedId: ""

    // Cached, because `ruleTemplates()` makes a new list for each call.
    readonly property var _sections: [
        {
            "kind": "template",
            "text": PlacementI18n.i18n("Quick start"),
            "entries": root.controller.ruleTemplates()
        },
        {
            "kind": "subject",
            "text": PlacementI18n.i18n("Or start with a condition"),
            "entries": [
                {
                    "id": "monitor",
                    "label": PlacementI18n.i18n("Monitor"),
                    "description": PlacementI18n.i18n("Assign a layout or engine to a monitor context.")
                },
                {
                    "id": "desktop",
                    "label": PlacementI18n.i18n("Desktop"),
                    "description": PlacementI18n.i18n("Assign a layout or engine to a virtual desktop.")
                },
                {
                    "id": "activity",
                    "label": PlacementI18n.i18n("Activity"),
                    "description": PlacementI18n.i18n("Assign a layout or engine to a Plasma activity.")
                },
                {
                    "id": "application",
                    "label": PlacementI18n.i18n("Application"),
                    "description": PlacementI18n.i18n("Float, exclude or tweak windows of a specific app.")
                },
                {
                    "id": "animation",
                    "label": PlacementI18n.i18n("Animation"),
                    "description": PlacementI18n.i18n("Override duration, curve or shader for an animation event.")
                },
                {
                    "id": "custom",
                    "label": PlacementI18n.i18n("Custom"),
                    "description": PlacementI18n.i18n("Build a composite AND / OR / NOT match expression.")
                }
            ]
        }
    ]

    /// The user chose the selected tile and wants the next step.
    signal activated

    function clear(): void {
        root.selectedKind = "";
        root.selectedId = "";
    }

    function newRule(): var {
        return root.selectedKind === "template" ? root.controller.newRuleFromTemplate(root.selectedId) : root.controller.newEmptyRule(root.selectedId);
    }

    spacing: Metrics.gapSection

    Repeater {
        model: root._sections

        SettingSection {
            id: section

            required property var modelData

            visible: section.modelData.entries.length > 0
            text: section.modelData.text

            Flow {
                id: tiles

                width: parent.width
                spacing: Metrics.gap

                Repeater {
                    model: section.modelData.entries

                    RuleStartTile {
                        id: tile

                        required property var modelData

                        function select(): void {
                            root.selectedKind = section.modelData.kind;
                            root.selectedId = tile.modelData.id;
                        }

                        objectName: "ruleStart_" + tile.modelData.id
                        width: Math.floor((tiles.width - Metrics.gap) / 2)
                        label: tile.modelData.label
                        description: tile.modelData.description
                        selected: root.selectedKind === section.modelData.kind && root.selectedId === tile.modelData.id
                        onClicked: tile.select()
                        onActivated: {
                            tile.select();
                            root.activated();
                        }
                    }
                }
            }
        }
    }
}
