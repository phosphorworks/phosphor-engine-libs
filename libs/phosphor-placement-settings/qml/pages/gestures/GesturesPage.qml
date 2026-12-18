// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

SettingsFlickable {
    id: root

    required property QtObject controller
    required property ApplicationController settingsApp

    readonly property QtObject gestures: root.controller.parts.gestures

    contentHeight: content.implicitHeight
    clip: true

    component GestureActionCombo: WideComboBox {
        id: combo

        required property string accessibleName
        required property string modeToken
        required property string typeToken
        required property int fingers
        required property string directionToken
        required property var optionsModel

        readonly property int revisionToken: root.gestures ? root.gestures.revision : 0

        Accessible.name: combo.accessibleName
        textRole: "text"
        valueRole: "value"
        model: combo.optionsModel
        storedValue: {
            void combo.revisionToken;
            if (!root.gestures)
                return "none";
            return root.gestures.actionFor(combo.modeToken, combo.typeToken, combo.fingers, combo.directionToken);
        }
        onActivated: {
            if (!root.gestures)
                return;
            root.gestures.setActionFor(combo.modeToken, combo.typeToken, combo.fingers, combo.directionToken, String(combo.currentValue));
        }
    }

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            type: Kirigami.MessageType.Warning
            visible: root.gestures !== null && root.gestures.hasKwinConflict && Boolean(root.controller.values.gesturesEnabled)
            text: PlacementI18n.i18n("Some bound 3-finger or 4-finger swipes or 3-finger pinches overlap KWin defaults for virtual desktops, Overview, and Zoom. Bound gestures override KWin on active screens.")
        }

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("General")
            searchAnchor: "gesturesGeneral"

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("Enable touchpad gestures")
                    searchAnchor: "gesturesEnabled"
                    description: PlacementI18n.i18n("Handle configured touchpad swipe, pinch, and hold gestures. Two-finger gestures always pass through to applications.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Enable touchpad gestures")
                        controller: root.controller
                        anchor: "gesturesEnabled"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Natural scroll panning")
                    searchAnchor: "gesturesNaturalScroll"
                    description: PlacementI18n.i18n("Move the scrolling strip in the direction your fingers move during continuous panning.")

                    ConfigSwitch {
                        accessibleName: PlacementI18n.i18n("Natural scroll panning")
                        controller: root.controller
                        anchor: "gesturesNaturalScroll"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Swipe distance threshold")
                    searchAnchor: "gesturesSwipeThreshold"
                    description: PlacementI18n.i18n("Cumulative gesture distance required before a discrete swipe triggers its action.")

                    ConfigSpinBox {
                        accessibleName: PlacementI18n.i18n("Swipe distance threshold")
                        controller: root.controller
                        anchor: "gesturesSwipeThreshold"
                        editable: true
                        stepSize: 5
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Axis-lock deadzone")
                    searchAnchor: "gesturesAxisLockDeadzone"
                    description: PlacementI18n.i18n("Initial movement distance required before locking a swipe to horizontal or vertical motion.")

                    ConfigSpinBox {
                        accessibleName: PlacementI18n.i18n("Axis-lock deadzone")
                        controller: root.controller
                        anchor: "gesturesAxisLockDeadzone"
                        editable: true
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Pinch scale threshold")
                    searchAnchor: "gesturesPinchThreshold"
                    description: PlacementI18n.i18n("Scale change required before a pinch triggers its action.")

                    ConfigPercentSlider {
                        accessibleName: PlacementI18n.i18n("Pinch scale threshold")
                        controller: root.controller
                        anchor: "gesturesPinchThreshold"
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("Pan sensitivity")
                    searchAnchor: "gesturesPanSensitivity"
                    description: PlacementI18n.i18n("Speed multiplier applied to finger motion during continuous scrolling strip panning.")

                    ConfigPercentSlider {
                        accessibleName: PlacementI18n.i18n("Pan sensitivity")
                        controller: root.controller
                        anchor: "gesturesPanSensitivity"
                    }
                }
            }
        }

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Scrolling mode")
            searchAnchor: "gesturesScrolling"

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger swipe along strip")
                    description: PlacementI18n.i18n("Action for a 3-finger swipe along the strip axis.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger swipe along strip")
                        modeToken: "scroll"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "along_axis"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Pan scrolling strip (1:1)"),
                                "value": "scroll.pan_strip"
                            },
                            {
                                "text": PlacementI18n.i18n("Step column focus"),
                                "value": "scroll.focus_next"
                            },
                            {
                                "text": PlacementI18n.i18n("Move active column"),
                                "value": "scroll.move_column_next"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger swipe across strip")
                    description: PlacementI18n.i18n("Action for a 3-finger swipe perpendicular to the strip axis.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger swipe across strip")
                        modeToken: "scroll"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "perpendicular_axis"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Focus window in column"),
                                "value": "scroll.focus_window_next"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle column tabs"),
                                "value": "scroll.cycle_tabs"
                            },
                            {
                                "text": PlacementI18n.i18n("Consume or expel window"),
                                "value": "scroll.consume_or_expel"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("4-finger swipe along strip")
                    description: PlacementI18n.i18n("Action for a 4-finger swipe along the strip axis.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 4-finger swipe along strip")
                        modeToken: "scroll"
                        typeToken: "swipe"
                        fingers: 4
                        directionToken: "along_axis"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Move active column"),
                                "value": "scroll.move_column_next"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap active column"),
                                "value": "scroll.swap_column"
                            },
                            {
                                "text": PlacementI18n.i18n("Jump to first column"),
                                "value": "scroll.focus_first"
                            },
                            {
                                "text": PlacementI18n.i18n("Jump to last column"),
                                "value": "scroll.focus_last"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger pinch in")
                    description: PlacementI18n.i18n("Action when pinching inward with 3 fingers in Scrolling mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger pinch in")
                        modeToken: "scroll"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_in"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle narrower column width"),
                                "value": "scroll.cycle_width_narrower"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle full-width column"),
                                "value": "scroll.toggle_maximize_column"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "scroll.toggle_float"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger pinch out")
                    description: PlacementI18n.i18n("Action when pinching outward with 3 fingers in Scrolling mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Scrolling mode: 3-finger pinch out")
                        modeToken: "scroll"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_out"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle wider column width"),
                                "value": "scroll.cycle_width_wider"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle full-width column"),
                                "value": "scroll.toggle_maximize_column"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "scroll.toggle_float"
                            }
                        ]
                    }
                }
            }
        }

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Tiling mode")
            searchAnchor: "gesturesAutotiling"

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger directional swipe")
                    description: PlacementI18n.i18n("Action for 3-finger left, right, up, and down swipes in Tiling mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Tiling mode: 3-finger directional swipe")
                        modeToken: "autotile"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "any"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Focus neighboring tile"),
                                "value": "tile.focus_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap with neighboring tile"),
                                "value": "tile.swap_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Rotate layout"),
                                "value": "tile.rotate_layout"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("4-finger directional swipe")
                    description: PlacementI18n.i18n("Action for 4-finger directional swipes in Tiling mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Tiling mode: 4-finger directional swipe")
                        modeToken: "autotile"
                        typeToken: "swipe"
                        fingers: 4
                        directionToken: "any"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap with neighboring tile"),
                                "value": "tile.swap_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle tiling algorithm"),
                                "value": "tile.cycle_algorithm"
                            },
                            {
                                "text": PlacementI18n.i18n("Move window to master"),
                                "value": "tile.move_to_master"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger pinch in")
                    description: PlacementI18n.i18n("Action when pinching inward with 3 fingers in Tiling mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Tiling mode: 3-finger pinch in")
                        modeToken: "autotile"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_in"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Decrease master split ratio"),
                                "value": "tile.decrease_master_ratio"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle monocle layout"),
                                "value": "tile.toggle_monocle"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "tile.toggle_float"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger pinch out")
                    description: PlacementI18n.i18n("Action when pinching outward with 3 fingers in Tiling mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Tiling mode: 3-finger pinch out")
                        modeToken: "autotile"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_out"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Increase master split ratio"),
                                "value": "tile.increase_master_ratio"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle monocle layout"),
                                "value": "tile.toggle_monocle"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "tile.toggle_float"
                            }
                        ]
                    }
                }
            }
        }

        SettingsCard {
            Layout.fillWidth: true
            headerText: PlacementI18n.i18n("Snapping mode")
            searchAnchor: "gesturesSnapping"

            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger directional swipe")
                    description: PlacementI18n.i18n("Action for 3-finger left, right, up, and down swipes in Snapping mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Snapping mode: 3-finger directional swipe")
                        modeToken: "snap"
                        typeToken: "swipe"
                        fingers: 3
                        directionToken: "any"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Focus adjacent zone"),
                                "value": "snap.focus_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Move window to adjacent zone"),
                                "value": "snap.move_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Swap window with adjacent zone"),
                                "value": "snap.swap_direction"
                            },
                            {
                                "text": PlacementI18n.i18n("Expand across neighboring zones"),
                                "value": "snap.expand_across_zones"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("4-finger horizontal swipe")
                    description: PlacementI18n.i18n("Action for 4-finger horizontal swipes in Snapping mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Snapping mode: 4-finger horizontal swipe")
                        modeToken: "snap"
                        typeToken: "swipe"
                        fingers: 4
                        directionToken: "along_axis"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Cycle windows in active zone"),
                                "value": "snap.cycle_zone_windows"
                            },
                            {
                                "text": PlacementI18n.i18n("Switch zone layout"),
                                "value": "snap.switch_layout"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger pinch in")
                    description: PlacementI18n.i18n("Action when pinching inward with 3 fingers in Snapping mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Snapping mode: 3-finger pinch in")
                        modeToken: "snap"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_in"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle zone overlay"),
                                "value": "snap.toggle_overlay"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "snap.toggle_float"
                            }
                        ]
                    }
                }

                SettingsSeparator {}

                SettingsRow {
                    title: PlacementI18n.i18n("3-finger pinch out")
                    description: PlacementI18n.i18n("Action when pinching outward with 3 fingers in Snapping mode.")

                    GestureActionCombo {
                        accessibleName: PlacementI18n.i18n("Snapping mode: 3-finger pinch out")
                        modeToken: "snap"
                        typeToken: "pinch"
                        fingers: 3
                        directionToken: "pinch_out"
                        optionsModel: [
                            {
                                "text": PlacementI18n.i18n("Unbound"),
                                "value": "none"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle zone overlay"),
                                "value": "snap.toggle_overlay"
                            },
                            {
                                "text": PlacementI18n.i18n("Toggle float"),
                                "value": "snap.toggle_float"
                            }
                        ]
                    }
                }
            }
        }
    }
}
