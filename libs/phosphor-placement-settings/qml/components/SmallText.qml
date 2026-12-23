// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The pragma and the QT_QML_SINGLETON_TYPE property in CMakeLists are both
// required, as for TriggerLabels.
pragma Singleton

import QtQuick
import org.kde.kirigami as Kirigami

/**
 * @brief The size of the small text of the pages.
 *
 * A small text sets only this size and keeps the font of the application. The
 * small font of the desktop has a family of its own, so a text that takes the
 * whole font ignores the font that the host selected.
 *
 * A desktop that sets no small font gives the default font of Qt, which can be
 * larger than the normal text. The small text is then as large as the normal
 * text.
 */
QtObject {
    readonly property real pointSize: Math.min(Kirigami.Theme.smallFont.pointSize, Kirigami.Theme.defaultFont.pointSize)
}
