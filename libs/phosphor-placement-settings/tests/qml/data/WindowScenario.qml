// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Two windows that offer what PlacementWindow asks of a window, and record
// each call. An item of a page moves from the first window to the second.

import QtQuick
import org.phosphor.placementsettings

QtObject {
    id: scenario

    property Window first: Window {
        property var notifications: []
        property var events: []

        function showPassiveNotification(message) {
            notifications = notifications.concat([message]);
        }
        function holdHistoryInput(owner) {
            events = events.concat(["hold:" + owner.objectName]);
        }
        function releaseHistoryInput(owner) {
            events = events.concat(["release:" + owner.objectName]);
        }

        width: 100
        height: 100

        Item {
            id: pageItem
        }
    }

    property Window second: Window {
        property var events: []

        function holdHistoryInput(owner) {
            events = events.concat(["hold:" + owner.objectName]);
        }
        function releaseHistoryInput(owner) {
            events = events.concat(["release:" + owner.objectName]);
        }

        width: 100
        height: 100
    }

    // A window that offers none of the functions.
    property Window plain: Window {
        width: 100
        height: 100

        Item {
            id: plainItem
        }
    }

    property QtObject owner: QtObject {
        objectName: "dialog"
    }

    readonly property Item item: pageItem

    function toast(message) {
        PlacementWindow.showToast(pageItem, message);
    }
    function toastPlain(message) {
        PlacementWindow.showToast(plainItem, message);
        PlacementWindow.holdHistoryInput(plainItem, owner, true);
        PlacementWindow.holdHistoryInput(plainItem, owner, false);
    }
    function hold(held) {
        PlacementWindow.holdHistoryInput(pageItem, owner, held);
    }
    function moveToSecond() {
        pageItem.parent = second.contentItem;
    }
}
