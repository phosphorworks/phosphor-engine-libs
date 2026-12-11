// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A scenario of test_menu_order. Each step changes the screens and the
// aspect-ratio labels, and checks the order of the "Edit on" items and of the
// aspect-ratio items on the next turn of the event loop. Every seventh step
// builds the menu again in an asynchronous Loader, and every third step shows
// it for a snapping or a tiling layout, or closes it. While the menu is open,
// an item is current, and it must stay current when items before it come or
// go.

import QtQuick
import QtQuick.Controls
import org.phosphor.placementsettings

Window {
    id: win

    property int step: 0
    // The step at which the current build started. A build takes its model
    // from this step, so the model does not change while the build runs.
    property int buildStep: 0
    property var failures: []
    property bool finished: false
    // Set by the test once the engine has an incubation controller.
    property bool running: false
    readonly property var aspectKeys: ["any", "standard", "ultrawide", "super-ultrawide", "portrait"]

    // One screen gives no "Edit on" items, so the counts 0 to 4 cover the
    // empty list too.
    function screensFor(n) {
        let s = [];
        for (let i = 0; i < n % 5; ++i)
            s.push({
                "name": "S" + i,
                "displayLabel": "S" + i + "-" + n,
                "isPrimary": i === 0
            });
        return s;
    }
    function labelsFor(n) {
        let l = {};
        for (const k of aspectKeys)
            l[k] = k + "-" + n;
        return l;
    }
    function texts(menu, from, to) {
        let r = [];
        for (let i = from; i < to; ++i) {
            const it = menu.itemAt(i);
            r.push(it instanceof MenuSeparator ? "separator" : it.text);
        }
        return r.join(",");
    }
    // The items after Edit, as many as there are "Edit on" items.
    function screenItems(menu) {
        let edit = -1;
        let n = 0;
        for (let i = 0; i < menu.count; ++i) {
            const it = menu.itemAt(i);
            if (it.text === "Edit")
                edit = i;
            else if (it.text && it.text.startsWith("Edit on "))
                ++n;
        }
        return edit < 0 ? "no Edit item" : texts(menu, edit + 1, edit + 1 + n);
    }
    function expectedScreenItems(screens) {
        if (screens.length < 2)
            return "";
        return screens.map(s => "Edit on " + s.displayLabel).join(",");
    }
    // The current item before a change, or null.
    function currentOf(menu) {
        return menu.currentIndex >= 0 ? menu.itemAt(menu.currentIndex) : null;
    }
    // After a change, the current item is the same item, or there is none
    // when the change removed it.
    function checkCurrent(menu, before) {
        let at = -1;
        for (let i = 0; i < menu.count; ++i) {
            if (menu.itemAt(i) === before)
                at = i;
        }
        if (menu.currentIndex !== at)
            failures = failures.concat(["step " + step + ": current index " + menu.currentIndex + ", expected " + at]);
    }
    function check() {
        const host = ld.item;
        const s = step;
        Qt.callLater(function () {
            if (!host || ld.item !== host)
                return;
            const m = host.menu;
            const e = expectedScreenItems(host.screens) + " | " + aspectKeys.map(k => host.labels[k]).join(",");
            const sub = m._aspectRatioSubMenuHolder;
            const a = screenItems(m) + " | " + texts(sub, 0, sub.count);
            if (e !== a)
                failures = failures.concat(["step " + s + ": expected " + e + ", got " + a]);
        });
    }

    width: 600
    height: 900
    visible: true

    Loader {
        id: ld

        active: win.running
        asynchronous: true
        onLoaded: win.check()

        sourceComponent: Item {
            id: host

            property alias menu: menu
            property var screens: win.screensFor(win.buildStep)
            property var labels: win.labelsFor(win.buildStep)

            anchors.fill: parent

            LayoutContextMenu {
                id: menu

                library: QtObject {}
                edits: QtObject {}
                appSettings: ({})
                aspectRatioLabels: host.labels

                scope: QtObject {
                    readonly property var screens: host.screens
                }
            }
        }
    }

    Timer {
        interval: 5
        repeat: true
        running: win.running && !win.finished
        onTriggered: {
            win.step++;
            if (win.step > 600) {
                win.finished = true;
                return;
            }
            if (win.step % 7 === 0) {
                // A build that is still running finishes first, then the
                // next build starts (see test_menu_order.cpp).
                ld.asynchronous = false;
                ld.active = false;
                ld.asynchronous = true;
                win.buildStep = win.step;
                ld.active = true;
                return;
            }
            const host = ld.item;
            if (!host)
                return;
            if (win.step % 3 === 0) {
                if (host.menu.opened)
                    host.menu.close();
                else
                    host.menu.showForLayout({
                        "id": "layout" + win.step,
                        "isAutotile": win.step % 2 === 0
                    });
            }
            const m = host.menu;
            if (m.visible && m.count > 0)
                m.currentIndex = win.step % m.count;
            const before = win.currentOf(m);
            host.screens = win.screensFor(win.step);
            host.labels = win.labelsFor(win.step);
            win.checkCurrent(m, before);
            win.check();
        }
    }
}
