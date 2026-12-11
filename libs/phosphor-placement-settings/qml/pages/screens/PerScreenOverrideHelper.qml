// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

/**
 * @brief Reusable per-screen override logic for settings pages
 *
 * Reads and writes the settings of a per-monitor card: the override of the
 * screen in scope when there is one, else the global value.
 *
 * Give it the ConfigPage of the page and two of its parts:
 *
 *   PerScreenOverrideHelper {
 *       id: psHelper
 *       controller: root.controller
 *       scope: root.controller.parts.scope
 *       overrides: root.controller.parts.overrides
 *   }
 *
 * Then: psHelper.value(anchor, overrideKey)
 *       psHelper.write(anchor, overrideKey, value)
 *
 * `scope` is the shared MonitorScope, and `overrides` is the
 * PerScreenOverrides part of the domain of the page. The anchor is the anchor
 * of the global setting in the page data. The override key is the key of the
 * per-screen override, which can differ from the config key.
 *
 * For a value whose global form is not the value at an anchor (for example
 * the tuning of the selected algorithm), use the lower functions:
 * psHelper.settingValue(overrideKey, globalValue) and
 * psHelper.writeSetting(overrideKey, value, globalSetter).
 *
 * Resetting a monitor's overrides is owned by the card's MonitorScopeChip,
 * not this helper — the helper reloads reactively when the overrides change
 * (see the Connections below).
 */
QtObject {
    id: helper

    // The ConfigPage of the page and two of its parts.
    property QtObject controller: null
    property QtObject scope: null
    property QtObject overrides: null
    property string selectedScreenName: scope ? scope.scopeScreenName : ""
    readonly property bool isPerScreen: selectedScreenName !== ""
    readonly property bool hasOverrides: isPerScreen && Object.keys(perScreenOverrides).length > 0
    property var perScreenOverrides: ({})

    function reload() {
        // Gate on selectedScreenName directly, NOT the derived isPerScreen
        // property. reload() runs from onSelectedScreenNameChanged, and on the
        // ""→screen transition the isPerScreen binding has not necessarily
        // recomputed yet when this handler fires. Reading a stale isPerScreen
        // (false) would take the else branch and wipe the freshly-scoped
        // overrides to {}, leaving the control stuck on the global value when
        // switching from "All Monitors" to a specific monitor (discussion #661).
        if (selectedScreenName === "" || !overrides)
            perScreenOverrides = {};
        else
            perScreenOverrides = overrides.overrides(selectedScreenName);
    }

    function settingValue(key, globalValue) {
        if (isPerScreen && perScreenOverrides.hasOwnProperty(key))
            return perScreenOverrides[key];

        return globalValue;
    }

    function writeSetting(key, value, globalSetter) {
        if (isPerScreen) {
            // The setter emits the change signal of the domain synchronously,
            // so reload() reinstalls the authoritative (validated, possibly
            // clamped) override map before this returns. Don't write an
            // optimistic local copy — it would clobber that with the raw input
            // and diverge from the backend on any clamped/rejected value.
            overrides.setOverride(selectedScreenName, key, value);
        } else {
            globalSetter(value);
        }
    }

    // The value of the setting at `anchor` for the screen in scope: its
    // override `key` when the screen has one, else the global value.
    function value(anchor, key) {
        return settingValue(key, controller.values[anchor]);
    }

    // Writes the setting at `anchor`: the override `key` of the screen in
    // scope, or the global value under "All Monitors". Give `setter` for a
    // key whose global setter is hand-written, because it clamps or writes
    // more than one key. Without it, the global write goes to the values of
    // the page.
    function write(anchor, key, newValue, setter) {
        writeSetting(key, newValue, setter ? setter : function (globalValue) {
            helper.controller.values[anchor] = globalValue;
        });
    }

    onSelectedScreenNameChanged: reload()

    // Reload when overrides change anywhere for this domain (e.g. a
    // MonitorScopeChip "Reset this monitor" clears the current monitor) so
    // bound card values refresh even though the selected screen didn't change.
    property Connections _overrideWatch: Connections {
        target: helper.overrides
        function onChanged() {
            helper.reload();
        }
    }
}
