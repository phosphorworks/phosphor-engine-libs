// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import Phosphor.Components as Components
import Phosphor.Design

/**
 * The list of keyboard shortcuts, in cheatsheetSlot of the overlay shell. The
 * list at the left has the placement modes that are on. The sheet opens on the
 * mode of the screen. It shows the actions that have a key.
 *
 * A search finds actions of all these modes. The card keeps its size during a
 * search, so that it does not move while the user types.
 *
 * Data arrives via the host slot's bindings (C++ pushes `shortcuts`,
 * `currentMode`, `autotileAvailable`, `scrollingAvailable`,
 * `layoutsAvailable` and `layoutsAreTemplates` onto cheatsheetSlot; live mode
 * switches re-push and the groups change with them).
 *
 * Keyboard: unlike the shell's other slots, this one HOLDS keyboard focus for
 * its lifetime so the search field can be typed into. OverlayService flips the
 * shared surface to Exclusive keyboard interactivity on show and back to None
 * on the first edge of dismissal (shellhost_bridge.cpp, cheatsheet.cpp).
 * Escape still arrives daemon-side through its own ad-hoc global grab rather
 * than through this surface, because KWin routes global shortcuts ahead of
 * surface delivery, so a QML Shortcut here would still never fire. The
 * backdrop MouseArea remains the pointer dismiss path.
 *
 * Rows and category blocks live in CheatsheetRow / CheatsheetGroup; this file
 * owns the search, the column packing and the card.
 */
Item {
    id: root

    /// Catalog rows from ShortcutManager::cheatsheetModel(): one object per
    /// shortcut with id, label, category, categoryOrder, rowOrder (the
    /// in-category sort position, already applied to the model), triggers (list of
    /// display strings), assigned (bool), mode
    /// ("all"|"snapping"|"autotile"|"scrolling"|"layouts"|"managed"), description (translated
    /// plain-prose explanation for the row tooltip; empty when the action
    /// needs none), and templatesDescription (the same, worded for a screen
    /// that consumes layouts as sizing templates; present only on rows whose
    /// meaning changes there, and falling back to description otherwise). "layouts" is a capability tag rather than a fourth
    /// tiling mode: currentMode can never equal it, and rows carrying it
    /// are gated purely by layoutsAvailable, independent of currentMode.
    property var shortcuts: []
    /// Tiling mode of the screen the sheet opened on:
    /// "snapping" | "autotile" | "scrolling".
    property string currentMode: "snapping"
    /// True when the snapping mode is on.
    property bool snappingAvailable: true
    /// Global tiling feature gate. Required alongside currentMode because the
    /// mode string is re-derived from the ENGINE's live per-screen set.
    property bool autotileAvailable: true
    /// Global scrolling feature gate, same contract as autotileAvailable.
    /// Required alongside currentMode because the mode string is re-derived
    /// from the ENGINE's live per-screen set, which is torn down by the
    /// consolidated settingsChanged handler AFTER the scrollingEnabledChanged
    /// refresh has already re-pushed the model — gating on the setting keeps
    /// the Scrolling group from surviving its own master switch.
    property bool scrollingAvailable: true
    /// Whether the bound screen's engine has any layout concept
    /// (IPlacementEngine::layoutSupport is not None, pushed by the daemon).
    /// Gates the rows tagged mode === "layouts": scrolling screens now
    /// consume layouts as sizing templates, so their rows show too; only a
    /// capability-less engine answers those shortcuts with a "not
    /// available" OSD, and advertising them there would be noise.
    property bool layoutsAvailable: true
    /// True when the bound screen's engine consumes layouts as sizing
    /// TEMPLATES (a scrolling screen): rows carrying a templatesDescription
    /// swap their tooltip for the template wording, since the same key picks
    /// a template there rather than a placement layout.
    property bool layoutsAreTemplates: false
    /// Idempotency latch for `dismissRequested` — same contract as
    /// LayoutPickerContent's: rapid backdrop clicks during the fade-out
    /// window collapse into one dismiss per show cycle. No writer resets
    /// it; the Loader re-instantiates this component on every show.
    property bool _dismissed: false

    /// Catalog id of the one row whose tooltip is latched open by a touch
    /// long-press, or empty. Sheet-level so a second long-press REPLACES the
    /// open tooltip instead of stacking a second one that nothing on a touch
    /// device would close. Keyed on the catalog id rather than on delegate
    /// identity because a live mode switch re-pushes the model and rebuilds
    /// every delegate, and an Item reference would strand the latch on a
    /// destroyed row.
    property string latchedRowId: ""

    // A re-push can drop the latched row's category outright (a live mode
    // switch does exactly that). Its delegate goes with it, and the latch then
    // has no one left to clear it: the writers are a tap on some surviving
    // row, a flick, or that delegate's own tooltip closing. Harmless while it
    // sits there, but it never returns to empty for the rest of the sheet's
    // life, so clear it at the edge that can strand it.
    onShortcutsChanged: root.latchedRowId = ""

    /// Live filter text from the search field.
    property string query: ""

    /// The mode that the sheet shows. The user selects it in the list.
    property string shownMode: root.currentMode
    onCurrentModeChanged: root.shownMode = root.currentMode

    /// The placement modes that are on, for the list at the left.
    readonly property var modes: {
        let list = [];
        if (root.autotileAvailable)
            list.push({
                "id": "autotile",
                "text": qsTr("Tiling"),
                "icon": "tiling"
            });
        if (root.scrollingAvailable)
            list.push({
                "id": "scrolling",
                "text": qsTr("Scrolling"),
                "icon": "scrolling"
            });
        if (root.snappingAvailable)
            list.push({
                "id": "snapping",
                "text": qsTr("Snapping"),
                "icon": "zones"
            });
        return list;
    }

    readonly property bool searching: root.queryTerms.length > 0

    /// True while the popup hides. The host sets it, and the shade fades out.
    property bool closing: false

    signal dismissRequested

    function _requestDismiss() {
        if (_dismissed)
            return;

        _dismissed = true;
        root.dismissRequested();
    }

    /// Whether a key's text is something a filter field should receive.
    ///
    /// `event.text` is non-empty for far more than typing: Escape carries
    /// \x1b, Return \r and Backspace \b. Treating any non-empty text as
    /// typing would insert control characters into the query, and it would
    /// swallow Escape, which closes the sheet.
    function _isPrintable(text) {
        if (text.length === 0)
            return false;
        const code = text.charCodeAt(0);
        return code > 0x1f && code !== 0x7f;
    }

    /// Query split into lowercased terms. Every term must appear somewhere in
    /// a row for it to survive, so "col width" finds "Increase column width"
    /// without the user having to type the words in order.
    readonly property var queryTerms: {
        const trimmed = root.query.trim();
        if (trimmed.length === 0)
            return [];
        return trimmed.toLocaleLowerCase().split(/\s+/).filter(function (t) {
            return t.length > 0;
        });
    }

    /// True when the row does something in `mode`.
    function rowInMode(row, mode) {
        // The mode of the screen can stay for a moment after the user turned
        // the mode off.
        const isOn = root.modes.some(entry => entry.id === mode);
        if (row.mode === "autotile" || row.mode === "snapping" || row.mode === "scrolling")
            return isOn && mode === row.mode;
        // The capability is the one of the engine on this screen. The engines
        // of the other modes have layouts.
        if (row.mode === "layouts")
            return root.layoutsAvailable || mode !== root.currentMode;
        if (row.mode === "managed")
            return isOn && (mode === "autotile" || mode === "scrolling");
        return true;
    }

    /// True when the sheet shows the row. An action that has no key is not in
    /// the list, because the settings are the place to give it a key.
    function rowVisible(row) {
        if (!row.assigned)
            return false;
        if (root.searching)
            return root.modes.some(mode => root.rowInMode(row, mode.id)) && root.rowMatches(row);
        return root.rowInMode(row, root.shownMode);
    }

    /// The search text of each row in lower case, by catalog id. It has the
    /// keys, so "meta alt" finds the actions on that chord. It changes with
    /// the catalog and not with each key that the user types.
    readonly property var haystacks: {
        // Prototype-free, matching the grouping map below: a catalog id equal
        // to an Object.prototype member ("constructor", "toString") would
        // otherwise resolve to a function, and the miss check in rowMatches
        // would sail past it and throw on indexOf.
        let map = Object.create(null);
        for (let i = 0; i < root.shortcuts.length; ++i) {
            const row = root.shortcuts[i];
            const hay = row.label + " " + row.category + " " + row.triggers.join(" ");
            map[row.id] = hay.toLocaleLowerCase();
        }
        return map;
    }

    /// True when each term of the query is in the search text of the row.
    function rowMatches(row) {
        const hay = root.haystacks[row.id];
        if (hay === undefined)
            return false;
        for (let i = 0; i < root.queryTerms.length; ++i) {
            if (hay.indexOf(root.queryTerms[i]) < 0)
                return false;
        }
        return true;
    }

    /// The rows that show, as [{name, categoryOrder, rows}] in the order of
    /// the catalog.
    readonly property var groups: {
        let byCat = [];
        // Keyed on categoryOrder (identity), never on the translated display
        // string: two categories whose translations collide in some locale
        // must not fuse into one group. Object.create(null): a plain {} would
        // let `in` walk the prototype chain.
        let index = Object.create(null);
        for (let i = 0; i < root.shortcuts.length; ++i) {
            const row = root.shortcuts[i];
            if (!root.rowVisible(row))
                continue;

            if (!(row.categoryOrder in index)) {
                index[row.categoryOrder] = byCat.length;
                byCat.push({
                    name: row.category,
                    categoryOrder: row.categoryOrder,
                    rows: []
                });
            }
            byCat[index[row.categoryOrder]].rows.push(row);
        }
        return byCat;
    }

    /// Packing cost of one group in rows: its rows, and the name of the group
    /// with the space around it.
    function groupUnits(group) {
        return group.rows.length + 2;
    }

    readonly property int totalUnits: {
        let t = 0;
        for (let g = 0; g < root.groups.length; ++g)
            t += root.groupUnits(root.groups[g]);
        return t;
    }

    /// The groups in columns, in reading order. A group moves to the next
    /// column when more than one half of it would go past the target height.
    readonly property var columnBuckets: {
        const n = metrics.columns;
        let buckets = [];
        for (let c = 0; c < n; ++c)
            buckets.push([]);
        if (root.groups.length === 0)
            return buckets;

        const target = root.totalUnits / n;
        let col = 0;
        let used = 0;
        for (let g = 0; g < root.groups.length; ++g) {
            const units = root.groupUnits(root.groups[g]);
            // `used > 0` keeps a group taller than the whole target from
            // being bounced out of an empty column forever.
            if (col < n - 1 && used > 0 && used + units - target > units / 2) {
                ++col;
                used = 0;
            }
            buckets[col].push(root.groups[g]);
            used += units;
        }
        // Drop trailing empty buckets: some group-size shapes fill fewer
        // columns than the clamp allowed, and an empty bucket would still
        // reserve a column width plus spacing in metrics.contentWidth.
        while (buckets.length > 1 && buckets[buckets.length - 1].length === 0)
            buckets.pop();
        return buckets;
    }

    QtObject {
        id: metrics

        // The list of modes is above the rows when both do not fit side by
        // side.
        readonly property bool narrow: root.width < 720
        readonly property int listWidth: 168
        readonly property int sideWidth: root.modes.length > 1 && !narrow ? listWidth + Metrics.gapSection : 0
        readonly property int roomWidth: Math.floor(root.width * 0.9) - 2 * Metrics.padCard - sideWidth
        readonly property int columnWidth: Math.max(160, Math.min(480, roomWidth))
        readonly property int columnSpacing: Metrics.gapLoose
        readonly property int columns: {
            const room = root.searching ? heldSize.width : roomWidth;
            const fit = Math.floor((room + columnSpacing) / (columnWidth + columnSpacing));
            const worthwhile = Math.ceil(root.totalUnits / 10);
            return Math.max(1, Math.min(3, fit, worthwhile, root.groups.length));
        }
        readonly property int renderedColumns: Math.max(1, root.columnBuckets.length)
        readonly property int contentWidth: renderedColumns * columnWidth + (renderedColumns - 1) * columnSpacing
        readonly property int maxContentHeight: Math.max(Metrics.space48, Math.round(root.height * 0.8) - 2 * Metrics.padCard - searchField.height - Metrics.gapLoose - (narrow && modeList.visible ? modeList.height + Metrics.gapSection : 0))
        readonly property size listSize: Qt.size(contentWidth, Math.min(Math.max(Metrics.space48, bucketsRow.implicitHeight), maxContentHeight))
        // The size before the search.
        property size heldSize: Qt.size(0, 0)
        readonly property size shownSize: root.searching ? heldSize : listSize
    }

    // The query changes `searching` and the groups together, so this stores
    // the size before it.
    function _setQuery(text) {
        if (!root.searching)
            metrics.heldSize = metrics.listSize;
        root.query = text;
        scroller.contentY = 0;
    }

    // A press outside the card closes the sheet.
    PopupShade {
        closing: root.closing
        onPressed: root._requestDismiss()
        Accessible.name: qsTr("Dismiss shortcut cheatsheet")
    }

    Components.PopupFrame {
        id: container

        anchors.centerIn: parent
        width: Math.min(root.width, body.width + 2 * Metrics.padCard)
        height: Math.min(root.height, body.height + 2 * Metrics.padCard)
        backgroundColor: Theme.surface
        Accessible.role: Accessible.Dialog
        Accessible.name: qsTr("Keyboard Shortcuts")

        // The keys that scroll are on the card, so they also work when the
        // list of modes has the focus. A character goes to the field from
        // each item that does not use it.
        Keys.onPressed: event => {
            if (event.key === Qt.Key_PageDown) {
                scroller.scrollByPage(1);
                event.accepted = true;
            } else if (event.key === Qt.Key_PageUp) {
                scroller.scrollByPage(-1);
                event.accepted = true;
            } else if (event.key === Qt.Key_Home && (event.modifiers & Qt.ControlModifier)) {
                scroller.scrollToEnd(-1);
                event.accepted = true;
            } else if (event.key === Qt.Key_End && (event.modifiers & Qt.ControlModifier)) {
                scroller.scrollToEnd(1);
                event.accepted = true;
            } else if (!searchField.activeFocus && root._isPrintable(event.text)) {
                searchField.forceActiveFocus();
                searchField.insert(searchField.length, event.text);
                searchField.cursorPosition = searchField.length;
                event.accepted = true;
            }
        }

        // A press on the card does not go to the backdrop.
        MouseArea {
            anchors.fill: parent
            Accessible.ignored: true
        }

        Grid {
            id: body

            x: Metrics.padCard
            y: Metrics.padCard
            columns: metrics.narrow ? 1 : 2
            spacing: Metrics.gapSection
            LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
            LayoutMirroring.childrenInherit: true

            NavList {
                id: modeList

                width: metrics.narrow ? metrics.shownSize.width : metrics.listWidth
                visible: root.modes.length > 1
                model: root.modes
                current: root.searching ? "" : root.shownMode
                onPicked: id => {
                    root.shownMode = id;
                    searchField.clear();
                }
            }

            Column {
                width: metrics.shownSize.width
                spacing: Metrics.gapLoose

                SearchField {
                    id: searchField

                    width: parent.width
                    placeholderText: qsTr("Search")
                    // Escape closes the sheet, also when the field has text.
                    Keys.onEscapePressed: event => event.accepted = false
                    inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                    Accessible.description: root.searching && root.groups.length === 0 ? noMatches.text : ""
                    onTextChanged: root._setQuery(text)
                    // The window gets the keyboard later. The field is then
                    // already the focus item, so it gets the first key.
                    Component.onCompleted: forceActiveFocus()
                }

                Flickable {
                    id: scroller

                    width: parent.width
                    height: metrics.shownSize.height
                    // An output that is too narrow for one column scrolls to
                    // the side.
                    contentWidth: Math.max(width, bucketsRow.implicitWidth)
                    contentHeight: bucketsRow.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    onMovementStarted: root.latchedRowId = ""

                    ScrollIndicator.vertical: ScrollIndicator {}

                    function scrollByPage(direction: int) {
                        contentY = Math.max(0, Math.min(contentHeight - height, contentY + direction * height * 0.9));
                    }

                    function scrollToEnd(direction: int) {
                        contentY = direction < 0 ? 0 : Math.max(0, contentHeight - height);
                    }

                    Row {
                        id: bucketsRow

                        spacing: metrics.columnSpacing

                        Repeater {
                            model: root.columnBuckets

                            delegate: Column {
                                id: bucketColumn

                                required property var modelData

                                width: metrics.columnWidth
                                spacing: Metrics.gapLoose

                                Repeater {
                                    model: bucketColumn.modelData

                                    delegate: CheatsheetGroup {
                                        required property var modelData

                                        width: metrics.columnWidth
                                        name: modelData.name
                                        rows: modelData.rows
                                        latchedRowId: root.latchedRowId
                                        queryTerms: root.queryTerms
                                        scrollerMoving: scroller.moving
                                        layoutsAreTemplates: root.shownMode === root.currentMode ? root.layoutsAreTemplates : root.shownMode === "scrolling"
                                        onLatchRequested: rowId => root.latchedRowId = rowId
                                        onLatchCleared: root.latchedRowId = ""
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        id: noMatches

                        width: scroller.width
                        height: Math.max(scroller.height, implicitHeight)
                        visible: root.groups.length === 0
                        text: root.searching ? qsTr("No matches") : qsTr("No action of this mode has a key")
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                        wrapMode: Text.Wrap
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textBody
                        font.weight: Metrics.weightBody
                    }
                }
            }
        }
    }
}
