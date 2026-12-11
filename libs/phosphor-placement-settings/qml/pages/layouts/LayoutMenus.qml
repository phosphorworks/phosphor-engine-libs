// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

pragma Singleton

import QtQuick

// The layout context menu of each window, made once for the window. The menu
// is a child of the content item of the window, not of a page: a page is in
// a Loader, and Qt 6 can crash when a Loader destroys a Menu with its popup
// chain. Every layout page of a window shares the menu, so each page checks
// that a signal of the menu is for its own family of layouts.
QtObject {
    id: menus

    property Component _menuComponent: Component {
        LayoutContextMenu {}
    }
    // The menus that exist: each window with its menu. The list changes in
    // place and never notifies, because the layout pages call contextMenu()
    // from a binding, and a notifying write there is a binding loop.
    readonly property var _store: ({
            "menus": []
        })

    /// The menu of @p window, made with the given parts when the window has
    /// none. Null when @p window is null or the menu cannot be made. Any
    /// QQuickWindow is accepted, also the plain window of a QQuickView.
    function contextMenu(window: QtObject, library: QtObject, scope: QtObject, edits: QtObject): QtObject {
        if (!window || !window.contentItem)
            return null;
        const kept = [];
        let found = null;
        for (const entry of menus._store.menus) {
            if (!entry.window || !entry.menu)
                continue;
            kept.push(entry);
            if (entry.window === window)
                found = entry.menu;
        }
        if (!found) {
            found = menus._menuComponent.createObject(window.contentItem, {
                "library": library,
                "scope": scope,
                "edits": edits
            });
            if (found)
                kept.push({
                    "window": window,
                    "menu": found
                });
        }
        menus._store.menus = kept;
        return found;
    }
}
