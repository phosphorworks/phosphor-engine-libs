// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.control as PhosphorControl
import org.phosphor.placementsettings

// General settings: On-Screen Display, host extensions, Layout assignment,
// Window filtering, and Configuration backup/restore/reset.
Item {
    id: root

    required property QtObject controller
    property PhosphorControl.ApplicationController settingsApp: null

    // Parts supplied by the General ConfigPage.
    readonly property QtObject general: root.controller.parts.general
    readonly property QtObject edits: root.controller.parts.edits
    readonly property QtObject transfer: root.controller.parts.transfer
    readonly property QtObject _page: root.controller
    readonly property Item _overlay: T.Overlay.overlay

    property int _rev: 0

    readonly property var _switchModeOptions: [
        {
            "text": PlacementI18n.i18n("Remember"),
            "value": false
        },
        {
            "text": PlacementI18n.i18n("This session only"),
            "value": true
        }
    ]

    function revealAnchor(anchor: string): void {
        scroller.revealAnchor(anchor);
    }

    function _optionIndex(options, value): int {
        if (!options || options.length === 0)
            return 0;
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === value)
                return i;
        }
        return 0;
    }

    function _isModified(anchor: string): bool {
        void root._rev;
        if (!root._page || !root._page.values)
            return false;
        const meta = root._page.meta(anchor);
        if (!meta || meta.defaultValue === undefined)
            return false;
        const current = root._page.values[anchor];
        const def = meta.defaultValue;
        if (typeof def === "boolean")
            return Boolean(current) !== def;
        if (typeof def === "number")
            return Math.abs(Number(current) - def) > 0.0001;
        return String(current ?? "") !== String(def ?? "");
    }

    function _reset(anchor: string): void {
        if (root._page)
            root._page.resetAnchors([anchor]);
    }

    function _parsePixelSpin(text: string, locale, fallback: int): int {
        const trimmed = text.trim();
        if (trimmed === "" || trimmed.toLowerCase() === PlacementI18n.i18n("Off").toLowerCase())
            return 0;
        const unit = PlacementI18n.i18nc("pixel unit", "px").toLowerCase();
        const cleaned = trimmed.toLowerCase().endsWith(unit) ? trimmed.slice(0, trimmed.length - unit.length).trim() : trimmed;
        try {
            const parsed = Number.fromLocaleString(locale, cleaned);
            if (isFinite(parsed))
                return Math.round(parsed);
        } catch (e) {}
        return fallback;
    }

    Connections {
        target: root._page

        function onChanged() {
            root._rev = root._rev + 1;
        }
    }

    Connections {
        target: root.transfer

        function onFailed(reason) {
            PlacementWindow.showToast(root, reason);
        }
    }

    component OsdSection: SettingSection {
        id: osdSection

        required property QtObject controller
        readonly property string searchAnchor: "onScreenDisplay"
        readonly property var _overlayOptions: osdSection.controller.options("overlayDisplayMode")

        objectName: "sectionOnScreenDisplay"
        text: PlacementI18n.i18n("On-screen display")

        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, osdSection)
        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, osdSection)

        SettingGroup {
            width: parent.width

            SettingRow {
                id: showOsdRow

                readonly property string searchAnchor: "showOsd"

                objectName: "rowShowOsd"
                text: PlacementI18n.i18n("Displays")
                modified: root._isModified(searchAnchor)
                onReset: root._reset(searchAnchor)

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, showOsdRow)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, showOsdRow)

                Style.Switch {
                    id: showOsdSwitch

                    objectName: "showOsdSwitch"
                    Accessible.name: PlacementI18n.i18n("Show on-screen displays")
                    onToggled: PlacementContext.settings.showOsd = checked

                    Binding {
                        target: showOsdSwitch
                        property: "checked"
                        value: PlacementContext.settings ? Boolean(PlacementContext.settings.showOsd) : false
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingRow {
                id: osdOnLayoutSwitchRow

                readonly property string searchAnchor: "osdOnLayoutSwitch"

                objectName: "rowOsdOnLayoutSwitch"
                enabled: PlacementContext.settings ? Boolean(PlacementContext.settings.showOsd) : false
                text: PlacementI18n.i18n("Layout switch OSD")
                modified: root._isModified(searchAnchor)
                onReset: root._reset(searchAnchor)

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, osdOnLayoutSwitchRow)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, osdOnLayoutSwitchRow)

                Style.Switch {
                    id: osdOnLayoutSwitch

                    objectName: "osdOnLayoutSwitchSwitch"
                    Accessible.name: PlacementI18n.i18n("Show OSD on layout switch")
                    onToggled: PlacementContext.settings.showOsdOnLayoutSwitch = checked

                    Binding {
                        target: osdOnLayoutSwitch
                        property: "checked"
                        value: PlacementContext.settings ? Boolean(PlacementContext.settings.showOsdOnLayoutSwitch) : false
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingRow {
                id: osdOnDesktopSwitchRow

                readonly property string searchAnchor: "osdOnDesktopSwitch"

                objectName: "rowOsdOnDesktopSwitch"
                enabled: PlacementContext.settings ? Boolean(PlacementContext.settings.showOsd) : false
                text: PlacementI18n.i18n("Desktop switch OSD")
                modified: root._isModified(searchAnchor)
                onReset: root._reset(searchAnchor)

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, osdOnDesktopSwitchRow)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, osdOnDesktopSwitchRow)

                Style.Switch {
                    id: osdOnDesktopSwitch

                    objectName: "osdOnDesktopSwitchSwitch"
                    Accessible.name: PlacementI18n.i18n("Show OSD on desktop switch")
                    onToggled: PlacementContext.settings.showOsdOnDesktopSwitch = checked

                    Binding {
                        target: osdOnDesktopSwitch
                        property: "checked"
                        value: PlacementContext.settings ? Boolean(PlacementContext.settings.showOsdOnDesktopSwitch) : false
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingRow {
                id: navigationOsdRow

                readonly property string searchAnchor: "navigationOsd"

                objectName: "rowNavigationOsd"
                enabled: PlacementContext.settings ? Boolean(PlacementContext.settings.showOsd) : false
                text: PlacementI18n.i18n("Keyboard navigation OSD")
                modified: root._isModified(searchAnchor)
                onReset: root._reset(searchAnchor)

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, navigationOsdRow)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, navigationOsdRow)

                Style.Switch {
                    id: navigationOsdSwitch

                    objectName: "navigationOsdSwitch"
                    Accessible.name: PlacementI18n.i18n("Show keyboard navigation OSD")
                    onToggled: PlacementContext.settings.showNavigationOsd = checked

                    Binding {
                        target: navigationOsdSwitch
                        property: "checked"
                        value: PlacementContext.settings ? Boolean(PlacementContext.settings.showNavigationOsd) : false
                        restoreMode: Binding.RestoreNone
                    }
                }
            }

            SettingRow {
                id: overlayDisplayModeRow

                readonly property string searchAnchor: "overlayDisplayMode"

                objectName: "rowOverlayDisplayMode"
                text: PlacementI18n.i18n("Overlay style")
                modified: root._isModified(searchAnchor)
                onReset: root._reset(searchAnchor)

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, overlayDisplayModeRow)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, overlayDisplayModeRow)

                Style.ComboBox {
                    id: overlayDisplayModeCombo

                    objectName: "overlayDisplayModeCombo"
                    width: 220
                    model: osdSection._overlayOptions.map(o => o.text)
                    Accessible.name: PlacementI18n.i18n("Overlay style")
                    onModelChanged: {
                        if (!popup.visible && count > 0)
                            currentIndex = root._optionIndex(osdSection._overlayOptions, PlacementContext.settings ? PlacementContext.settings.overlayDisplayMode : 0);
                    }
                    onActivated: idx => {
                        if (idx >= 0 && idx < osdSection._overlayOptions.length)
                            PlacementContext.settings.overlayDisplayMode = osdSection._overlayOptions[idx].value;
                    }

                    Binding {
                        target: overlayDisplayModeCombo
                        property: "currentIndex"
                        value: root._optionIndex(osdSection._overlayOptions, PlacementContext.settings ? PlacementContext.settings.overlayDisplayMode : 0)
                        when: !overlayDisplayModeCombo.popup.visible
                        restoreMode: Binding.RestoreNone
                    }
                }
            }
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        contentWidth: width
        naturalContentHeight: pageColumn.implicitHeight + 2 * Metrics.pageMargin

        Column {
            id: pageColumn

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            spacing: Metrics.gapSection

            // ── On-Screen Display ────────────────────────────────────────
            OsdSection {
                controller: root.controller
            }

            // ── Host extensions after On-Screen Display ──────────────────
            Loader {
                id: afterOsdSlotLoader

                width: parent.width
                active: root.settingsApp !== null
                visible: item !== null && item.shownCount > 0
                height: visible ? item.implicitHeight : 0

                sourceComponent: ExtensionSlot {
                    width: afterOsdSlotLoader.width
                    settingsApp: root.settingsApp
                    pageId: "placement:general"
                    slot: "after:onScreenDisplay"
                }
            }

            // ── Layout Assignment ────────────────────────────────────────
            SettingSection {
                id: layoutAssignmentSection

                readonly property string searchAnchor: "layoutAssignment"

                objectName: "sectionLayoutAssignment"
                text: PlacementI18n.i18n("Layout assignment")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, layoutAssignmentSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, layoutAssignmentSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: suppressDefaultRow

                        readonly property string searchAnchor: "suppressDefaultLayoutAssignment"

                        objectName: "rowSuppressDefaultLayoutAssignment"
                        text: PlacementI18n.i18n("Skip default layout assignment")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, suppressDefaultRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, suppressDefaultRow)

                        Style.Switch {
                            id: suppressDefaultSwitch

                            objectName: "suppressDefaultLayoutAssignmentSwitch"
                            Accessible.name: PlacementI18n.i18n("Skip default layout assignment")
                            onToggled: PlacementContext.settings.suppressDefaultLayoutAssignment = checked

                            Binding {
                                target: suppressDefaultSwitch
                                property: "checked"
                                value: PlacementContext.settings ? Boolean(PlacementContext.settings.suppressDefaultLayoutAssignment) : false
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: sessionOnlySwitchesRow

                        readonly property string searchAnchor: "sessionOnlyLayoutSwitches"

                        objectName: "rowSessionOnlyLayoutSwitches"
                        text: PlacementI18n.i18n("Layout switches")
                        modified: root._isModified(searchAnchor)
                        onReset: root._reset(searchAnchor)

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, sessionOnlySwitchesRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, sessionOnlySwitchesRow)

                        Segmented {
                            id: sessionOnlySegmented

                            objectName: "sessionOnlyLayoutSwitchesSegmented"
                            label: PlacementI18n.i18n("Layout switches")
                            options: root._switchModeOptions
                            onPicked: value => {
                                PlacementContext.settings.sessionOnlyLayoutSwitches = Boolean(value);
                            }

                            Binding {
                                target: sessionOnlySegmented
                                property: "value"
                                value: PlacementContext.settings ? Boolean(PlacementContext.settings.sessionOnlyLayoutSwitches) : false
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Window Filtering ─────────────────────────────────────────
            SettingSection {
                id: windowFilteringSection

                readonly property string searchAnchor: "windowFiltering"

                objectName: "sectionWindowFiltering"
                text: PlacementI18n.i18n("Window filtering")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, windowFilteringSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, windowFilteringSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: minWidthRow

                        readonly property string searchAnchor: "minimumWindowWidth"

                        objectName: "rowMinimumWindowWidth"
                        text: PlacementI18n.i18n("Minimum window width")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            minWidthSpin.focus = false;
                            root._reset(searchAnchor);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, minWidthRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, minWidthRow)

                        Style.SpinBox {
                            id: minWidthSpin

                            objectName: "minimumWindowWidthSpin"
                            width: 148
                            from: root.general.minimumWindowWidthMin
                            to: root.general.minimumWindowWidthMax
                            stepSize: 10
                            validator: null
                            suffix: value > 0 ? PlacementI18n.i18nc("pixel unit", "px") : ""
                            textFromValue: (value, locale) => value <= 0 ? PlacementI18n.i18n("Off") : Number(value).toLocaleString(locale, "f", 0)
                            valueFromText: (text, locale) => root._parsePixelSpin(text, locale, minWidthSpin.value)
                            Accessible.name: PlacementI18n.i18n("Minimum window width")
                            onValueModified: PlacementContext.settings.minimumWindowWidth = value

                            Binding {
                                target: minWidthSpin
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.minimumWindowWidth : 0
                                when: !minWidthSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }

                    SettingRow {
                        id: minHeightRow

                        readonly property string searchAnchor: "minimumWindowHeight"

                        objectName: "rowMinimumWindowHeight"
                        text: PlacementI18n.i18n("Minimum window height")
                        modified: root._isModified(searchAnchor)
                        onReset: {
                            minHeightSpin.focus = false;
                            root._reset(searchAnchor);
                        }

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, minHeightRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, minHeightRow)

                        Style.SpinBox {
                            id: minHeightSpin

                            objectName: "minimumWindowHeightSpin"
                            width: 148
                            from: root.general.minimumWindowHeightMin
                            to: root.general.minimumWindowHeightMax
                            stepSize: 10
                            validator: null
                            suffix: value > 0 ? PlacementI18n.i18nc("pixel unit", "px") : ""
                            textFromValue: (value, locale) => value <= 0 ? PlacementI18n.i18n("Off") : Number(value).toLocaleString(locale, "f", 0)
                            valueFromText: (text, locale) => root._parsePixelSpin(text, locale, minHeightSpin.value)
                            Accessible.name: PlacementI18n.i18n("Minimum window height")
                            onValueModified: PlacementContext.settings.minimumWindowHeight = value

                            Binding {
                                target: minHeightSpin
                                property: "value"
                                value: PlacementContext.settings ? PlacementContext.settings.minimumWindowHeight : 0
                                when: !minHeightSpin.activeFocus
                                restoreMode: Binding.RestoreNone
                            }
                        }
                    }
                }
            }

            // ── Configuration ────────────────────────────────────────────
            SettingSection {
                id: configurationSection

                readonly property string searchAnchor: "configuration"

                objectName: "sectionConfiguration"
                text: PlacementI18n.i18n("Configuration")

                Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, configurationSection)
                Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, configurationSection)

                SettingGroup {
                    width: parent.width

                    SettingRow {
                        id: backupRow

                        readonly property string searchAnchor: "backup"

                        objectName: "rowBackup"
                        text: PlacementI18n.i18n("Backup")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, backupRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, backupRow)

                        Style.Button {
                            objectName: "exportSettingsButton"
                            text: PlacementI18n.i18n("Export settings")
                            Accessible.name: text
                            onClicked: exportConfigDialog.open()
                        }
                    }

                    SettingRow {
                        id: restoreRow

                        readonly property string searchAnchor: "restore"

                        objectName: "rowRestore"
                        text: PlacementI18n.i18n("Restore")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, restoreRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, restoreRow)

                        Style.Button {
                            objectName: "importSettingsButton"
                            text: PlacementI18n.i18n("Import settings")
                            Accessible.name: text
                            onClicked: importConfigDialog.open()
                        }
                    }

                    SettingRow {
                        id: resetDefaultsRow

                        readonly property string searchAnchor: "resetDefaults"

                        objectName: "rowResetDefaults"
                        text: PlacementI18n.i18n("Reset")

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, resetDefaultsRow)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, resetDefaultsRow)

                        Style.Button {
                            id: resetDefaultsButton

                            objectName: "resetDefaultsButton"
                            text: PlacementI18n.i18n("Reset to defaults")
                            Accessible.name: text
                            onClicked: defaultsConfirmPopup.open()
                        }
                    }
                }
            }
        }
    }

    // ── Restore defaults confirmation dialog ─────────────────────────────
    T.Popup {
        id: defaultsConfirmPopup

        objectName: "defaultsConfirmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: root._overlay ?? root
        anchors.centerIn: parent
        width: {
            const host = root._overlay ?? parent;
            return Math.min(defaultsConfirmCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : defaultsConfirmCard.implicitWidth);
        }
        height: {
            const host = root._overlay ?? parent;
            return Math.min(defaultsConfirmCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : defaultsConfirmCard.implicitHeight);
        }

        onOpened: defaultsConfirmCard.forceActiveFocus()
        onClosed: {
            if (root.visible && resetDefaultsButton.visible && resetDefaultsButton.enabled)
                resetDefaultsButton.forceActiveFocus(Qt.OtherFocusReason);
        }
        onVisibleChanged: PlacementWindow.holdHistoryInput(root, defaultsConfirmPopup, visible)
        Component.onDestruction: PlacementWindow.holdHistoryInput(root, defaultsConfirmPopup, false)

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: defaultsConfirmCard

            objectName: "defaultsConfirmCard"
            width: defaultsConfirmPopup.width
            title: PlacementI18n.i18n("Restore defaults?")
            text: PlacementI18n.i18n("This resets every setting on every page to its default value.")
            acceptText: PlacementI18n.i18n("Restore defaults")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!defaultsConfirmPopup.opened)
                    return;
                defaultsConfirmPopup.close();
                if (root.edits)
                    root.edits.resetAll();
            }
            onRejected: defaultsConfirmPopup.close()
        }
    }

    FileDialog {
        id: exportConfigDialog

        title: PlacementI18n.i18n("Export settings")
        nameFilters: [PlacementI18n.i18n("Settings files (*.json)"), PlacementI18n.i18n("All files (*)")]
        defaultSuffix: "json"
        fileMode: FileDialog.SaveFile
        onAccepted: {
            if (root.transfer && root.transfer.exportAll(FileUrl.toLocalFile(selectedFile)))
                PlacementWindow.showToast(root, PlacementI18n.i18n("Settings exported"));
        }
    }

    FileDialog {
        id: importConfigDialog

        title: PlacementI18n.i18n("Import settings")
        nameFilters: [PlacementI18n.i18n("Settings files (*.json *.conf *.ini *.rc)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: {
            if (root.transfer && root.transfer.importAll(FileUrl.toLocalFile(selectedFile)))
                PlacementWindow.showToast(root, PlacementI18n.i18n("Settings imported"));
        }
    }
}
