// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick

/**
 * The message display: an icon and one string. OverlayService::showMessageCard
 * writes the string for a change that had no effect ("Off on this screen") and
 * for a hint about something that the engine did for the user.
 */
OsdCard {
    property string message
    /// A name of Phosphor.Design's Icons.
    property string messageIcon: "info"

    iconName: messageIcon
    text: message
    // A sentence needs more time than a picture.
    displayDuration: 2500
}
