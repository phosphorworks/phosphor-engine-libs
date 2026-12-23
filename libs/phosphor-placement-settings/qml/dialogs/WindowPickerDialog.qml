// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings

/**
 * @brief Dialog for picking from currently running windows
 *
 * Shows a filterable list of running windows with their window class and
 * caption. Emits picked(value) when a window is selected. Hosted by the
 * Rules page (RulesPage); MatchLeafEditor calls the
 * appropriate openFor* helper based on the match leaf's Field so the
 * user can pick an AppId / WindowClass / DesktopFile / Title without
 * typing it.
 */
Kirigami.Dialog {
    id: dialog

    // The RunningWindows part of the Rules page: cached() and request().
    required property QtObject runningWindows
    /// Picker mode. `"apps"` returns the short name of the window's app id,
    /// `"classes"` the window class exactly as the WindowClass rule field
    /// compares it ("resourceName resourceClass"), `"desktopFiles"` the full
    /// `.desktop` basename, and `"titles"` the window caption. A row with no
    /// value for the current mode (no app id or class in apps and classes,
    /// no desktop file in desktopFiles) renders as a disabled placeholder,
    /// so the user can still see which window it is. Titles mode is the
    /// exception: the effect never lists a window with no class and no
    /// caption, and titles mode filters out the rest that lack a caption.
    /// Drives the title, the row's primary text, and the value passed to
    /// `picked`.
    property string mode: "apps"
    property var windowList: []
    // Set by the Connections block below when the part signals a
    // timeout (KWin effect unloaded / unresponsive). Cleared on every
    // successful reply. Drives the placeholder-message error state.
    property bool requestTimedOut: false

    signal picked(string value)

    // Derive a short app name from windowClass when appName is not available
    // X11: "resourceName resourceClass" → first part (e.g., "dolphin")
    // Wayland app_id: "org.kde.dolphin" → last dot-segment (e.g., "dolphin")
    function deriveAppName(windowClass) {
        if (!windowClass || windowClass.length === 0)
            return "";

        let spaceIdx = windowClass.indexOf(' ');
        if (spaceIdx > 0)
            return windowClass.substring(0, spaceIdx);

        let dotIdx = windowClass.lastIndexOf('.');
        if (dotIdx >= 0 && dotIdx < windowClass.length - 1)
            return windowClass.substring(dotIdx + 1);

        return windowClass;
    }

    /// The app name @p row offers: the effect's `appName`, or one derived
    /// from the class for a row that carries none.
    function appNameFor(row) {
        if (!row)
            return "";

        return (row.appName && row.appName.length > 0) ? row.appName : deriveAppName(row.windowClass);
    }

    function openForApps() {
        mode = "apps";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    function openForClasses() {
        mode = "classes";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    function openForDesktopFiles() {
        mode = "desktopFiles";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    function openForTitles() {
        mode = "titles";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    /// Pre-pruned base list, stable across keystrokes within a single mode.
    /// Titles mode prunes captionless rows (clicking one would yield an empty
    /// leaf value with no fallback); other modes keep every row so the
    /// delegate can gray out unselectable cells (e.g. "(no desktop file)").
    /// Re-derived only when `windowList` or `mode` changes, NOT on every
    /// search keystroke. The search filter below already walks the live
    /// model once per keystroke, and without this cache it would walk twice.
    readonly property var _baseRows: {
        if (!windowList || windowList.length === 0)
            return [];
        if (mode === "titles")
            return windowList.filter(function (w) {
                return (w.caption || "").length > 0;
            });

        return windowList;
    }

    /// User-facing title for the current mode. Extracted from the quadruple-
    /// nested ternary so the dialog header reads as a function call instead
    /// of a wall of `?:`.
    function titleForMode() {
        if (mode === "classes")
            return PlacementI18n.i18n("Pick Window Class from Running Windows");

        if (mode === "desktopFiles")
            return PlacementI18n.i18n("Pick Desktop File from Running Windows");

        if (mode === "titles")
            return PlacementI18n.i18n("Pick Window Title from Running Windows");

        return PlacementI18n.i18n("Pick Application from Running Windows");
    }

    /// Extract the picker value for @p row according to the current mode.
    /// Centralized here so the title, the filter predicate, the delegate,
    /// and the `picked` emit all stay in sync.
    function primaryFor(row) {
        if (!row)
            return "";

        // rawWindowClass, not the canonical windowClass token: the WindowClass
        // rule field compares KWin's "resourceName resourceClass" as reported,
        // so the token alone could never satisfy an Equals leaf.
        if (mode === "classes")
            return row.rawWindowClass || "";

        if (mode === "desktopFiles")
            return row.desktopFile || "";

        if (mode === "titles")
            return row.caption || "";

        return appNameFor(row);
    }

    // Async refresh: show whatever we already have cached from a previous
    // fetch so the list paints instantly, then kick off a fresh request.
    // The `Connections` block below replaces `windowList` when the
    // daemon signals runningWindowsAvailable. The dialog never blocks
    // on the D-Bus call even if the KWin effect is unloaded or slow.
    // A client-side timeout in the runningWindows part emits
    // timedOut() if no reply arrives, which flips
    // requestTimedOut so the placeholder can switch to an error state.
    function refresh() {
        searchField.text = "";
        requestTimedOut = false;
        windowList = dialog.runningWindows.cached();
        dialog.runningWindows.request();
    }

    title: titleForMode()
    preferredWidth: Kirigami.Units.gridUnit * 25
    preferredHeight: Kirigami.Units.gridUnit * 20
    customFooterActions: [
        Kirigami.Action {
            text: PlacementI18n.i18n("Refresh")
            icon.name: "view-refresh"
            onTriggered: dialog.refresh()
        }
    ]

    Connections {
        function onAvailable(windows) {
            dialog.requestTimedOut = false;
            dialog.windowList = windows;
        }

        function onTimedOut() {
            dialog.requestTimedOut = true;
            // Drop the stale snapshot the dialog took at refresh()-time
            // so the PlaceholderMessage's `windowListView.count === 0`
            // gate flips to true and the user actually sees the
            // "No response" diagnostic. Without this,
            // a prior session's cached rows survive on first open after
            // the daemon went down. The picker shows out-of-date windows
            // with no error indicator until a subsequent open re-reads
            // a now-empty cache.
            dialog.windowList = [];
        }

        // `target` co-located with the handlers for readability. Qt 6's
        // `Connections` with a `var` target resolves signal names at bind
        // time so the ordering is not load-bearing the way it is when the
        // target type is statically known.
        target: dialog.runningWindows
    }

    ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Kirigami.SearchField {
            id: searchField

            Layout.fillWidth: true
            placeholderText: PlacementI18n.i18n("Filter…")
            Accessible.name: PlacementI18n.i18n("Filter running windows")
        }

        Kirigami.Separator {
            Layout.fillWidth: true
        }

        ListView {
            id: windowListView

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Kirigami.Units.gridUnit * 14
            clip: true
            // Don't auto-highlight the first row on open. Rows commit on
            // click, so there's no keyboard cursor to seed. A pre-selected
            // top item just reads as a mistaken default. Re-clear after every
            // model change, since reassigning the model snaps currentIndex
            // back to 0.
            currentIndex: -1
            onCountChanged: currentIndex = -1
            model: {
                // `_baseRows` is the mode-stable pre-pruned list (titles mode
                // drops captionless rows; other modes keep everything). It
                // recomputes only when `windowList` or `mode` changes.
                // Searches below filter against it once per keystroke.
                const base = dialog._baseRows;
                if (base.length === 0)
                    return [];

                const filter = searchField.text.toLowerCase();
                if (filter.length === 0)
                    return base;

                return base.filter(function (w) {
                    let primary = dialog.primaryFor(w);
                    if (primary.length === 0)
                        primary = dialog.appNameFor(w);

                    return primary.toLowerCase().includes(filter) || (w.caption || "").toLowerCase().includes(filter);
                });
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: windowListView.count === 0
                text: dialog.requestTimedOut ? PlacementI18n.i18n("No response") : dialog.windowList.length === 0 ? PlacementI18n.i18n("No windows found") : PlacementI18n.i18n("No matching windows")
                explanation: dialog.requestTimedOut ? PlacementI18n.i18n("The window list did not arrive. Make sure the daemon is running, then click Refresh.") : dialog.windowList.length === 0 ? PlacementI18n.i18n("Make sure the daemon is running") : PlacementI18n.i18n("Try a different search term")
            }

            delegate: ItemDelegate {
                id: windowDelegate

                // Strict QML requires the delegate's context property to be
                // declared before it's read in bindings.
                required property var modelData
                readonly property string rawValue: dialog.primaryFor(modelData)
                readonly property bool valueAvailable: rawValue.length > 0
                // For empty-value rows (e.g. a desktop-file pick where the
                // window has no registered .desktop), fall back to the
                // app name so the user can still tell which window the
                // row represents. But disable selection so they don't
                // commit an empty leaf value. A window with no class at all
                // (a client that sets no app_id) has no app name either, so
                // its caption names the row.
                readonly property string _fallbackName: dialog.appNameFor(modelData)
                readonly property string primaryText: valueAvailable ? rawValue : (_fallbackName.length > 0 ? _fallbackName : (modelData.caption || ""))
                // Subtext gives the user some disambiguation context. For
                // a Title pick we show the windowClass so two windows with
                // the same caption are distinguishable. For the other
                // modes we surface the caption. When the value is
                // unavailable we replace it with an explanatory hint, which
                // for a classless window names the way to target it. Titles
                // mode never needs one (see `mode`).
                readonly property string _unavailableHint: dialog.mode === "desktopFiles" ? PlacementI18n.i18n("(no desktop file)") : PlacementI18n.i18n("(no window class, match it by title)")
                readonly property string secondaryText: !valueAvailable ? _unavailableHint : dialog.mode === "titles" ? (modelData.windowClass || PlacementI18n.i18n("(no window class)")) : (modelData.caption || "")

                width: ListView.view.width
                // Rows commit on click, so hovering is how a row gets
                // "selected". Highlight on hover too, not just the keyboard
                // current item, so the active row always reads as the target.
                highlighted: ListView.isCurrentItem || hovered
                enabled: valueAvailable
                opacity: valueAvailable ? 1 : 0.5
                Accessible.name: windowDelegate.secondaryText.length > 0 ? PlacementI18n.i18nc("accessible name: a window picker row's primary text, then its secondary text", "%1, %2", windowDelegate.primaryText, windowDelegate.secondaryText) : windowDelegate.primaryText
                onClicked: {
                    dialog.picked(windowDelegate.rawValue);
                    dialog.close();
                }

                // Use the accent fill from the combo/list convention rather
                // than the default ItemDelegate selection wash.
                background: Rectangle {
                    color: windowDelegate.highlighted ? Kirigami.Theme.highlightColor : "transparent"
                }

                contentItem: RowLayout {
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.Icon {
                        source: dialog.mode === "classes" ? "window" : dialog.mode === "desktopFiles" ? "application-x-desktop" : dialog.mode === "titles" ? "draw-text" : "application-x-executable"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        Layout.alignment: Qt.AlignVCenter
                        // Recolors symbolic icons to track the (highlighted)
                        // text; full-color icons ignore `color`.
                        color: windowDelegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                    }

                    ColumnLayout {
                        spacing: 0
                        Layout.fillWidth: true

                        Label {
                            text: windowDelegate.primaryText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: windowDelegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                        }

                        Label {
                            text: windowDelegate.secondaryText
                            Layout.fillWidth: true
                            font.pointSize: SmallText.pointSize
                            color: windowDelegate.highlighted ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.disabledTextColor
                            opacity: windowDelegate.highlighted ? 0.85 : 0.7
                            elide: Text.ElideRight
                            visible: windowDelegate.secondaryText.length > 0
                        }
                    }
                }
            }
        }
    }
}
