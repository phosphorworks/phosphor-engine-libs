// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
.pragma library

// The ordered insert of an Instantiator's objects into a Menu. A Menu cannot
// hold a Repeater: the Repeater stacks each delegate against its siblings in
// the menu's list view, which prints "Cannot stack" warnings and puts rows
// that are inserted later in the wrong place. So a menu with rows from a
// model uses an Instantiator and inserts each object from its onObjectAdded.
//
// When the menu is built asynchronously (a page in an asynchronous Loader),
// the objects can finish out of order. An insert at the model index then puts
// a row before rows that come earlier in the model, or past the end of the
// rows. insertInOrder() puts the object after the rows of the same
// Instantiator that come before it in the model and are already in the menu.
// Every insert and remove keeps the current item of the menu current (see
// keepCurrent()).

// True when `item` is one of the items of `menu`.
function menuHolds(menu, item) {
    if (!item)
        return false;
    for (let k = 0; k < menu.count; ++k) {
        if (menu.itemAt(k) === item)
            return true;
    }
    return false;
}

// The index of `item` in `menu`, or -1.
function indexIn(menu, item) {
    if (!item)
        return -1;
    for (let k = 0; k < menu.count; ++k) {
        if (menu.itemAt(k) === item)
            return k;
    }
    return -1;
}

// Runs `change`, which inserts or removes items of `menu`, and keeps the
// current item of the menu current. A current item that `change` removes
// leaves no current item.
//
// The menu's ListView applies a change to its model once a frame. Until then,
// a write to the menu's currentIndex (from the pointer, the keyboard, popup()
// or close()) makes the ListView apply the change first, and when the change
// moves or removes the ListView's current item, the ListView gives the focus
// to another item, which sets the menu's currentIndex again. In the
// org.kde.desktop style, whose ListView binds currentIndex to the menu's, that
// is a binding loop. So the ListView applies the change at once.
//
// A Menu also does not move currentIndex when an item before it comes or
// goes, so the index is set again to the current item.
function keepCurrent(menu, change) {
    const current = menu.currentIndex >= 0 ? menu.itemAt(menu.currentIndex) : null;
    change();
    const view = menu.contentItem;
    if (view && typeof view.forceLayout === "function")
        view.forceLayout();
    const index = indexIn(menu, current);
    if (menu.currentIndex !== index)
        menu.currentIndex = index;
}

// Inserts `object`, which `instantiator` made for model row `index`, into
// `menu`. The rows of the Instantiator start after `anchor`, an item of the
// menu, or at the top of the menu when `anchor` is null or not in the menu.
function insertInOrder(menu, instantiator, index, object, anchor) {
    let at = indexIn(menu, anchor) + 1;
    for (let i = 0; i < index; ++i) {
        if (menuHolds(menu, instantiator.objectAt(i)))
            ++at;
    }
    keepCurrent(menu, function () {
        menu.insertItem(at, object);
    });
}

// Removes `object`, an item that an Instantiator made, from `menu`.
function remove(menu, object) {
    keepCurrent(menu, function () {
        menu.removeItem(object);
    });
}
