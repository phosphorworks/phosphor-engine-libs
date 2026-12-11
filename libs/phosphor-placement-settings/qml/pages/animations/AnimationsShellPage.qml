// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later
import QtQuick
import org.phosphor.placementsettings

// The surfaces of the desktop shell: the applet popups, such as the
// application launcher, the popups of the system tray and the expanded view of
// a widget. The rows are appearance rows like the Windows page. They are on
// the `shell` root, which resolves its shader inside itself
// (shaderPathIsolationRoot). Nothing set for the user's own windows reaches
// these surfaces, so every row reads "no shader" until the user picks one.
//
// "All Shell Surfaces" is the `shell` cascade parent. Its shader and timing
// apply to both events by inheritance, and each event can override it.
//
// Panels have no rows. A panel is mapped once for the session and hides by
// sliding under the screen edge, not by closing. So it reaches no
// window-lifecycle hook that an event can follow.
//
// Card list is viewport-virtualized by AnimationEventCardList.
AnimationEventCardList {
    Accessible.name: PlacementI18n.i18n("Desktop shell animation events")
    headerText: PlacementI18n.i18n("Animations for the surfaces that the desktop shell owns, like the application launcher and the popups of the system tray. A shader that you pick for your windows does not apply here. Until you pick a shader, the desktop shell animates these surfaces itself. “All Shell Surfaces” is the default for both events. Each event can override it. Panels have no rows, because a panel stays on the screen for the whole session.")
    eventModel: [
        {
            "eventPath": "shell",
            "eventLabel": PlacementI18n.i18nc("@item the category root card that every shell surface inherits from", "All Shell Surfaces"),
            "isParentNode": true
        },
        {
            "eventPath": "shell.appletPopup.show",
            "eventLabel": PlacementI18n.i18n("Applet Popup Shown"),
            "isParentNode": false
        },
        {
            "eventPath": "shell.appletPopup.hide",
            "eventLabel": PlacementI18n.i18n("Applet Popup Hidden"),
            "isParentNode": false
        }
    ]
}
