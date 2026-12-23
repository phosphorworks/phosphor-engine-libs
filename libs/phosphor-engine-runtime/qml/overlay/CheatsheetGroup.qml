// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design

/**
 * One category of the shortcut list: its name and a card with its rows.
 *
 * The packer in CheatsheetContent never divides a group between two columns.
 */
Column {
    id: root

    /// Translated category name.
    required property string name
    /// Catalog rows of this category.
    required property var rows
    /// Catalog id of the row whose tooltip a long press keeps open.
    property string latchedRowId: ""
    property list<string> queryTerms: []
    property bool scrollerMoving: false
    property bool layoutsAreTemplates: false

    signal latchRequested(string rowId)
    signal latchCleared

    Text {
        x: Metrics.padCard
        width: Math.max(0, root.width - 2 * Metrics.padCard)
        height: Metrics.lineLabel + Metrics.space8
        text: root.name
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.muted
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textLabel
        font.weight: Metrics.weightStrong
        Accessible.role: Accessible.Heading
        Accessible.name: root.name
    }

    SettingGroup {
        id: card

        width: root.width

        Repeater {
            model: root.rows

            delegate: CheatsheetRow {
                width: card.width - 2 * Metrics.padCard
                queryTerms: root.queryTerms
                latched: root.latchedRowId.length > 0 && root.latchedRowId === modelData.id
                scrollerMoving: root.scrollerMoving
                layoutsAreTemplates: root.layoutsAreTemplates
                onLatchRequested: root.latchRequested(modelData.id)
                onLatchCleared: root.latchCleared()
            }
        }
    }
}
