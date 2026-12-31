// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// Cover for a live shader preview while stages compile or after a compile error.
// Uses an opaque background when covering a live ShaderEffectSource that must
// keep rendering underneath to reach readiness.
Rectangle {
    id: root

    property color backgroundColor: "transparent"
    property string text: PlacementI18n.i18nc("@info:placeholder shader preview", "Preview unavailable")

    color: root.backgroundColor

    Text {
        anchors.fill: parent
        anchors.margins: Metrics.space8
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        font.family: Metrics.fontUi
        font.pixelSize: Metrics.textBody
        font.weight: Metrics.weightBody
        wrapMode: Text.WordWrap
        elide: Text.ElideRight
        color: Theme.muted
        text: root.text
        textFormat: Text.PlainText
    }
}
