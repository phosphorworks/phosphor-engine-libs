// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma Singleton

import QtQuick

// What the pages of the module ask of the window that shows them. Each call
// takes an item of the page and finds its window through `Window.window`.
// When the window does not offer the function (another host shows the page),
// the call does nothing.
QtObject {
    /// Shows @p message as a short notification of the window of @p item.
    function showToast(item: Item, message: string): void {
        const w = item ? item.Window.window : null;
        if (w && typeof w.showPassiveNotification === "function")
            w.showPassiveNotification(message);
    }

    /// Holds the back and forward inputs of the window of @p item for
    /// @p owner while @p held is true, and releases them when it is false.
    /// A page calls it when its own dialogs open and close, and with false
    /// when it is destroyed. The release goes to the window that took the
    /// hold, also when the page is out of that window by then.
    function holdHistoryInput(item: Item, owner: QtObject, held: bool): void {
        const kept = [];
        let holder = null;
        for (const hold of _holds) {
            if (hold.owner === owner)
                holder = hold.window;
            else if (hold.owner && hold.window)
                kept.push(hold);
        }
        if (holder && typeof holder.releaseHistoryInput === "function")
            holder.releaseHistoryInput(owner);
        if (held) {
            const w = item ? item.Window.window : null;
            if (w && typeof w.holdHistoryInput === "function") {
                w.holdHistoryInput(owner);
                kept.push({
                    "owner": owner,
                    "window": w
                });
            }
        }
        _holds = kept;
    }

    // The holds that the pages took: each owner with the window that holds
    // for it.
    property var _holds: []
}
