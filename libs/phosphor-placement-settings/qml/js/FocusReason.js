// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

.pragma library

/**
 * Returns the reason to give when the focus moves from @p item to a place that
 * the user did not pick. A control that shows the focus hands that on, so a user
 * of the keyboard continues to see the place. Read it before the item hides.
 *
 * @param {Item} item  - the item that has the keyboard now, or null
 * @returns {int} Qt.TabFocusReason or Qt.OtherFocusReason
 */
function handOn(item) {
    // A text field has no `visualFocus`.
    const shows = item?.visualFocus ?? [Qt.TabFocusReason, Qt.BacktabFocusReason].includes(item?.focusReason);
    return shows ? Qt.TabFocusReason : Qt.OtherFocusReason;
}

/**
 * Gives the keyboard to @p item with @p reason. When a popup closes, Qt gives the
 * focus back itself, for the reason "popup". The item then has the keyboard
 * already, and forceActiveFocus() does not change the reason.
 *
 * @param {Item} item       - the item to give it to
 * @param {int} reason      - a Qt.FocusReason, for example from handOn()
 */
function give(item, reason) {
    item.forceActiveFocus(reason);
    if (item.focusReason !== undefined)
        item.focusReason = reason;
}
