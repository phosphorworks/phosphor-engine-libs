// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Templates as T
import Phosphor.Design

/**
 * One row of the shortcut list: the name of an action, and its keys.
 *
 * The state of an open tooltip is on the list and not here, because a long
 * press on a second row closes the tooltip of the first row.
 */
Item {
    id: root

    /// One catalog row from ShortcutManager::cheatsheetModel(). See the
    /// `shortcuts` docs on CheatsheetContent for the field list.
    required property var modelData
    required property int index
    /// Lowercased query terms currently filtering the sheet, used to bold the
    /// matched runs of the label. Empty when no filter is active.
    property list<string> queryTerms: []
    /// True when this row's tooltip is the one the sheet has latched open
    /// from a touch long-press.
    property bool latched: false
    /// Suppresses the tooltip while the column strip is being flicked.
    property bool scrollerMoving: false
    /// True when the bound screen consumes layouts as sizing templates, which
    /// changes the wording of some rows' tooltips.
    property bool layoutsAreTemplates: false
    /// Emitted on a touch long-press / tap so the sheet can move its latch.
    signal latchRequested
    signal latchCleared

    /// Template-capability rows swap their tooltip wording;
    /// templatesDescription falls back to description in the model, so this
    /// stays a two-way pick.
    readonly property string effectiveDescription: root.layoutsAreTemplates ? (root.modelData.templatesDescription || root.modelData.description || "") : (root.modelData.description || "")

    /// The label with every run matching a query term wrapped in <b>, as
    /// Text.StyledText markup. Bold rather than a color: the markup would
    /// have to carry a literal hex value, and a theme color serialized into
    /// HTML is exactly the kind of hardcoded color the sheet otherwise
    /// avoids. Weight reads as well and costs nothing in either theme.
    function markUpLabel(text, terms) {
        function escaped(s) {
            return s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
        }
        if (terms.length === 0)
            return escaped(text);

        const lower = text.toLocaleLowerCase();
        // Case folding is not always length-preserving (Turkish dotted I is
        // the standard example), and the index arithmetic below assumes it
        // is. Rather than mark the wrong characters, drop the emphasis and
        // keep the label truthful; the row still matched and still shows.
        if (lower.length !== text.length)
            return escaped(text);

        let marks = [];
        for (let i = 0; i < text.length; ++i)
            marks.push(false);
        for (let t = 0; t < terms.length; ++t) {
            const term = terms[t];
            if (term.length === 0)
                continue;

            // Advance by one, not by the term length: overlapping occurrences
            // of a repeated term must all light up.
            let from = 0;
            let idx = lower.indexOf(term, from);
            while (idx >= 0) {
                for (let k = idx; k < idx + term.length; ++k)
                    marks[k] = true;
                from = idx + 1;
                idx = lower.indexOf(term, from);
            }
        }

        let out = "";
        let pos = 0;
        while (pos < text.length) {
            const start = pos;
            const on = marks[pos];
            while (pos < text.length && marks[pos] === on)
                ++pos;
            const chunk = escaped(text.substring(start, pos));
            out += on ? "<b>" + chunk + "</b>" : chunk;
        }
        return out;
    }

    /// Key tokens of one display sequence, for the chip row. A trailing "+"
    /// means the plus key itself is the final token, and a multi-step
    /// sequence ("Ctrl+X, Ctrl+S" — unreachable via KGlobalAccel, defensive
    /// only) flattens to the tokens of every step rather than producing a
    /// garbled "X, Ctrl" token.
    function keyTokens(seq) {
        let tokens = [];
        const steps = seq.split(", ");
        for (let s = 0; s < steps.length; ++s) {
            const step = steps[s];
            let parts = step.split("+").filter(function (p) {
                return p.length > 0;
            });
            if (step.endsWith("+"))
                parts.push("+");
            tokens = tokens.concat(parts);
        }
        return tokens;
    }

    /// The text on the cap of a key. An arrow key shows its arrow.
    function capText(token: string): string {
        return {
            "Left": "\u2190",
            "Up": "\u2191",
            "Right": "\u2192",
            "Down": "\u2193"
        }[token] ?? token;
    }

    implicitHeight: Math.max(Metrics.rowHeight, label.implicitHeight + 2 * Metrics.space8, keys.height + 2 * Metrics.space8)

    Accessible.role: Accessible.StaticText
    Accessible.name: qsTr("%1, %2", "shortcut row: action, keys").arg(root.modelData.label).arg(root.modelData.triggers.join(", "))
    Accessible.description: root.effectiveDescription

    // The line above each row, but not above the first row of its group.
    Rectangle {
        width: parent.width
        height: Metrics.lineWidth
        visible: root.index > 0
        color: Theme.line
    }

    // The explanation from the catalog is in a tooltip. A long press shows it
    // on a touch screen.
    HoverHandler {
        id: rowHover

        enabled: root.effectiveDescription.length > 0
    }

    // The visible binding of the tooltip reads the state of the list. An
    // open() call would leave the tooltip open on a touch screen, where no
    // hover change evaluates the binding again.
    TapHandler {
        enabled: rowHover.enabled
        onLongPressed: root.latchRequested()
        onTapped: root.latchCleared()
    }

    // Each row has its own tooltip. The attached ToolTip is one popup for the
    // engine, and it cannot set popupType. A native popup window cannot open
    // on a layer-shell surface, so the tooltip stays in the scene.
    T.ToolTip {
        id: tip

        x: Math.round((root.width - width) / 2)
        y: -height - Metrics.space4
        implicitWidth: Math.min(implicitContentWidth + leftPadding + rightPadding, 360)
        implicitHeight: implicitContentHeight + topPadding + bottomPadding
        margins: Metrics.space6
        padding: Metrics.space6
        horizontalPadding: Metrics.space10
        popupType: T.Popup.Item
        visible: (rowHover.hovered || root.latched) && !root.scrollerMoving && text.length > 0
        onClosed: {
            if (root.latched)
                root.latchCleared();
        }
        text: root.effectiveDescription
        delay: root.latched ? 0 : 700
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textLabel
        font.weight: Metrics.weightBody

        contentItem: Text {
            text: tip.text
            textFormat: Text.PlainText
            font: tip.font
            wrapMode: Text.Wrap
            color: Theme.text
        }

        background: Rectangle {
            radius: Metrics.radiusControl
            color: Theme.surface
            border.width: Metrics.lineWidth
            border.color: Theme.line
        }
    }

    Text {
        id: label

        anchors.verticalCenter: parent.verticalCenter
        // A long run of keys leaves some space for the name.
        width: Math.max(Metrics.space48, root.width - keys.width - Metrics.gapLoose)
        text: root.markUpLabel(root.modelData.label, root.queryTerms)
        textFormat: Text.StyledText
        // The row has the name and the keys as its accessible name.
        Accessible.ignored: true
        wrapMode: Text.Wrap
        color: Theme.text
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightBody
    }

    // One line of keys for each binding of the action.
    Column {
        id: keys

        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        spacing: Metrics.space4

        Repeater {
            model: root.modelData.triggers

            delegate: Row {
                id: binding

                required property string modelData

                spacing: Metrics.space4
                anchors.right: parent?.right

                Repeater {
                    model: root.keyTokens(binding.modelData)

                    delegate: Keycap {
                        required property string modelData

                        text: root.capText(modelData)
                        // A search for a key matches no character of the name.
                        lit: root.queryTerms.some(term => modelData.toLocaleLowerCase().indexOf(term) >= 0)
                    }
                }
            }
        }
    }
}
