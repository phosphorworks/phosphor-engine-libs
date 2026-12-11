// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

// Snapping → Zone Selector. The edge-triggered layout-picker popup: enabled,
// trigger distance, on-screen position, arrangement and preview size. Kept as a
// single page (not split into Behavior/Appearance) because its behavior is just the
// enable toggle + trigger distance, too small to warrant its own page. Gaps
// moved to Window → Appearance; the per-screen popup overrides are scoped by the
// header scope chip on each of ZoneSelectorSection's per-monitor cards.
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage, with the data
    // snappingZoneSelectorPageEntries() in pagedata.cpp, and the parts `scope`,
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

        ZoneSelectorSection {
            Layout.fillWidth: true
            controller: root.controller
            screenAspectRatio: Screen.width > 0 && Screen.height > 0 ? (Screen.width / Screen.height) : (16 / 9)
        }
    }
}
