// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

/**
 * @brief Stock-animation conflict chip for rule actions.
 *
 * Shown next to an `overrideAnimationShader` action targeting the minimize
 * event or either placement event when KDE's own effect will run alongside
 * the rule's shader: a per-window rule cannot suppress the stock effect
 * (unloading it is global, so the runtime only does that for packs assigned
 * in the animation tree, never for rules). The chip therefore HIDES when a
 * tree-assigned pack already owns the event, because the stock effect is unloaded
 * session-wide then, and there is no double-animation left to warn about
 * (`AnimationsPageController.stockSuppressedEvents` mirrors the compositor's
 * suppression gate and notifies on tree / registry / master-toggle changes).
 * With no controller available the chip falls back to warning on the basic
 * predicate alone. Gated on a non-empty effectId: an empty override is the
 * "no shader" sentinel and removes the conflict instead.
 *
 * Shared by the rule editor's action row and the read-only rule summary so
 * the two surfaces cannot drift. Same chip-plus-tooltip shape as the
 * editor's type-incompatibility warning.
 */
T.Control {
    id: chip

    /// The action JSON (`{ type, event, effectId, ... }`).
    required property var action
    /// AnimationsPageController, or null while the page is still wiring up.
    property var animationsController: null

    readonly property bool _conflict: {
        if (!chip.action || chip.action.type !== "overrideAnimationShader")
            return false;

        if ((chip.action.effectId || "") === "")
            return false;

        if (chip.action.event !== "window.appearance.minimize" && chip.action.event !== "window.movement.placeIn" && chip.action.event !== "window.movement.placeOut")
            return false;

        const suppressed = (chip.animationsController && chip.animationsController.stockSuppressedEvents) || [];
        return suppressed.indexOf(chip.action.event) === -1;
    }

    readonly property string tooltipText: chip.action && chip.action.event !== "window.appearance.minimize" ? PlacementI18n.i18n("A rule cannot turn off the KDE maximize animation for matched windows. If it is enabled in System Settings → Desktop Effects, both animations will play together when such a window maximizes or restores.") : PlacementI18n.i18n("A rule cannot turn off the KDE minimize animation (Magic Lamp or Squash) for matched windows. If one is enabled in System Settings → Desktop Effects, both animations will play together.")

    objectName: "stockAnimationConflictChip"
    visible: _conflict
    padding: 0
    hoverEnabled: true
    activeFocusOnTab: true
    implicitWidth: Metrics.iconSmall
    implicitHeight: Metrics.iconSmall
    Layout.alignment: Qt.AlignVCenter
    Layout.preferredWidth: Metrics.iconSmall
    Layout.preferredHeight: Metrics.iconSmall
    Accessible.role: Accessible.AlertMessage
    Accessible.name: PlacementI18n.i18n("May run alongside the KDE animation for this event")
    Accessible.description: chip.tooltipText

    contentItem: Icon {
        name: "info"
        size: Metrics.iconSmall
        color: Theme.accent
    }

    background: Item {
        FocusRing {
            target: chip
            around: Metrics.radiusInner
        }
    }

    Style.ToolTip {
        id: chipToolTip

        objectName: "stockAnimationConflictToolTip"
        width: Math.min(Metrics.sidePanelWidth, (chip.Window.window ? chip.Window.window.width - 2 * Metrics.space16 : Metrics.sidePanelWidth))
        visible: chip.visible && (chip.hovered || chip.activeFocus)
        delay: 500
        text: chip.tooltipText
    }
}
