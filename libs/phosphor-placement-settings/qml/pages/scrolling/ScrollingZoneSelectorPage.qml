// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

// Scrolling → Strip Selector. The edge-triggered strip popup shown while
// dragging a window on a scrolling screen: enabled, trigger distance,
// on-screen position and preview size. It shares the Position and Preview
// size cards with Snapping > Zone Selector.
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage, with the data
    // scrollingZoneSelectorPageEntries() in pagedata.cpp, and the parts `scope`,
    // `overrides` and `previewSizes`. settingsApp is declared even though this
    // page does not read it: PageHost passes it to every such page, and
    // assigning it to a page that lacks the property logs an error.
    required property QtObject controller
    required property ApplicationController settingsApp

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        ScrollingZoneSelectorSection {
            Layout.fillWidth: true
            controller: root.controller
            screenAspectRatio: Screen.width > 0 && Screen.height > 0 ? (Screen.width / Screen.height) : (16 / 9)
        }
    }
}
