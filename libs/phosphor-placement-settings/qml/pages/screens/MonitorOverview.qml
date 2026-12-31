// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Read-only monitor overview strip at the top of RulesPage.
 *
 * Iterates the screen list of the host page so the visual treatment (icon +
 * displayLabel + Primary badge) matches the canonical `DisplayMap`
 * used elsewhere in the module. Per-monitor rule data comes from
 * `RuleController.monitorOverview(screens)`, whose tiles are keyed by each
 * screen's `name`, with a `screenId` fallback for a nameless output (a
 * screen with neither is omitted).
 *
 * Clicking a tile sets the page's monitor filter; clicking the active tile
 * again clears it.
 */
Item {
    id: overview

    /// The full screen list of the host page (the daemon's screens): drives the
    /// list of tiles and supplies the rich metadata (displayLabel,
    /// connectorName, isPrimary, width/height).
    required property var screens
    /// `RuleController.monitorOverview()` output: rule-related summary
    /// per screen.
    required property var tiles
    /// The currently-selected monitor filter (empty = no filter).
    property string selectedScreenId: ""
    /// Indexed by each tile's `screenId` field (which the controller sets to
    /// the screen's `name`, or `screenId` when the name is empty) for O(1)
    /// lookup by `screen.name` during rendering.
    readonly property var _tilesByScreenId: {
        const map = {};
        if (!overview.tiles)
            return map;

        for (let i = 0; i < overview.tiles.length; ++i) {
            const t = overview.tiles[i];
            if (t && t.screenId)
                map[t.screenId] = t;
        }
        return map;
    }

    signal monitorSelected(string screenId)

    /// Resolve the tile entry for a given screen. Tiles are keyed by the
    /// screen's `name`, with a `screenId` fallback for a nameless output.
    function _tileForScreen(screen) {
        return screen ? (overview._tilesByScreenId[screen.name] || overview._tilesByScreenId[screen.screenId]) : undefined;
    }

    implicitWidth: tileRow.implicitWidth
    implicitHeight: tileRow.implicitHeight

    Row {
        id: tileRow

        anchors.horizontalCenter: parent.horizontalCenter
        spacing: Metrics.space12

        Repeater {
            model: overview.screens

            MonitorOverviewTile {
                required property var modelData
                required property int index

                // Key by name with a screenId fallback (matching the
                // controller's tile keying and `_tileForScreen`), so a
                // nameless output can still be selected/filtered.
                readonly property string _key: modelData.name || modelData.screenId || ""

                objectName: "monitorOverviewTile_" + index
                screenData: modelData
                tileData: overview._tileForScreen(modelData)
                selected: _key !== "" && overview.selectedScreenId === _key
                onClicked: {
                    // Click the active tile to clear the filter.
                    overview.monitorSelected(overview.selectedScreenId === _key ? "" : _key);
                }
            }
        }
    }
}
