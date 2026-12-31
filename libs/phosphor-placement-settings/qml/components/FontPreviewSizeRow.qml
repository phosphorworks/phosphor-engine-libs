// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// The size of the sample text in a font dialog. The size is for the sample only, and no setting
// keeps it.
//
//   FontPreviewSizeRow { id: size; width: parent.width }
//   Text { font.pixelSize: size.value }
SettingGroup {
    id: root

    property int value: 28

    SettingRow {
        text: PlacementI18n.i18n("Size")

        Style.Slider {
            id: sizeSlider

            objectName: "fontPreviewSizeSlider"
            from: 8
            to: 72
            stepSize: 1
            suffix: "px"
            Accessible.name: PlacementI18n.i18n("Size")
            onMoved: root.value = value

            Binding {
                target: sizeSlider
                property: "value"
                value: root.value
                when: !sizeSlider.pressed
                restoreMode: Binding.RestoreNone
            }
        }
    }
}
