// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

.pragma library

// The entries of a ScreenBar, one for each physical monitor of @p scope. The virtual screens of a
// monitor share its entry. The name of the primary monitor says that it is the primary one, as in
// the rule editor. @p i18n is PlacementI18n. With @p fullName, the entry shows the name of the
// monitor and not only its connector.
function fromScope(scope, i18n, fullName) {
    const screens = scope && scope.screens ? scope.screens : [];
    const entries = [];
    const byId = {};
    for (let i = 0; i < screens.length; ++i) {
        const screen = screens[i];
        if (!screen)
            continue;
        const name = String(screen.name || "");
        const id = typeof scope.physicalScreenId === "function" ? String(scope.physicalScreenId(name) || name) : name;
        if (id === "")
            continue;
        let entry = byId[id];
        if (!entry) {
            entry = {
                "id": id,
                "label": String((fullName && screen.displayLabel) || screen.connectorName || id),
                "primary": false
            };
            byId[id] = entry;
            entries.push(entry);
        }
        // Any virtual screen of the monitor can be the primary one.
        if (screen.isPrimary && !entry.primary) {
            entry.primary = true;
            entry.label = i18n.i18nc("monitor name, then the primary-monitor marker", "%1 · %2", entry.label, i18n.i18n("Primary"));
        }
    }
    return entries;
}
