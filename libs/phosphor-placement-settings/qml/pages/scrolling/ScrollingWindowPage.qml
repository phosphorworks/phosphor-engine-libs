// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.control
import org.phosphor.placementsettings

/**
 * @brief Scrolling → Window: how the strip treats windows (placement,
 * minimum sizes, restore, sticky handling, adjust steps) plus focus and the
 * viewport rows that follow it. The peer of the Tiling and Snapping → Window
 * pages; one of the three advanced scrolling leaves (Columns / Tabs /
 * Window). The Window Handling, Strip direction and Focus cards are the
 * shared components the simple page also hosts, in that order (the Strip
 * direction card carries the per-monitor scope chip on both tiers). The
 * triggers card, ScrollingDragInsertCard, appears only on this advanced leaf
 * (the page's tier, not a card flag), matching the tiling twin. The Edge
 * auto-scroll and Drop indicator cards follow it in that
 * order, because both only act during the drag those triggers arm: the first
 * scrolls the strip while the drag is held at an edge, and the second paints
 * the target it is aiming at.
 */
SettingsFlickable {
    id: root

    // PageHost sets both before the page's bindings run, because this page's
    // registry entry passes context (PageRegistry::Entry::passesContext).
    // `controller` is this page's ConfigPage, with the data
    // scrollingWindowPageEntries() in pagedata.cpp. The cards bind each setting
    // by its anchor through it, and the trigger lists through its `triggers`
    // part (ScrollingTriggers). The Strip direction card binds its setting
    // through the `scope` and `overrides` parts of this page, which
    // ScrollingStripDirectionCard reads from the controller. settingsApp is
    // declared even though this page does not read it: PageHost passes it to
    // every such page, and assigning it to a page that lacks the property logs
    // an error.
    required property QtObject controller
    required property ApplicationController settingsApp

    // PAGE-LEVEL for the drop-indicator color row, the same reason the Tabs
    // page hosts its own: a page rebuild while the dialog is open would
    // destroy a card-scoped dialog and tear the popup down under the user.
    ColorDialog {
        id: dropIndicatorColorDialog

        title: PlacementI18n.i18n("Choose Drop Indicator Color")
        // Alpha offered like every other color dialog. The border honors a
        // picked alpha directly; the fill's alpha is replaced by the Fill
        // opacity slider beside it, matching the snapping zone overlay's
        // fill, whose dialog also offers the channel while the opacity row
        // stays the one control that decides how solid the fill paints.
        options: ColorDialog.ShowAlphaChannel
    }

    // Hold the back and forward input of the window while the dialog is open,
    // so page stepping cannot swap the page out from under it. The same
    // pattern as RulesPage.
    readonly property bool anyModalOpen: dropIndicatorColorDialog.visible
    onAnyModalOpenChanged: {
        PlacementWindow.holdHistoryInput(root, root, anyModalOpen);
    }
    // Release the hold when the page goes (RulesPage's own teardown pattern).
    Component.onDestruction: {
        PlacementWindow.holdHistoryInput(root, root, false);
    }

    contentHeight: content.implicitHeight
    clip: true

    ColumnLayout {
        id: content

        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        ScrollingDragInsertCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        ScrollingEdgeScrollCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        ScrollingDropIndicatorCard {
            Layout.fillWidth: true
            controller: root.controller
            picker: dropIndicatorColorDialog
        }

        ScrollingWindowHandlingCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        ScrollingStripDirectionCard {
            Layout.fillWidth: true
            controller: root.controller
        }

        ScrollingFocusCard {
            Layout.fillWidth: true
            controller: root.controller
        }
    }
}
