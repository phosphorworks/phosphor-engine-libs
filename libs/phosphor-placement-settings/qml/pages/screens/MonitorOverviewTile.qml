// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief One monitor tile in the RulesPage MONITORS strip.
 *
 * Visual style mirrors `DisplayMap`'s per-screen tile (monitor icon rotated
 * for portrait, display label, "Primary" badge), with a caption row carrying
 * the rule-count and assignment summary.
 *
 * Clicking the tile filters the rule list to that monitor; clicking the
 * active tile again clears the filter (the parent decides the semantics).
 */
T.AbstractButton {
    id: tile

    /// Full screen map from the screen list of the host page (displayLabel,
    /// connectorName, isPrimary, width/height, etc.).
    required property var screenData
    /// Rule-related data: `{ screenId, layoutName, engineEnabled, ruleCount,
    /// assigned, locked }` from `RuleController.monitorOverview(screens,
    /// screenStates)`.
    property var tileData: undefined
    /// True when this tile is the active monitor filter.
    property bool selected: false
    readonly property bool _assigned: tile.tileData !== undefined && tile.tileData.assigned === true
    readonly property bool _isPortrait: (tile.screenData.width || 0) > 0 && (tile.screenData.height || 0) > 0 && tile.screenData.height > tile.screenData.width
    readonly property int _ruleCount: (tile.tileData !== undefined && tile.tileData.ruleCount !== undefined ? Number(tile.tileData.ruleCount) : 0) || 0
    readonly property bool _isPrimary: tile.screenData.isPrimary === true
    /// True when a LockContext rule pins this monitor's layout. Drives the lock badge.
    readonly property bool _locked: tile.tileData !== undefined && tile.tileData.locked === true

    implicitWidth: content.implicitWidth + 2 * Metrics.space16
    implicitHeight: content.implicitHeight + 2 * Metrics.space8
    hoverEnabled: true
    checked: tile.selected
    Accessible.role: Accessible.CheckBox
    Accessible.name: PlacementI18n.i18n("Filter rules to monitor %1", monitorLabel.text)
    Accessible.checked: tile.selected
    Keys.onReturnPressed: tile.clicked()
    Keys.onEnterPressed: tile.clicked()

    background: Rectangle {
        radius: Metrics.radiusControl
        color: tile.selected ? Theme.tint(Theme.accent, 0.16) : tile.hovered ? Theme.track : Theme.field
        border.width: tile.selected ? Metrics.focusWidth : Metrics.lineWidth
        border.color: tile.selected ? Theme.accent : Theme.line

        Behavior on color {
            Tint {}
        }
        Behavior on border.color {
            Tint {}
        }

        FocusRing {
            target: tile
            around: parent.radius
        }
    }

    contentItem: Item {
        Column {
            id: content

            anchors.centerIn: parent
            spacing: Metrics.space4

            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                name: "screen"
                size: Metrics.iconLarge
                color: tile.selected ? Theme.text : Theme.muted
                rotation: tile._isPortrait ? 90 : 0
            }

            Text {
                id: monitorLabel

                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(implicitWidth, 240)
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: tile.screenData.displayLabel || tile.screenData.name || (tile.tileData ? tile.tileData.screenId : "") || PlacementI18n.i18n("Unknown monitor")
                textFormat: Text.PlainText
                color: tile.selected ? Theme.text : Theme.muted
                font.family: Metrics.fontUi
                font.pixelSize: Metrics.textLabel
                font.weight: tile.selected ? Metrics.weightStrong : Metrics.weightBody
            }

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                implicitWidth: primaryLabel.implicitWidth + Metrics.space8
                implicitHeight: primaryLabel.implicitHeight + Metrics.space2
                width: implicitWidth
                height: implicitHeight
                radius: height / 2
                color: tile._isPrimary ? Theme.tint(Theme.accent, 0.22) : "transparent"

                Text {
                    id: primaryLabel

                    anchors.centerIn: parent
                    text: PlacementI18n.i18n("Primary")
                    textFormat: Text.PlainText
                    color: Theme.accent
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textCaption
                    font.weight: Metrics.weightStrong
                    opacity: tile._isPrimary ? 1 : 0
                    Accessible.ignored: !tile._isPrimary
                }
            }

            // Rule-count / assignment caption.
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Metrics.space4

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    visible: tile._locked
                    name: "lock"
                    size: Metrics.iconSmall
                    color: Theme.muted
                    Accessible.name: PlacementI18n.i18nc("@info:accessibility monitor tile", "Layout locked")
                }

                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: tile._assigned ? (tile.tileData.engineEnabled ? "grid" : "close") : "minus"
                    size: Metrics.iconSmall
                    color: Theme.muted
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.min(implicitWidth, 210)
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textCaption
                    font.weight: Metrics.weightBody
                    text: {
                        const n = tile._ruleCount;
                        const countLabel = n === 1 ? PlacementI18n.i18n("1 rule") : PlacementI18n.i18n("%1 rules", n);
                        if (!tile._assigned)
                            return PlacementI18n.i18nc("@label monitor caption", "%1 \u00b7 %2", PlacementI18n.i18n("Not assigned"), countLabel);

                        if (!tile.tileData.engineEnabled)
                            return PlacementI18n.i18nc("@label monitor caption", "%1 \u00b7 %2", PlacementI18n.i18n("Engine off"), countLabel);

                        if (tile.tileData.layoutName && tile.tileData.layoutName.length > 0)
                            return PlacementI18n.i18nc("@label monitor caption", "%1 \u00b7 %2", tile.tileData.layoutName, countLabel);

                        return countLabel;
                    }
                }
            }
        }
    }
}
