// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick

// Ctrl+F goes to the search field of the page or the dialog.
//
//   SearchField { id: search }
//   FindShortcut { field: search }
Shortcut {
    id: shortcut

    required property Item field

    sequences: [StandardKey.Find]
    enabled: field.visible && field.enabled
    onActivated: {
        // SettingsFlickable moves a control into view when it gets the focus from the Tab key. The field can
        // have the focus already while it is out of view, so it gives the focus up first.
        shortcut.field.focus = false;
        shortcut.field.forceActiveFocus(Qt.TabFocusReason);
        shortcut.field.selectAll();
    }
}
