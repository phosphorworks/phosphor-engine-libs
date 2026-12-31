// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Modal dialog for picking from currently running windows.
 *
 * Shows a filterable list of running windows with their window class and
 * caption. Emits picked(value) when a window is selected. Hosted by the
 * Rules page (RulesPage); MatchLeafEditor calls the appropriate openFor*
 * helper based on the match leaf's Field so the user can pick an AppId /
 * WindowClass / DesktopFile / Title without typing it.
 */
T.Popup {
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
    // timeout (compositor effect unloaded / unresponsive). Cleared on every
    // successful reply. Drives the pinned error banner and empty state.
    property bool requestTimedOut: false

    /// Optional overlay parent and host item supplied by the caller. The
    /// dialog does not read the overlay itself: its overlay depends on its
    /// parent, so a parent that comes from it is a binding loop.
    property Item overlayParent: null
    property Item hostItem: null
    property Item focusReturnItem: null
    property Item fallbackFocusItem: null

    property Item _capturedFocusReturn: null

    readonly property Item _host: dialog.overlayParent ?? dialog.parent
    readonly property real _hostWidth: {
        if (dialog._host && dialog._host.width > 0)
            return dialog._host.width;
        const win = dialogCard.Window.window;
        return win && win.width > 0 ? win.width : 0;
    }
    readonly property real _hostHeight: {
        if (dialog._host && dialog._host.height > 0)
            return dialog._host.height;
        const win = dialogCard.Window.window;
        return win && win.height > 0 ? win.height : 0;
    }
    readonly property string title: dialog.titleForMode()

    signal picked(string value)

    // Derive a short app name from windowClass when appName is not available
    // X11: "resourceName resourceClass" → first part (e.g., "dolphin")
    // Wayland app_id: "org.kde.dolphin" → last dot-segment (e.g., "dolphin")
    function deriveAppName(windowClass: string): string {
        if (!windowClass || windowClass.length === 0)
            return "";

        const spaceIdx = windowClass.indexOf(' ');
        if (spaceIdx > 0)
            return windowClass.substring(0, spaceIdx);

        const dotIdx = windowClass.lastIndexOf('.');
        if (dotIdx >= 0 && dotIdx < windowClass.length - 1)
            return windowClass.substring(dotIdx + 1);

        return windowClass;
    }

    /// The app name @p row offers: the effect's `appName`, or one derived
    /// from the class for a row that carries none.
    function appNameFor(row: var): string {
        if (!row)
            return "";

        return (row.appName && row.appName.length > 0) ? row.appName : deriveAppName(row.windowClass || "");
    }

    function openForApps(): void {
        mode = "apps";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    function openForClasses(): void {
        mode = "classes";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    function openForDesktopFiles(): void {
        mode = "desktopFiles";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    function openForTitles(): void {
        mode = "titles";
        refresh();
        open();
        searchField.forceActiveFocus();
    }

    /// Pre-pruned base list, stable across keystrokes within a single mode.
    /// Titles mode prunes captionless rows (clicking one would yield an empty
    /// leaf value with no fallback); other modes keep every row so the
    /// delegate can gray out unselectable cells (e.g. "(no desktop file)").
    readonly property var _baseRows: {
        if (!windowList || windowList.length === 0)
            return [];
        if (mode === "titles")
            return windowList.filter(function (w) {
                return (w.caption || "").length > 0;
            });

        return windowList;
    }

    readonly property var _filteredRows: {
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

    /// User-facing title for the current mode.
    function titleForMode(): string {
        if (mode === "classes")
            return PlacementI18n.i18n("Pick Window Class from Running Windows");

        if (mode === "desktopFiles")
            return PlacementI18n.i18n("Pick Desktop File from Running Windows");

        if (mode === "titles")
            return PlacementI18n.i18n("Pick Window Title from Running Windows");

        return PlacementI18n.i18n("Pick Application from Running Windows");
    }

    /// Extract the picker value for @p row according to the current mode.
    function primaryFor(row: var): string {
        if (!row)
            return "";

        // rawWindowClass, not the canonical windowClass token: the WindowClass
        // rule field compares the compositor's "resourceName resourceClass" as
        // reported, so the token alone could never satisfy an Equals leaf.
        if (mode === "classes")
            return row.rawWindowClass || "";

        if (mode === "desktopFiles")
            return row.desktopFile || "";

        if (mode === "titles")
            return row.caption || "";

        return appNameFor(row);
    }

    function _modeIconName(): string {
        if (mode === "classes")
            return "window";
        if (mode === "desktopFiles")
            return "file";
        if (mode === "titles")
            return "text";
        return "terminal";
    }

    function _findSelectableIndex(startIndex: int, step: int): int {
        const rows = dialog._filteredRows;
        for (let i = startIndex; i >= 0 && i < rows.length; i += step) {
            if (dialog.primaryFor(rows[i]).length > 0)
                return i;
        }
        return -1;
    }

    function _pickIndex(index: int): void {
        if (!dialog.opened)
            return;
        const rows = dialog._filteredRows;
        if (index < 0 || index >= rows.length)
            return;
        const raw = dialog.primaryFor(rows[index]);
        if (raw.length === 0)
            return;
        dialog.picked(raw);
        dialog.close();
    }

    // Async refresh: show whatever we already have cached from a previous
    // fetch so the list paints instantly, then kick off a fresh request.
    function refresh(): void {
        searchField.text = "";
        requestTimedOut = false;
        windowList = dialog.runningWindows.cached();
        dialog.runningWindows.request();
    }

    objectName: "windowPickerDialog"
    modal: true
    dim: true
    focus: true
    padding: 0
    margins: Metrics.space8
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
    anchors.centerIn: parent
    width: {
        const preferred = 480;
        const avail = dialog._hostWidth > 0 ? Math.max(0, dialog._hostWidth - 2 * dialog.margins) : preferred;
        return Math.min(preferred, avail);
    }
    height: {
        const preferred = dialogCard.implicitHeight;
        const avail = dialog._hostHeight > 0 ? Math.max(0, dialog._hostHeight - 2 * dialog.margins) : preferred;
        return Math.min(preferred, avail);
    }

    Binding {
        target: dialog
        property: "parent"
        value: dialog.overlayParent
        when: dialog.overlayParent !== null
        restoreMode: Binding.RestoreNone
    }

    onVisibleChanged: PlacementWindow.holdHistoryInput(dialog.hostItem ?? dialog.parent, dialog, visible)
    Component.onDestruction: PlacementWindow.holdHistoryInput(dialog.hostItem ?? dialog.parent, dialog, false)

    onAboutToShow: {
        const win = dialogCard.Window.window;
        dialog._capturedFocusReturn = dialog.focusReturnItem ?? (win ? win.activeFocusItem : null);
    }

    onOpened: {
        windowListView.currentIndex = -1;
        searchField.forceActiveFocus();
    }

    onClosed: {
        const restoreTarget = dialog._capturedFocusReturn;
        dialog._capturedFocusReturn = null;
        dialog.focusReturnItem = null;
        if (restoreTarget && restoreTarget.parent && restoreTarget.Window.window !== null && restoreTarget.visible && restoreTarget.enabled) {
            restoreTarget.forceActiveFocus(Qt.OtherFocusReason);
        } else if (dialog.fallbackFocusItem && dialog.fallbackFocusItem.parent && dialog.fallbackFocusItem.Window.window !== null && dialog.fallbackFocusItem.visible && dialog.fallbackFocusItem.enabled) {
            dialog.fallbackFocusItem.forceActiveFocus(Qt.OtherFocusReason);
        }
    }

    Connections {
        function onAvailable(windows) {
            dialog.requestTimedOut = false;
            dialog.windowList = windows;
        }

        function onTimedOut() {
            dialog.requestTimedOut = true;
            // Drop the stale snapshot the dialog took at refresh()-time
            // so the empty state and pinned error banner both appear.
            dialog.windowList = [];
        }

        target: dialog.runningWindows
    }

    background: Item {
        Text {
            id: titleMeasure

            visible: false
            width: Math.max(0, dialog.width - 2 * Metrics.space20)
            text: dialog.title
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textSize("textHeading", dialogCard.textScale)
            font.weight: Metrics.weightStrong
        }

        TextMetrics {
            id: extraButtonMetrics

            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textSize("textBody", dialogCard.textScale)
            font.weight: Metrics.weightStrong
            text: dialogCard.extraText
        }

        TextMetrics {
            id: rejectButtonMetrics

            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textSize("textBody", dialogCard.textScale)
            font.weight: Metrics.weightStrong
            text: dialogCard.rejectText
        }
    }

    T.Overlay.modal: Rectangle {
        color: Theme.shade
    }

    contentItem: DialogCard {
        id: dialogCard

        readonly property real _maxListHeight: {
            const innerWidth = Math.max(0, dialog.width - 2 * Metrics.space20);
            const titleHeight = Math.ceil(titleMeasure.implicitHeight);
            const buttonHeight = Math.max(Metrics.controlHeight, Metrics.targetMin, Math.ceil(Math.max(extraButtonMetrics.height, rejectButtonMetrics.height)));
            const extraWidth = Math.ceil(Math.max(extraButtonMetrics.advanceWidth, extraButtonMetrics.boundingRect.width)) + 2 * Metrics.padControl;
            const rejectWidth = Math.ceil(Math.max(rejectButtonMetrics.advanceWidth, rejectButtonMetrics.boundingRect.width)) + 2 * Metrics.padControl;
            const footerHeight = (extraWidth + Metrics.gap + rejectWidth > innerWidth) ? (2 * buttonHeight + Metrics.gap) : buttonHeight;
            const bannerReserve = errorBanner.visible ? (Math.ceil(errorBanner.implicitHeight) + Metrics.gapLoose) : 0;
            const bodyChrome = searchField.implicitHeight + Metrics.gapLoose + divider.height + Metrics.gapLoose + bannerReserve;
            const chromeReserve = 2 * Metrics.space20 + 2 * Metrics.gapLoose + titleHeight + bodyChrome + footerHeight;
            const avail = dialog._hostHeight > 0 ? Math.max(0, dialog._hostHeight - 2 * dialog.margins - chromeReserve) : 280;
            return Math.min(280, avail);
        }

        objectName: "windowPickerCard"
        width: dialog.width
        title: dialog.title
        acceptText: ""
        rejectText: PlacementI18n.i18n("Cancel")
        extraText: PlacementI18n.i18n("Refresh")
        onExtraClicked: dialog.refresh()
        onRejected: dialog.close()

        // Pinned error banner outside the scrollable ListView so it never
        // scrolls out of view when the daemon does not respond.
        InlineMessage {
            id: errorBanner

            objectName: "windowPickerErrorBanner"
            width: parent.width
            visible: dialog.requestTimedOut
            kind: "warning"
            text: PlacementI18n.i18n("The window list did not arrive. Make sure the daemon is running, then click Refresh.")
        }

        FindShortcut {
            field: searchField
        }

        SearchField {
            id: searchField

            objectName: "windowPickerSearchField"
            width: parent.width
            placeholderText: PlacementI18n.i18n("Filter…")
            Accessible.name: PlacementI18n.i18n("Filter running windows")
            Keys.onDownPressed: event => {
                event.accepted = true;
                const firstIdx = dialog._findSelectableIndex(0, 1);
                if (firstIdx >= 0) {
                    windowListView.currentIndex = firstIdx;
                    windowListView.forceActiveFocus();
                }
            }
            Keys.onReturnPressed: event => {
                event.accepted = true;
                if (event.isAutoRepeat)
                    return;
                const idx = windowListView.currentIndex >= 0 ? windowListView.currentIndex : dialog._findSelectableIndex(0, 1);
                if (idx >= 0)
                    dialog._pickIndex(idx);
            }
            Keys.onEnterPressed: event => {
                event.accepted = true;
                if (event.isAutoRepeat)
                    return;
                const idx = windowListView.currentIndex >= 0 ? windowListView.currentIndex : dialog._findSelectableIndex(0, 1);
                if (idx >= 0)
                    dialog._pickIndex(idx);
            }
        }

        Rectangle {
            id: divider

            width: parent.width
            height: Metrics.lineWidth
            color: Theme.line
        }

        ListView {
            id: windowListView

            objectName: "windowPickerListView"
            width: parent.width
            height: dialogCard._maxListHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            // Don't auto-highlight the first row on open. Re-clear after every
            // model change, since reassigning the model snaps currentIndex
            // back to 0.
            currentIndex: -1
            onCountChanged: currentIndex = -1
            onModelChanged: currentIndex = -1
            model: dialog._filteredRows

            T.ScrollIndicator.vertical: Style.ScrollIndicator {}

            Keys.onUpPressed: event => {
                event.accepted = true;
                const prev = dialog._findSelectableIndex(windowListView.currentIndex - 1, -1);
                if (prev >= 0) {
                    windowListView.currentIndex = prev;
                    windowListView.positionViewAtIndex(prev, ListView.Contain);
                } else {
                    windowListView.currentIndex = -1;
                    searchField.forceActiveFocus();
                }
            }
            Keys.onDownPressed: event => {
                event.accepted = true;
                const next = dialog._findSelectableIndex(windowListView.currentIndex + 1, 1);
                if (next >= 0) {
                    windowListView.currentIndex = next;
                    windowListView.positionViewAtIndex(next, ListView.Contain);
                }
            }
            Keys.onReturnPressed: event => {
                event.accepted = true;
                if (!event.isAutoRepeat)
                    dialog._pickIndex(windowListView.currentIndex);
            }
            Keys.onEnterPressed: event => {
                event.accepted = true;
                if (!event.isAutoRepeat)
                    dialog._pickIndex(windowListView.currentIndex);
            }
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Home) {
                    event.accepted = true;
                    if (event.isAutoRepeat)
                        return;
                    const first = dialog._findSelectableIndex(0, 1);
                    if (first >= 0) {
                        windowListView.currentIndex = first;
                        windowListView.positionViewAtIndex(first, ListView.Contain);
                    }
                } else if (event.key === Qt.Key_End) {
                    event.accepted = true;
                    if (event.isAutoRepeat)
                        return;
                    const last = dialog._findSelectableIndex(dialog._filteredRows.length - 1, -1);
                    if (last >= 0) {
                        windowListView.currentIndex = last;
                        windowListView.positionViewAtIndex(last, ListView.Contain);
                    }
                }
            }

            EmptyState {
                objectName: "windowPickerEmptyState"
                anchors.centerIn: parent
                width: parent.width
                visible: windowListView.count === 0
                iconName: dialog.requestTimedOut ? "warning" : "window"
                text: dialog.requestTimedOut ? PlacementI18n.i18n("No response") : dialog.windowList.length === 0 ? PlacementI18n.i18n("No windows found. Make sure the daemon is running.") : PlacementI18n.i18n("No matching windows. Try a different search term.")
            }

            delegate: T.ItemDelegate {
                id: windowDelegate

                required property var modelData
                required property int index

                readonly property string rawValue: dialog.primaryFor(modelData)
                readonly property bool valueAvailable: rawValue.length > 0
                readonly property string _fallbackName: dialog.appNameFor(modelData)
                readonly property string primaryText: valueAvailable ? rawValue : (_fallbackName.length > 0 ? _fallbackName : (modelData.caption || ""))
                readonly property string _unavailableHint: dialog.mode === "desktopFiles" ? PlacementI18n.i18n("(no desktop file)") : PlacementI18n.i18n("(no window class, match it by title)")
                readonly property string secondaryText: !valueAvailable ? _unavailableHint : dialog.mode === "titles" ? (modelData.windowClass || PlacementI18n.i18n("(no window class)")) : (modelData.caption || "")

                objectName: "windowPickerRow_" + index
                width: ListView.view ? ListView.view.width : 0
                implicitHeight: Math.max(Metrics.listRowHeight, rowLayout.implicitHeight + topPadding + bottomPadding)
                padding: Metrics.space8
                highlighted: ListView.isCurrentItem
                enabled: valueAvailable
                opacity: valueAvailable ? 1 : Theme.disabled
                hoverEnabled: true
                Accessible.name: windowDelegate.secondaryText.length > 0 ? PlacementI18n.i18nc("accessible name: a window picker row's primary text, then its secondary text", "%1, %2", windowDelegate.primaryText, windowDelegate.secondaryText) : windowDelegate.primaryText
                onClicked: dialog._pickIndex(windowDelegate.index)

                background: Rectangle {
                    radius: Metrics.radiusControl
                    color: windowDelegate.highlighted ? Theme.selected : (windowDelegate.enabled && windowDelegate.hovered ? Theme.hover : "transparent")

                    Behavior on color {
                        Tint {}
                    }
                }

                contentItem: RowLayout {
                    id: rowLayout

                    spacing: Metrics.space10

                    Icon {
                        name: dialog._modeIconName()
                        size: Metrics.iconSmall
                        Layout.alignment: Qt.AlignVCenter
                        color: windowDelegate.highlighted ? Theme.accent : Theme.muted
                    }

                    ColumnLayout {
                        spacing: Metrics.space2
                        Layout.fillWidth: true

                        Text {
                            text: windowDelegate.primaryText
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: Theme.text
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textBody
                            font.weight: windowDelegate.highlighted ? Metrics.weightStrong : Metrics.weightBody
                        }

                        Text {
                            text: windowDelegate.secondaryText
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            font.family: Metrics.fontUi
                            font.pixelSize: Metrics.textCaption
                            font.weight: Metrics.weightBody
                            color: Theme.muted
                            elide: Text.ElideRight
                            visible: windowDelegate.secondaryText.length > 0
                        }
                    }
                }
            }
        }
    }
}
