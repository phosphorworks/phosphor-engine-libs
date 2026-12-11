// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief Strip selector popup settings section (scrolling screens), with
 * per-monitor overrides.
 *
 * The SCROLLING twin of ZoneSelectorSection, composed from the same shared
 * cards. There is no Layout Arrangement card: the strip popup renders one
 * horizontal row of column cards by construction (the strip axis is
 * horizontal), so Position and Preview Size are the whole surface.
 */
ColumnLayout {
    id: root

    // The ConfigPage of Scrolling > Strip Selector, with the data
    // scrollingZoneSelectorPageEntries() in pagedata.cpp. Its `scope` and
    // `overrides` parts give the per-monitor scope and the per-screen
    // overrides of the strip selector. The page gives its settings the same
    // anchors as Snapping > Zone Selector, so the two pages share the cards.
    required property QtObject controller
    // Screen aspect ratio for preview calculations (with safety check)
    property real screenAspectRatio: 16 / 9

    spacing: Kirigami.Units.largeSpacing

    PerScreenOverrideHelper {
        id: psHelper

        controller: root.controller
        // Shared app-wide scope — a monitor picked anywhere stays picked here.
        scope: root.controller.parts.scope
        overrides: root.controller.parts.overrides
    }

    Kirigami.InlineMessage {
        Layout.fillWidth: true
        type: Kirigami.MessageType.Information
        text: PlacementI18n.i18n("While dragging a window on a scrolling screen, move it to the configured screen edge to open a popup showing the current strip. Drop between two columns to insert a new column, onto a tabbed column to add the window as a tab, or onto the top or bottom half of a column to stack it there.")
        visible: true
    }

    SettingsRow {
        title: PlacementI18n.i18n("Strip selector popup")
        searchAnchor: "scrollingZoneSelectorEnabled"
        description: PlacementI18n.i18n("Show the current strip as drop targets when dragging windows to screen edges")

        ConfigSwitch {
            controller: root.controller
            anchor: "scrollingZoneSelectorEnabled"
            accessibleName: PlacementI18n.i18n("Enable strip selector popup")
        }
    }

    ZoneSelectorPositionCard {
        controller: root.controller
        scopeHelper: psHelper
        featureEnabled: root.controller.values.scrollingZoneSelectorEnabled
    }

    ZoneSelectorPreviewSizeCard {
        controller: root.controller
        scopeHelper: psHelper
        featureEnabled: root.controller.values.scrollingZoneSelectorEnabled
        screenAspectRatio: root.screenAspectRatio
    }
}
