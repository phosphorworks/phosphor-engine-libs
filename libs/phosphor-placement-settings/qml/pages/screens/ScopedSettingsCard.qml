// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.control
import org.phosphor.placementsettings

// A settings card with the monitor scope chip after its title. The chip
// picks the monitor that the rows of the card edit. Bind the values of the
// rows to the scope through a PerScreenOverrideHelper, so they show the
// chosen monitor. The chip is made only when `scope` and `scopeOverrides`
// are both set.
SettingsCard {
    id: root

    /// The per-monitor scope (MonitorScope): the chosen monitor.
    property QtObject scope: null
    /// The per-monitor overrides (PerScreenOverrides) of the pages.
    property QtObject scopeOverrides: null
    /// The section of the overrides that the chip shows the state of.
    property string scopeSection: ""

    headerAccessory: root.scope !== null && root.scopeOverrides !== null ? chipComponent : null

    Component {
        id: chipComponent

        MonitorScopeChip {
            scope: root.scope
            overrides: root.scopeOverrides
            section: root.scopeSection
        }
    }
}
