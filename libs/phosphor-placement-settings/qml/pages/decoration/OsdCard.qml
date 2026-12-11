// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief On-Screen Display settings card for the General settings page.
 *
 * Contains OSD toggle, style, and overlay display mode settings.
 *
 * Required properties:
 *   - controller: the ConfigPage of the host page, for the picker options
 *   - appSettings: the settings backend object
 */
Item {
    id: osdRoot

    required property QtObject controller
    required property var appSettings

    Layout.fillWidth: true
    implicitHeight: osdCard.implicitHeight

    SettingsCard {
        id: osdCard

        anchors.fill: parent
        headerText: PlacementI18n.i18n("On-Screen Display")
        collapsible: true
        searchAnchor: "onScreenDisplay"

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            SettingsRow {
                title: PlacementI18n.i18n("Layout switch OSD")
                searchAnchor: "osdOnLayoutSwitch"
                description: PlacementI18n.i18n("Show notification when switching between zone layouts")

                SettingsSwitch {
                    checked: osdRoot.appSettings.showOsdOnLayoutSwitch
                    accessibleName: PlacementI18n.i18n("Show OSD on layout switch")
                    onToggled: function (newValue) {
                        osdRoot.appSettings.showOsdOnLayoutSwitch = newValue;
                    }
                }
            }

            SettingsSeparator {}

            SettingsRow {
                title: PlacementI18n.i18n("Desktop switch OSD")
                searchAnchor: "osdOnDesktopSwitch"
                description: PlacementI18n.i18n("Show notification on virtual desktop change, activity change, and daemon startup")

                SettingsSwitch {
                    checked: osdRoot.appSettings.showOsdOnDesktopSwitch
                    accessibleName: PlacementI18n.i18n("Show OSD on desktop switch")
                    onToggled: function (newValue) {
                        osdRoot.appSettings.showOsdOnDesktopSwitch = newValue;
                    }
                }
            }

            SettingsSeparator {}

            SettingsRow {
                title: PlacementI18n.i18n("Keyboard navigation OSD")
                searchAnchor: "navigationOsd"
                description: PlacementI18n.i18n("Show notification when moving windows with keyboard shortcuts")

                SettingsSwitch {
                    checked: osdRoot.appSettings.showNavigationOsd
                    accessibleName: PlacementI18n.i18n("Show keyboard navigation OSD")
                    onToggled: function (newValue) {
                        osdRoot.appSettings.showNavigationOsd = newValue;
                    }
                }
            }

            SettingsSeparator {}

            SettingsRow {
                title: PlacementI18n.i18n("OSD style")
                searchAnchor: "osdStyle"
                description: PlacementI18n.i18n("Visual style of on-screen notifications")

                WideComboBox {
                    id: osdStyleCombo

                    readonly property bool anyOsdEnabled: osdRoot.appSettings.showOsdOnLayoutSwitch || osdRoot.appSettings.showOsdOnDesktopSwitch || osdRoot.appSettings.showNavigationOsd

                    Accessible.name: PlacementI18n.i18n("OSD style")
                    enabled: osdStyleCombo.anyOsdEnabled
                    textRole: "text"
                    valueRole: "value"
                    // Value-keyed rather than index-keyed: the stored enum no
                    // longer has to match this list's ordering.
                    storedValue: osdRoot.appSettings.osdStyle
                    model: osdRoot.controller.options("osdStyle")
                    onActivated: osdRoot.appSettings.osdStyle = currentValue
                }
            }

            SettingsSeparator {}

            SettingsRow {
                title: PlacementI18n.i18n("Overlay style")
                searchAnchor: "overlayDisplayMode"
                description: PlacementI18n.i18n("How zones appear while dragging a window")

                WideComboBox {
                    Accessible.name: PlacementI18n.i18n("Overlay style")
                    textRole: "text"
                    valueRole: "value"
                    storedValue: osdRoot.appSettings.overlayDisplayMode
                    model: osdRoot.controller.options("overlayDisplayMode")
                    onActivated: osdRoot.appSettings.overlayDisplayMode = currentValue
                }
            }
        }
    }
}
