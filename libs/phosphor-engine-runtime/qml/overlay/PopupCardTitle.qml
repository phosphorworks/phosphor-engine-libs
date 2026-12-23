// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design

/**
 * The title of a popup card. The layout picker and the shortcut list use it,
 * so that the two titles are the same.
 */
Text {
    textFormat: Text.PlainText
    color: Theme.text
    font.family: Metrics.fontUi
    font.pixelSize: Metrics.textHeading
    font.weight: Metrics.weightStrong
    Accessible.role: Accessible.Heading
    Accessible.name: text
}
