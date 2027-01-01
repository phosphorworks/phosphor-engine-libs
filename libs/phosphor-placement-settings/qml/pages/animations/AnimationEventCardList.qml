// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

/**
 * Standalone SettingsFlickable hosting a viewport-virtualized
 * AnimationEventCardColumn (used by AnimationsSimplePage).
 */
SettingsFlickable {
    id: page

    required property QtObject controller
    required property PhosphorControl.ApplicationController settingsApp

    property alias eventModel: col.eventModel
    property alias headerText: col.headerText
    property alias headerComponent: col.headerComponent
    property alias simpleTiming: col.simpleTiming

    contentWidth: width
    naturalContentHeight: col.implicitHeight + 2 * Metrics.pageMargin

    AnimationEventCardColumn {
        id: col

        x: page.centeredContentX
        y: Metrics.space8
        width: page.centeredContentWidth
        controller: page.controller
        settingsApp: page.settingsApp
        anchorHost: page
    }
}
