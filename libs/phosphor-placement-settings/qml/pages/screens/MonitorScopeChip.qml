// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.animation
import org.phosphor.placementsettings

/**
 * @brief Compact per-monitor scope control for a settings card header.
 *
 * Collapsed it reads "All Monitors"; clicking opens a popover with the spatial
 * DisplayMap to switch to a specific output. When scoped to a monitor the chip
 * shows the connector name + an override dot, and the popover offers a reset.
 *
 * Drives the shared scope (`scopeScreenName`), so the pick persists across
 * every per-monitor card and page. Lives in the header of a ScopedSettingsCard,
 * next to the title.
 *
 * The chip takes the `scope` part of the page (MonitorScope), its `overrides`
 * part (PerScreenOverrides) and the `section` of the card.
 */
Item {
    id: chip

    required property QtObject scope
    required property QtObject overrides
    required property string section

    // The shared scope token. Invariant: it is always a physical-output id
    // (the popover's DisplayMap is physical-only, so every value written here
    // is physical-collapsed). The override poll below keys by it directly, so a
    // future caller that writes a virtual ("id/vs:N") scope would break the
    // override-dot lookup. Keep scope physical.
    readonly property string screenName: scope.scopeScreenName
    readonly property bool isPerScreen: screenName !== ""
    property bool _hasOverride: false

    // Connector-first label for the current scope (tracks scope + screen list).
    readonly property string label: {
        if (screenName === "")
            return PlacementI18n.i18n("All Monitors");
        var arr = scope.screens || [];
        for (var i = 0; i < arr.length; i++) {
            var nm = arr[i].name || "";
            var phys = scope.physicalScreenId(nm);
            if (nm === screenName || phys === screenName)
                return arr[i].connectorName || phys || screenName;
        }
        return screenName;
    }

    function _refresh() {
        // Gate on `screenName` directly, NOT the derived isPerScreen property:
        // _refresh() runs from onScreenNameChanged, and on the ""→monitor
        // transition the isPerScreen binding has not necessarily recomputed
        // yet when this handler fires. Reading a stale isPerScreen (false)
        // would leave _hasOverride false, which hides the override dot and the
        // "Reset this monitor" action when switching from "All Monitors" to a
        // scoped monitor that has overrides (discussion #661).
        if (screenName === "")
            _hasOverride = false;
        else
            _hasOverride = overrides.hasOverrides(screenName, section) === true;
    }
    onScreenNameChanged: _refresh()
    onSectionChanged: _refresh()
    Component.onCompleted: _refresh()

    Connections {
        target: chip.overrides
        function onChanged() {
            chip._refresh();
        }
    }

    implicitWidth: pill.implicitWidth
    implicitHeight: pill.implicitHeight

    Rectangle {
        id: pill

        implicitWidth: pillRow.implicitWidth + Kirigami.Units.largeSpacing
        implicitHeight: pillRow.implicitHeight + Kirigami.Units.smallSpacing
        radius: height / 2
        color: pillMouse.containsMouse || popup.visible ? Qt.tint(Kirigami.Theme.alternateBackgroundColor, Qt.alpha(Kirigami.Theme.hoverColor, 0.12)) : Kirigami.Theme.alternateBackgroundColor
        border.width: 1
        border.color: chip.isPerScreen || popup.visible ? Qt.rgba(Kirigami.Theme.highlightColor.r, Kirigami.Theme.highlightColor.g, Kirigami.Theme.highlightColor.b, 0.6) : Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, Kirigami.Theme.frameContrast)

        RowLayout {
            id: pillRow

            anchors.centerIn: parent
            spacing: Kirigami.Units.smallSpacing / 2

            Kirigami.Icon {
                source: "monitor"
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                Layout.leftMargin: Kirigami.Units.smallSpacing / 2
                color: chip.isPerScreen ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
            }

            Label {
                text: chip.label
                font.pointSize: SmallText.pointSize
            }

            // Override marker for the current scope.
            Rectangle {
                visible: chip._hasOverride
                Layout.preferredWidth: Kirigami.Units.smallSpacing
                Layout.preferredHeight: Kirigami.Units.smallSpacing
                Layout.alignment: Qt.AlignVCenter
                radius: width / 2
                color: Kirigami.Theme.highlightColor
            }

            Kirigami.Icon {
                source: "arrow-down"
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                Layout.rightMargin: Kirigami.Units.smallSpacing / 2
                opacity: 0.6
                rotation: popup.visible ? 180 : 0

                Behavior on rotation {
                    PhosphorMotionAnimation {
                        profile: "widget.hover"
                        durationOverride: Kirigami.Units.shortDuration
                    }
                }
            }
        }

        MouseArea {
            id: pillMouse

            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            hoverEnabled: true
            activeFocusOnTab: true
            Accessible.role: Accessible.ButtonDropDown
            Accessible.name: PlacementI18n.i18nc("@action", "Scope: %1", chip.label)
            Accessible.focusable: true
            Keys.onSpacePressed: popup.visible ? popup.close() : popup.open()
            Keys.onReturnPressed: popup.visible ? popup.close() : popup.open()
            // Numpad Enter alias, matching the sibling card components.
            Keys.onEnterPressed: popup.visible ? popup.close() : popup.open()
            onClicked: popup.visible ? popup.close() : popup.open()
        }

        Behavior on color {
            PhosphorMotionAnimation {
                profile: "widget.hover"
                durationOverride: Kirigami.Units.shortDuration
            }
        }
        Behavior on border.color {
            PhosphorMotionAnimation {
                profile: "widget.hover"
                durationOverride: Kirigami.Units.shortDuration
            }
        }
    }

    Popup {
        id: popup

        y: pill.height + Kirigami.Units.smallSpacing
        // Non-negative margins opt into QQuickPopup's window-edge clamping
        // (same mechanism as WideComboBox's popup): without them the
        // margins stay at the default -1 (no clamping) and a chip near the
        // window's bottom or right edge pushes the popover off-screen.
        topMargin: Kirigami.Units.smallSpacing
        bottomMargin: Kirigami.Units.smallSpacing
        leftMargin: Kirigami.Units.smallSpacing
        rightMargin: Kirigami.Units.smallSpacing
        padding: Kirigami.Units.largeSpacing
        modal: false
        focus: true
        // CloseOnPressOutsideParent, NOT CloseOnPressOutside: a press on the
        // chip itself must not auto-close the popup, or the chip's own
        // click-toggle races it (policy closes on press, then the release's
        // click sees a closed popup and reopens it). Presses on the chip are
        // inside the parent, so only the toggle handler acts on them.
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

        contentItem: ColumnLayout {
            // A colorSet pinned on the Popup node itself is inert: the theme
            // attachment resolves through the *item* parent chain, and both
            // contentItem and background reparent to the popup item (under
            // Overlay), never to the Popup object. So (matching upstream
            // qqc2 ToolTip.qml) the View set is pinned here and on the
            // background Rectangle so DisplayMap, the Reset button, and the
            // frame all resolve content-surface colors.
            Kirigami.Theme.colorSet: Kirigami.Theme.View
            Kirigami.Theme.inherit: false
            spacing: Kirigami.Units.smallSpacing

            DisplayMap {
                Layout.alignment: Qt.AlignHCenter
                appSettings: chip.scope
                overrides: chip.overrides
                overridesSection: chip.section
                // Highlight the shared scope; a pick writes it back.
                selectedScreenName: chip.screenName
                onScreenPicked: name => chip.scope.scopeScreenName = name
            }

            Button {
                Layout.alignment: Qt.AlignRight
                visible: chip.isPerScreen && chip._hasOverride
                text: PlacementI18n.i18n("Reset this monitor")
                icon.name: "edit-clear"
                flat: true
                onClicked: {
                    chip.overrides.clearOverrides(chip.screenName, chip.section);
                }
            }
        }

        background: Rectangle {
            // Same pin as the contentItem root (see comment there): the
            // background parents to the popup item, not the Popup object, so
            // it needs its own View pin to escape the Overlay's palette.
            Kirigami.Theme.colorSet: Kirigami.Theme.View
            Kirigami.Theme.inherit: false
            radius: Kirigami.Units.smallSpacing * 1.5
            color: Kirigami.Theme.backgroundColor
            border.width: 1
            border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, Kirigami.Theme.frameContrast)
        }
    }
}
