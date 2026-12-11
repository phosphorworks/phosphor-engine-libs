// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPageController: each setting is bound
    // by its anchor through `controller.values`, and its range and default
    // come from `controller.meta()`. The data of the page (anchor, key and
    // section of each setting) is editorPageEntries() in pagedata.cpp.
    // settingsApp is declared even though this page does not read it:
    // PageHost passes it to every such page, and assigning it to a page that
    // lacks the property logs an error on every build.
    required property QtObject controller
    required property ApplicationController settingsApp

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // =================================================================
        // KEYBOARD SHORTCUTS CARD
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: shortcutsCard.implicitHeight

            SettingsCard {
                id: shortcutsCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Keyboard Shortcuts")
                searchAnchor: "editorShortcuts"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    SettingsRow {
                        title: PlacementI18n.i18n("Duplicate zone")
                        searchAnchor: "editorDuplicateShortcut"
                        description: PlacementI18n.i18n("Clone the currently selected zone")

                        ConfigShortcutField {
                            accessibleName: PlacementI18n.i18n("Duplicate zone")
                            controller: root.controller
                            anchor: "editorDuplicateShortcut"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Split horizontally")
                        searchAnchor: "editorSplitHorizontalShortcut"
                        description: PlacementI18n.i18n("Divide selected zone into left and right halves")

                        ConfigShortcutField {
                            accessibleName: PlacementI18n.i18n("Split horizontally")
                            controller: root.controller
                            anchor: "editorSplitHorizontalShortcut"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Split vertically")
                        searchAnchor: "editorSplitVerticalShortcut"
                        description: PlacementI18n.i18n("Divide selected zone into top and bottom halves")

                        ConfigShortcutField {
                            accessibleName: PlacementI18n.i18n("Split vertically")
                            controller: root.controller
                            anchor: "editorSplitVerticalShortcut"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Fill space")
                        searchAnchor: "editorFillShortcut"
                        description: PlacementI18n.i18n("Expand selected zone to fill surrounding empty area")

                        ConfigShortcutField {
                            accessibleName: PlacementI18n.i18n("Fill space")
                            controller: root.controller
                            anchor: "editorFillShortcut"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Reset shortcuts")
                        searchAnchor: "editorResetShortcuts"
                        description: PlacementI18n.i18n("Restore all editor shortcuts to their default values")

                        Button {
                            text: PlacementI18n.i18n("Reset to defaults")
                            icon.name: "edit-reset"
                            onClicked: root.controller.resetSection("editorShortcuts")
                        }
                    }
                }
            }
        }

        // =================================================================
        // SNAPPING CARD
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: snappingCard.implicitHeight

            SettingsCard {
                id: snappingCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Snapping")
                searchAnchor: "editorSnapping"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    // ── Snap Behavior ──────────────────────────────────────
                    SettingsRow {
                        title: PlacementI18n.i18n("Grid snapping")
                        searchAnchor: "editorGridSnapping"
                        description: PlacementI18n.i18n("Snap zones to a grid while dragging or resizing")

                        ConfigSwitch {
                            accessibleName: PlacementI18n.i18n("Enable grid snapping")
                            controller: root.controller
                            anchor: "editorGridSnapping"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Edge snapping")
                        searchAnchor: "editorEdgeSnapping"
                        description: PlacementI18n.i18n("Snap zones to edges of neighboring zones")

                        ConfigSwitch {
                            accessibleName: PlacementI18n.i18n("Enable edge snapping")
                            controller: root.controller
                            anchor: "editorEdgeSnapping"
                        }
                    }

                    SettingsSeparator {}

                    // ── Grid Intervals ─────────────────────────────────────
                    SettingsRow {
                        title: PlacementI18n.i18n("Grid interval X")
                        searchAnchor: "editorSnapIntervalX"
                        description: PlacementI18n.i18n("Horizontal grid spacing as percentage of screen width")

                        ConfigPercentSlider {
                            accessibleName: PlacementI18n.i18n("Grid interval X")
                            controller: root.controller
                            anchor: "editorSnapIntervalX"
                        }
                    }

                    SettingsSeparator {}

                    SettingsRow {
                        title: PlacementI18n.i18n("Grid interval Y")
                        searchAnchor: "editorSnapIntervalY"
                        description: PlacementI18n.i18n("Vertical grid spacing as percentage of screen height")

                        ConfigPercentSlider {
                            accessibleName: PlacementI18n.i18n("Grid interval Y")
                            controller: root.controller
                            anchor: "editorSnapIntervalY"
                        }
                    }

                    SettingsSeparator {}

                    // ── Modifier ───────────────────────────────────────────
                    SettingsRow {
                        title: PlacementI18n.i18n("Override modifier")
                        searchAnchor: "editorSnapOverrideModifier"
                        description: PlacementI18n.i18n("Hold this key to temporarily bypass snap behavior")

                        ConfigModifierComboBox {
                            accessibleName: PlacementI18n.i18n("Override modifier")
                            controller: root.controller
                            anchor: "editorSnapOverrideModifier"
                        }
                    }
                }
            }
        }

        // =================================================================
        // FILL ON DROP CARD
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: fillOnDropCard.implicitHeight

            SettingsCard {
                id: fillOnDropCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Fill on Drop")
                searchAnchor: "editorFillOnDrop"
                showToggle: true
                toggleChecked: root.controller.values.editorFillOnDrop
                onToggleClicked: checked => {
                    root.controller.values.editorFillOnDrop = checked;
                }

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    SettingsRow {
                        title: PlacementI18n.i18n("Modifier key")
                        searchAnchor: "editorFillOnDropModifier"
                        description: PlacementI18n.i18n("Hold this key while dropping a zone to expand it into available space")

                        ConfigModifierComboBox {
                            accessibleName: PlacementI18n.i18n("Fill on drop modifier key")
                            controller: root.controller
                            anchor: "editorFillOnDropModifier"
                        }
                    }
                }
            }
        }

        // =================================================================
        // APPEARANCE CARD
        // =================================================================
        Item {
            Layout.fillWidth: true
            implicitHeight: appearanceCard.implicitHeight

            SettingsCard {
                id: appearanceCard

                anchors.fill: parent
                headerText: PlacementI18n.i18n("Appearance")
                searchAnchor: "editorAppearance"
                collapsible: true

                contentItem: ColumnLayout {
                    spacing: Kirigami.Units.smallSpacing

                    SettingsRow {
                        title: PlacementI18n.i18n("Background opacity")
                        searchAnchor: "editorBackgroundOpacity"
                        description: PlacementI18n.i18n("Lower values let more of the desktop show through behind the editor")

                        ConfigPercentSlider {
                            accessibleName: PlacementI18n.i18n("Background opacity")
                            controller: root.controller
                            anchor: "editorBackgroundOpacity"
                        }
                    }
                }
            }
        }
    }
}
