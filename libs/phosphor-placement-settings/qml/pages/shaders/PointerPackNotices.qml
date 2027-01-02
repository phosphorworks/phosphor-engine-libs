// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

// The two notices a pointer pack's preview carries, read from the pack's own
// metadata. Collapses to nothing when neither notice applies.
Column {
    id: root

    /// PointerPreviewController, handed down by the host. Null renders no notice.
    property QtObject previewController: null
    /// The pack the notices describe.
    property string packId: ""

    /// A binding reads this to run its invokable call again after a change of the packs.
    readonly property int _rev: previewController ? previewController.previewRevision : 0

    readonly property var _info: {
        void root._rev;
        return (previewController && packId.length > 0) ? (previewController.packInfo(packId) || ({})) : ({});
    }
    readonly property bool _paintsAboveCursor: _info.layer === "above"
    readonly property bool _needsCursorSprite: _info.needsCursor === true

    spacing: Metrics.space6
    visible: _paintsAboveCursor || _needsCursorSprite

    InlineMessage {
        width: parent.width
        visible: root._paintsAboveCursor
        kind: "info"
        text: PlacementI18n.i18nc("@info pointer preview note", "This pack paints over the cursor, so the system cursor is hidden and drawn after the pack.")
    }

    InlineMessage {
        width: parent.width
        visible: root._needsCursorSprite
        kind: "info"
        text: PlacementI18n.i18nc("@info pointer preview limitation", "This pack samples the cursor image. The preview stands a plain arrow in for your cursor theme.")
    }
}
