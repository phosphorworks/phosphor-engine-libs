// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings
import org.phosphor.control

/**
 * @brief The drag-activation trigger row, shared between the advanced
 * Snapping → Overlay → Behavior page and the simple-mode Snapping page.
 *
 * The row serves dual purpose (#249): with "activate on every drag" on, the
 * same triggers DEACTIVATE the overlay, so the title and description invert.
 * resolveActivationActive in the runtime mirrors that inversion, gated on
 * alwaysActiveOnDrag. Both surfaces host this one component so the inversion
 * is stated once and the runtime has a single wording to stay in step with.
 *
 * The hosting page passes its ConfigPage in, whose `triggers` part holds the
 * trigger list. The reveal anchor differs per page and is passed in too,
 * since the search catalog addresses each surface's row by its own id.
 *
 * The wording is overridable per host and defaults to the advanced page's.
 * Simple mode says "show" and "hide" where the advanced page says "activate"
 * and "deactivate", so the two surfaces keep their own vocabulary while the
 * inverting predicate below stays stated once.
 */
SettingsRow {
    id: triggerRow

    /// The ConfigPage of the hosting page.
    required property QtObject controller
    /// Whether the overlay is already on for every drag, which inverts what
    /// holding a trigger does.
    required property bool alwaysActive
    property int controlPreferredWidth: Kirigami.Units.gridUnit * 16
    /// Wording for each side of the inversion. The defaults are the advanced
    /// Behavior page's, so that host declares none of them.
    property string activeTitle: PlacementI18n.i18n("Hold to deactivate")
    property string inactiveTitle: PlacementI18n.i18n("Hold to activate")
    property string activeDescription: PlacementI18n.i18n("Hold a modifier or mouse button while dragging to hide the zone overlay. Esc still cancels the drag entirely.")
    property string inactiveDescription: PlacementI18n.i18n("Hold a modifier or mouse button to show zones while dragging")

    title: triggerRow.alwaysActive ? triggerRow.activeTitle : triggerRow.inactiveTitle
    description: triggerRow.alwaysActive ? triggerRow.activeDescription : triggerRow.inactiveDescription

    ModifierAndMouseCheckBoxes {
        width: triggerRow.controlPreferredWidth
        acceptMode: acceptModeAll
        // With "activate on every drag" on, the sentinel holding that flag
        // takes one of the four stored slots and is stripped from the list
        // below, so Add must stop one early or the merge drops the newest
        // chip on write.
        reservedTriggerSlots: triggerRow.alwaysActive ? 1 : 0
        triggers: triggerRow.controller.parts.triggers.dragActivationTriggers
        defaultTriggers: triggerRow.controller.parts.triggers.defaultDragActivationTriggers
        tooltipEnabled: false
        onTriggersModified: triggers => {
            triggerRow.controller.parts.triggers.dragActivationTriggers = triggers;
        }
    }
}
