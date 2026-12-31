// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Settings
import org.phosphor.placementsettings

// Scrolling > Window: drag re-insert triggers, edge auto-scroll, drop
// indicator, window handling, per-monitor strip direction, and focus/view.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            ScrollingDragInsertCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            ScrollingEdgeScrollCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            ScrollingDropIndicatorCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            ScrollingWindowHandlingCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            ScrollingStripDirectionCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }

            ScrollingFocusCard {
                width: parent.width
                controller: root.controller
                scroller: scroller
            }
        }
    }
}
