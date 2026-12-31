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
 * @brief "This event cannot be driven per window" chip for rule actions.
 *
 * Shown next to any animation rule action whose event is one the compositor
 * resolves WITHOUT a window: the desktop switches, the scrolling strip, the
 * OSDs, the panels, the editor's own widgets, and the whole shell subtree. A
 * rule's animation action is matched against a window, so on one of those
 * events the action is stored, listed, and never consulted.
 *
 * The picker no longer OFFERS such an event, so a rule can only carry one if it
 * was authored before that filter existed (or by hand). The chip is what makes
 * that rule legible rather than merely silent: without it, the row renders a
 * perfectly ordinary-looking action that does nothing, with nothing on screen
 * to say why.
 *
 * WHICH REMEDY THE TOOLTIP OFFERS. Not every windowless event can be set on the
 * Animations pages either, so the wording branches. Of the events this chip can
 * appear on, the `editor.*`, `widget.*`, `panel.*`, `cursor.*` and `shader.*`
 * families plus `osd.pop` carry no shader leg at all. `shaderConsumedLeafEventPaths`
 * excludes them and AnimationProfileEditor hides its whole shader section on
 * them. Telling the owner of such a rule to go and set the shader there would
 * send them to a page with no shader picker on it, so on that combination the
 * tooltip says the event takes no shader instead of pointing anywhere.
 *
 * Deliberately NOT a ValidationIssue. Those gate `canSave` in RuleEditorBody,
 * so an existing rule naming `desktop.switch` would become unsaveable the
 * moment its owner opened it to rename it or flip its enabled state, and a rule
 * that is inert is not broken enough to justify that. The stock-animation
 * conflict chip takes the same shape for the same reason. It uses an
 * information glyph where this one uses a warning glyph, because a doubled
 * animation still runs whereas this action never does.
 *
 * BOUNDARY. `_inert` requires the event to be a real taxonomy path, so a rule
 * carrying a typo or a path some other build removed stays unmarked and renders
 * as `(missing: ...)` in the picker, which is the honest reading for it. A
 * category path such as `window.appearance` is a real taxonomy path and would
 * be marked, but no shipped surface can store one: the picker skips category
 * rows, and the C++ seeds the param empty.
 *
 * Shared by the rule editor's action row and the read-only rule summary so the
 * two surfaces cannot drift.
 */
T.Control {
    id: chip

    /// The action JSON (`{ type, event, ... }`).
    required property var action
    /// AnimationsPageController, or null while the page is still wiring up.
    property var animationsController: null

    /// Every action type that carries an `event` param resolved through the
    /// rule tier. Spelled here rather than tested as "has an event key",
    /// because a future action could carry an event for some other purpose.
    readonly property list<string> _animationActionTypes: ["overrideAnimationShader", "overrideAnimationTiming", "overrideAnimationCurve"]

    /// The action's event path, or "" when this action carries none.
    readonly property string _event: {
        if (!chip.action || chip._animationActionTypes.indexOf(chip.action.type) === -1)
            return "";
        return chip.action.event || "";
    }

    readonly property bool _inert: {
        if (chip._event === "")
            return false;

        // No controller means the page is still wiring up. Stay hidden rather
        // than guessing: the alternative is flashing a warning on every action
        // for one frame during load.
        if (!chip.animationsController)
            return false;

        // An event this build does not know is not "not per window", it is not
        // an event. The picker already says so by rendering "(missing: ...)".
        if (!chip.animationsController.isValidEventPath(chip._event))
            return false;

        return !chip.animationsController.eventPathAcceptsWindowRules(chip._event);
    }

    /// True when the remedy the tooltip would otherwise name does not exist:
    /// a shader override on an event that carries no shader leg anywhere.
    readonly property bool _noShaderAnywhere: chip._inert && chip.action.type === "overrideAnimationShader" && !chip.animationsController.supportsShaderLeg(chip._event)

    readonly property string tooltipText: chip._noShaderAnywhere ? PlacementI18n.i18n("Rules match windows, and this event does not belong to a window, so this action never runs. This event takes no shader anywhere, so the action can be removed.") : PlacementI18n.i18n("Rules match windows, and this event does not belong to a window, so this action never runs. Set the animation for this event on the Animations pages instead, where it applies everywhere.")

    objectName: "inertAnimationEventChip"
    visible: _inert
    padding: 0
    hoverEnabled: true
    // Reachable by keyboard as well as by pointer, so a screen reader or
    // keyboard user can reach the explanation for why the rule does nothing.
    activeFocusOnTab: true
    implicitWidth: Metrics.iconSmall
    implicitHeight: Metrics.iconSmall
    Layout.alignment: Qt.AlignVCenter
    Layout.preferredWidth: Metrics.iconSmall
    Layout.preferredHeight: Metrics.iconSmall
    // Icon-only, so it needs a role of its own or a screen reader passes over
    // the one thing on screen that explains why the rule does nothing.
    Accessible.role: Accessible.AlertMessage
    Accessible.name: PlacementI18n.i18n("This event is not driven per window, so the rule cannot change it")
    Accessible.description: chip.tooltipText

    contentItem: Icon {
        name: "warning"
        size: Metrics.iconSmall
        color: Theme.warning
    }

    background: Item {
        FocusRing {
            target: chip
            around: Metrics.radiusInner
        }
    }

    Style.ToolTip {
        id: chipToolTip

        objectName: "inertAnimationEventToolTip"
        width: Math.min(Metrics.sidePanelWidth, (chip.Window.window ? chip.Window.window.width - 2 * Metrics.space16 : Metrics.sidePanelWidth))
        visible: chip.visible && (chip.hovered || chip.activeFocus)
        delay: 500
        text: chip.tooltipText
    }
}
