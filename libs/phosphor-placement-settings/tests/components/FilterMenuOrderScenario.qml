// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// A scenario of test_menu_order. Each step changes `groups` and
// checks the menu order on the next turn of the event loop. Every seventh step
// builds the button again in an asynchronous Loader, and every third step
// opens or closes its menu. While the menu is open, a row is current, and it
// must stay current when rows before it come or go.

import QtQuick
import QtQuick.Templates as T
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

    function groupsFor(n) {
        if (n % 5 === 0)
            return [];
        let g = [];
        for (let k = 0; k < (n % 3) + 1; ++k) {
            let grp = [];
            for (let i = 0; i < ((n + k) % 4) + 1; ++i)
                grp.push({
                    "key": "k" + k + "_" + i,
                    "label": "L" + k + "_" + i,
                    "count": n
                });
            g.push(grp);
        }
        return g;
    }
    function expected(groups) {
        let r = [];
        for (const grp of groups) {
            if (!grp.length)
                continue;
            if (r.length)
                r.push("separator");
            for (const o of grp)
                r.push(o.label + " (" + o.count + ")");
        }
        if (r.length)
            r.push("separator");
        r.push("Reset Filters");
        return r.join(",");
    }
    function menuOf(button) {
        for (const c of button.data) {
            if (c instanceof T.Menu)
                return c;
        }
        return null;
    }
    function actual(menu) {
        let r = [];
        for (let i = 0; i < menu.count; ++i) {
            const it = menu.itemAt(i);
            r.push(it instanceof T.MenuSeparator ? "separator" : it.text);
        }
        return r.join(",");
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
        const b = ld.item;
        const s = step;
        Qt.callLater(function () {
            if (!b || ld.item !== b)
                return;
            const e = expected(b.groups);
            const a = actual(menuOf(b));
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

        sourceComponent: FilterMenuButton {
            groups: win.groupsFor(win.buildStep)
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
            if (!ld.item)
                return;
            const m = win.menuOf(ld.item);
            if (win.step % 3 === 0) {
                if (m.opened)
                    m.close();
                else
                    m.popup();
            }
            if (m.visible && m.count > 0)
                m.currentIndex = win.step % m.count;
            const before = win.currentOf(m);
            ld.item.groups = win.groupsFor(win.step);
            win.checkCurrent(m, before);
            win.check();
        }
    }
}
