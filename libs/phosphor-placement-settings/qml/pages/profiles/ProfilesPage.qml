// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import QtQuick.Templates as T
import Phosphor.Design
import Phosphor.Settings
import Phosphor.Style as Style
import org.phosphor.placementsettings
import "../../js/ExportFileName.js" as ExportFileName

// Settings profiles: list of saved profiles on the left and the selected
// profile's differences from its parent (with row actions and Use) on the right.
Item {
    id: root

    required property QtObject controller
    property QtObject settingsApp: null

    readonly property QtObject bridge: root.controller ? root.controller.parts.profiles : null
    readonly property bool _needsSave: root.controller && root.controller.parts && root.controller.parts.dirty ? Boolean(root.controller.parts.dirty.needsSave) : false

    property var profilesList: bridge ? bridge.availableProfiles() : []
    property string selectedProfileId: ""
    property bool _reloadPending: false
    property string _errorMessage: ""

    // Dialog working state
    property string _saveParentId: ""
    property string _saveError: ""
    property string _dialogTargetId: ""
    property string _dialogParentId: ""
    property list<string> _dialogExcludeIds: []
    property string _renameError: ""
    property string _confirmProfileId: ""
    property string _confirmProfileName: ""

    readonly property var selectedProfile: {
        if (root.profilesList.length === 0)
            return null;
        for (let i = 0; i < root.profilesList.length; ++i) {
            if (root.profilesList[i].id === root.selectedProfileId)
                return root.profilesList[i];
        }
        return root.profilesList[0];
    }

    readonly property var parentOptions: {
        const rows = [
            {
                "id": "",
                "name": PlacementI18n.i18n("Defaults")
            }
        ];
        for (let i = 0; i < root.profilesList.length; ++i)
            rows.push(root.profilesList[i]);
        return rows;
    }

    readonly property var _filteredParentOptions: {
        const rows = [
            {
                "id": "",
                "name": PlacementI18n.i18n("Defaults")
            }
        ];
        for (let i = 0; i < root.profilesList.length; ++i) {
            if (root._dialogExcludeIds.indexOf(root.profilesList[i].id) < 0)
                rows.push(root.profilesList[i]);
        }
        return rows;
    }

    readonly property bool _anyPopupOpen: saveProfilePopup.opened || renameProfilePopup.opened || parentProfilePopup.opened || activateConfirmPopup.opened || deleteConfirmPopup.opened

    on_AnyPopupOpenChanged: PlacementWindow.holdHistoryInput(root, root, root._anyPopupOpen)
    Component.onDestruction: PlacementWindow.holdHistoryInput(root, root, false)

    function revealAnchor(anchor: string): void {
        if (root._reloadPending)
            root._reload();
        if (anchor.startsWith("profile:")) {
            const targetId = anchor.slice("profile:".length);
            for (let i = 0; i < root.profilesList.length; ++i) {
                if (root.profilesList[i].id === targetId) {
                    root.selectedProfileId = targetId;
                    break;
                }
            }
        }
        scroller.revealAnchor(anchor);
    }

    function _syncSelection(): void {
        if (root.profilesList.length === 0) {
            root.selectedProfileId = "";
            return;
        }
        for (let i = 0; i < root.profilesList.length; ++i) {
            if (root.profilesList[i].id === root.selectedProfileId)
                return;
        }
        for (let i = 0; i < root.profilesList.length; ++i) {
            if (root.profilesList[i].active) {
                root.selectedProfileId = root.profilesList[i].id;
                return;
            }
        }
        root.selectedProfileId = root.profilesList[0].id;
    }

    function _reload(): void {
        root._reloadPending = false;
        scroller.holdContentHeight();
        root.profilesList = root.bridge ? root.bridge.availableProfiles() : [];
        root._syncSelection();
        profileDiffPanel._diffRev = profileDiffPanel._diffRev + 1;
    }

    function _reloadWhenShown(): void {
        if (root.visible)
            root._reload();
        else
            root._reloadPending = true;
    }

    function _settingsEdited(): void {
        if (root.visible)
            settingsEditRefresh.restart();
        else
            root._reloadPending = true;
    }

    function _indexForOption(options, optionId: string): int {
        for (let i = 0; i < options.length; ++i) {
            if (options[i].id === optionId)
                return i;
        }
        return 0;
    }

    function _activate(profile): void {
        if (!profile || !root.bridge)
            return;
        root._errorMessage = "";
        if (root._needsSave) {
            root._confirmProfileId = profile.id;
            root._confirmProfileName = profile.name;
            activateConfirmPopup.open();
            return;
        }
        if (!root.bridge.activateProfile(profile.id))
            root._errorMessage = PlacementI18n.i18n("Could not activate profile \"%1\".", profile.name);
    }

    function _update(profile): void {
        if (!profile || !root.bridge)
            return;
        root._errorMessage = "";
        if (!root.bridge.updateProfileFromCurrent(profile.id))
            root._errorMessage = PlacementI18n.i18n("Could not update profile \"%1\".", profile.name);
    }

    function _duplicate(profile): void {
        if (!profile || !root.bridge)
            return;
        root._errorMessage = "";
        const copyId = root.bridge.duplicateProfile(profile.id);
        if (copyId.length > 0)
            root.selectedProfileId = copyId;
        else
            root._errorMessage = PlacementI18n.i18n("Could not duplicate profile \"%1\".", profile.name);
    }

    function _openRename(profile): void {
        if (!profile)
            return;
        root._dialogTargetId = profile.id;
        renameNameField.text = profile.name;
        renameDescField.text = profile.description || "";
        root._renameError = "";
        renameProfilePopup.open();
    }

    function _openSetParent(profile): void {
        if (!profile || !root.bridge)
            return;
        root._dialogTargetId = profile.id;
        root._dialogExcludeIds = root.bridge.selfAndDescendantIds(profile.id);
        root._dialogParentId = profile.parentId || "";
        parentProfilePopup.open();
    }

    function _openExport(profile): void {
        if (!profile)
            return;
        exportDialog.profileId = profile.id;
        exportDialog.selectedFile = exportDialog.currentFolder + "/" + ExportFileName.forDisplayName(profile.name, "json", PlacementI18n.i18nc("@item file name for an exported profile whose name has no usable characters", "profile"));
        exportDialog.open();
    }

    function _openDelete(profile): void {
        if (!profile)
            return;
        root._confirmProfileId = profile.id;
        root._confirmProfileName = profile.name;
        deleteConfirmPopup.open();
    }

    function _importProfile(pathOrUrl: string): void {
        if (!root.bridge)
            return;
        root._errorMessage = "";
        const id = root.bridge.importProfile(pathOrUrl);
        if (id.length > 0) {
            root.selectedProfileId = id;
            root._reload();
        } else {
            root._errorMessage = PlacementI18n.i18n("Could not import the profile file.");
        }
    }

    Component.onCompleted: root._syncSelection()

    onVisibleChanged: {
        if (root.visible && root._reloadPending)
            root._reload();
    }

    Connections {
        target: root.bridge

        function onProfilesChanged() {
            root._reloadWhenShown();
        }
    }

    Timer {
        id: settingsEditRefresh

        interval: 250
        onTriggered: root._reloadWhenShown()
    }

    Connections {
        target: PlacementContext.settings

        function onSettingsChanged() {
            root._settingsEdited();
        }

        function onEditorSettingsChanged() {
            root._settingsEdited();
        }
    }

    // Detail panel showing the selected profile's config and rule differences
    // relative to its parent, plus per-change revert and row actions.
    component ProfileDiffPanel: Column {
        id: diffPanel

        required property QtObject controller
        required property QtObject bridge
        required property var profile

        property int _diffRev: 0

        readonly property var configRows: {
            void diffPanel._diffRev;
            return (diffPanel.bridge && diffPanel.profile) ? diffPanel.bridge.configChanges(diffPanel.profile.id) : [];
        }
        readonly property var ruleRows: {
            void diffPanel._diffRev;
            return (diffPanel.bridge && diffPanel.profile) ? diffPanel.bridge.ruleChanges(diffPanel.profile.id) : [];
        }
        readonly property int totalChanges: configRows.length + ruleRows.length

        function _joinSegments(segments): string {
            if (!segments || segments.length === 0)
                return "";
            const parts = [];
            for (let i = 0; i < segments.length; ++i)
                parts.push(String(segments[i]));
            return parts.join(" / ");
        }

        function _resolveById(list, value, idField: string, labelField: string, fallback): string {
            const raw = fallback !== undefined ? String(fallback) : String(value);
            if (!list)
                return raw;
            for (let i = 0; i < list.length; ++i) {
                if (list[i][idField] === value) {
                    const label = list[i][labelField];
                    return label !== undefined && label.length > 0 ? label : raw;
                }
            }
            return raw;
        }

        function _resolveDesktop(value): string {
            const index = Number(value);
            const names = diffPanel.controller && diffPanel.controller.parts && diffPanel.controller.parts.catalog ? diffPanel.controller.parts.catalog.virtualDesktopNames : null;
            if (!names || !isFinite(index) || index < 1 || index > names.length)
                return String(value);
            return PlacementI18n.i18nc("@item a virtual desktop, by number and name", "%1: %2", index, names[index - 1]);
        }

        function _resolvePack(source, value): string {
            if (!source || typeof source.availableShaderEffects !== "function")
                return String(value);
            return diffPanel._resolveById(source.availableShaderEffects(), value, "id", "name");
        }

        function _formatTrigger(modifier: int, mouseButton: int): string {
            const parts = [];
            if ((modifier & (1 << 25)) !== 0)
                parts.push(PlacementI18n.i18n("Shift"));
            if ((modifier & (1 << 26)) !== 0)
                parts.push(PlacementI18n.i18n("Ctrl"));
            if ((modifier & (1 << 27)) !== 0)
                parts.push(PlacementI18n.i18n("Alt"));
            if ((modifier & (1 << 28)) !== 0)
                parts.push(PlacementI18n.i18n("Meta"));
            const buttonLabels = [[2, PlacementI18n.i18n("Right")], [4, PlacementI18n.i18n("Middle")], [8, PlacementI18n.i18n("Back")], [16, PlacementI18n.i18n("Forward")], [32, PlacementI18n.i18n("Extra 3")], [64, PlacementI18n.i18n("Extra 4")], [128, PlacementI18n.i18n("Extra 5")]];
            for (let i = 0; i < buttonLabels.length; ++i) {
                if ((mouseButton & buttonLabels[i][0]) !== 0)
                    parts.push(buttonLabels[i][1]);
            }
            return parts.length > 0 ? parts.join(" + ") : PlacementI18n.i18nc("a trigger with no modifier or button set", "None");
        }

        function _summarizeStructured(value): string {
            if (value.modifier !== undefined || value.mouseButton !== undefined)
                return diffPanel._formatTrigger(value.modifier || 0, value.mouseButton || 0);
            const keys = Object.keys(value);
            if (keys.length === 0)
                return PlacementI18n.i18nc("a structured setting holding nothing", "None");
            return keys.length === 1 ? PlacementI18n.i18n("1 entry") : PlacementI18n.i18n("%1 entries", keys.length);
        }

        function formatValue(value, kind: string, resolved): string {
            if (resolved !== undefined && String(resolved).length > 0)
                return String(resolved);
            if (value === undefined || value === null)
                return PlacementI18n.i18nc("a setting with no value", "Unset");
            if (typeof value === "boolean")
                return value ? PlacementI18n.i18nc("a boolean setting that is on", "On") : PlacementI18n.i18nc("a boolean setting that is off", "Off");
            if (typeof value === "string") {
                const idKinds = ["layoutId", "tilingAlgorithm", "screenId", "shaderPack", "decorationPack", "overlayShader"];
                if (value.length === 0 && idKinds.indexOf(kind) >= 0)
                    return PlacementI18n.i18nc("a setting with no value", "Unset");
                if (value === "none" && (kind === "layoutId" || kind === "tilingAlgorithm"))
                    return PlacementI18n.i18nc("the explicit no-layout choice", "None");
                const parts = diffPanel.controller ? diffPanel.controller.parts : null;
                const layouts = parts && parts.catalog ? parts.catalog.layouts : null;
                if (kind === "layoutId")
                    return diffPanel._resolveById(layouts, value, "id", "displayName");
                if (kind === "tilingAlgorithm")
                    return diffPanel._resolveById(layouts, "autotile:" + value, "id", "displayName", value);
                if (kind === "screenId")
                    return diffPanel._resolveById(parts && parts.scope ? parts.scope.screens : null, value, "name", "displayLabel");
                if (kind === "shaderPack")
                    return diffPanel._resolvePack(parts ? parts.animations : null, value);
                if (kind === "decorationPack")
                    return diffPanel._resolvePack(parts ? parts.decorations : null, value);
                if (kind === "overlayShader")
                    return diffPanel._resolvePack(parts ? parts.overlays : null, value);
                return value.length > 0 ? value : PlacementI18n.i18nc("an empty text setting", "Empty");
            }
            if (kind === "virtualDesktop")
                return diffPanel._resolveDesktop(value);
            if (typeof value === "object")
                return diffPanel._summarizeStructured(value);
            if (typeof value === "number" && !Number.isInteger(value))
                return String(parseFloat(value.toFixed(4)));
            return String(value);
        }

        function _ruleChangeLabel(change: string): string {
            if (change === "added")
                return PlacementI18n.i18nc("a rule this profile adds", "Added");
            if (change === "removed")
                return PlacementI18n.i18nc("a rule this profile drops", "Removed");
            return PlacementI18n.i18nc("a rule this profile alters", "Changed");
        }

        function _ruleChangeTone(change: string): string {
            if (change === "added")
                return "success";
            if (change === "removed")
                return "danger";
            return "warning";
        }

        spacing: Metrics.space12

        Text {
            width: parent.width
            visible: diffPanel.profile !== null && String(diffPanel.profile.description || "").length > 0
            text: diffPanel.profile ? String(diffPanel.profile.description || "") : ""
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: Theme.muted
            font.family: Metrics.fontUi
            font.pixelSize: Metrics.textBody
            font.weight: Metrics.weightBody
        }

        SettingSection {
            width: parent.width
            text: !diffPanel.profile ? "" : (diffPanel.profile.isRoot ? PlacementI18n.i18n("Changes from defaults") : PlacementI18n.i18n("Changes from \"%1\"", diffPanel.profile.parentName))

            trailing: Text {
                objectName: "profileChangesCount"
                text: String(diffPanel.totalChanges)
                textFormat: Text.PlainText
                color: Theme.muted
                font.family: Metrics.fontMono
                font.pixelSize: Metrics.textLabel
                font.weight: Metrics.weightBody
            }

            SettingGroup {
                width: parent.width
                visible: diffPanel.totalChanges === 0

                Item {
                    width: parent.width
                    height: Metrics.rowHeight

                    Text {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: !diffPanel.profile ? "" : (diffPanel.profile.isRoot ? PlacementI18n.i18n("No settings differ from defaults.") : PlacementI18n.i18n("No settings differ from \"%1\".", diffPanel.profile.parentName))
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Theme.muted
                        font.family: Metrics.fontUi
                        font.pixelSize: Metrics.textBody
                        font.weight: Metrics.weightBody
                    }
                }
            }

            SettingGroup {
                width: parent.width
                visible: diffPanel.totalChanges > 0

                Repeater {
                    model: diffPanel.configRows

                    SettingRow {
                        id: changeRow

                        required property var modelData
                        readonly property string beforeLabel: diffPanel.formatValue(modelData.before, String(modelData.kind || ""), modelData.beforeText)
                        readonly property string afterLabel: diffPanel.formatValue(modelData.after, String(modelData.kind || ""), modelData.afterText)

                        objectName: "profileConfigChangeRow"
                        text: diffPanel._joinSegments(modelData.segments)

                        Row {
                            spacing: Metrics.space8

                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.min(implicitWidth, 120)
                                elide: Text.ElideRight
                                text: changeRow.beforeLabel
                                textFormat: Text.PlainText
                                color: Theme.muted
                                font.family: Metrics.fontMono
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                            }

                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                name: "send"
                                size: 12
                                color: Theme.muted
                            }

                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: Math.min(implicitWidth, 120)
                                elide: Text.ElideRight
                                text: changeRow.afterLabel
                                textFormat: Text.PlainText
                                color: Theme.text
                                font.family: Metrics.fontMono
                                font.pixelSize: Metrics.textLabel
                                font.weight: Metrics.weightBody
                            }

                            TipIconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                iconName: "undo"
                                text: PlacementI18n.i18n("Revert change")
                                onClicked: {
                                    if (diffPanel.bridge && diffPanel.profile)
                                        diffPanel.bridge.revertConfigChange(diffPanel.profile.id, changeRow.modelData);
                                }
                            }
                        }
                    }
                }

                Repeater {
                    model: diffPanel.ruleRows

                    SettingRow {
                        id: ruleRow

                        required property var modelData

                        text: PlacementI18n.i18nc("@item rule diff row label", "Rules / %1", String(modelData.name || ""))

                        Row {
                            spacing: Metrics.space8

                            Chip {
                                anchors.verticalCenter: parent.verticalCenter
                                text: diffPanel._ruleChangeLabel(String(ruleRow.modelData.change || ""))
                                tone: diffPanel._ruleChangeTone(String(ruleRow.modelData.change || ""))
                            }

                            TipIconButton {
                                anchors.verticalCenter: parent.verticalCenter
                                iconName: "undo"
                                text: PlacementI18n.i18n("Revert rule change")
                                onClicked: {
                                    if (diffPanel.bridge && diffPanel.profile)
                                        diffPanel.bridge.revertRuleChange(diffPanel.profile.id, String(ruleRow.modelData.id || ""));
                                }
                            }
                        }
                    }
                }
            }
        }

        // Action strip matching the design spec: icon tools on the left, Use on the right.
        Item {
            width: parent.width
            height: Metrics.controlHeight

            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: Metrics.space4

                TipIconButton {
                    objectName: "profileUpdateButton"
                    iconName: "sync"
                    text: PlacementI18n.i18n("Update from current settings")
                    enabled: diffPanel.profile !== null && Boolean(diffPanel.profile.active) && Boolean(diffPanel.profile.modified)
                    onClicked: root._update(diffPanel.profile)
                }

                TipIconButton {
                    objectName: "profileRenameButton"
                    iconName: "edit"
                    text: PlacementI18n.i18n("Rename")
                    enabled: diffPanel.profile !== null
                    onClicked: root._openRename(diffPanel.profile)
                }

                TipIconButton {
                    objectName: "profileDuplicateButton"
                    iconName: "copy"
                    text: PlacementI18n.i18n("Duplicate")
                    enabled: diffPanel.profile !== null
                    onClicked: root._duplicate(diffPanel.profile)
                }

                TipIconButton {
                    objectName: "profileParentButton"
                    iconName: "layers"
                    text: PlacementI18n.i18n("Change parent")
                    enabled: diffPanel.profile !== null
                    onClicked: root._openSetParent(diffPanel.profile)
                }

                TipIconButton {
                    objectName: "profileExportButton"
                    iconName: "send"
                    text: PlacementI18n.i18n("Export")
                    enabled: diffPanel.profile !== null
                    onClicked: root._openExport(diffPanel.profile)
                }

                TipIconButton {
                    objectName: "profileDeleteButton"
                    iconName: "trash"
                    text: PlacementI18n.i18n("Delete")
                    enabled: diffPanel.profile !== null
                    onClicked: root._openDelete(diffPanel.profile)
                }
            }

            Style.Button {
                objectName: "profileUseButton"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                text: diffPanel.profile !== null && diffPanel.profile.active && diffPanel.profile.modified ? PlacementI18n.i18n("Re-apply") : PlacementI18n.i18n("Use")
                highlighted: true
                enabled: diffPanel.profile !== null && (!diffPanel.profile.active || diffPanel.profile.modified)
                onClicked: root._activate(diffPanel.profile)
            }
        }
    }

    SettingsFlickable {
        id: scroller

        anchors.fill: parent
        maxContentWidth: 920
        contentWidth: width
        naturalContentHeight: pageRoot.implicitHeight + 2 * Metrics.pageMargin

        Item {
            id: pageRoot

            readonly property bool stacked: width < 560

            x: scroller.centeredContentX
            y: Metrics.space8
            width: scroller.centeredContentWidth
            implicitHeight: stacked ? (leftColumn.implicitHeight + Metrics.space20 + rightColumn.implicitHeight) : Math.max(leftColumn.implicitHeight, rightColumn.implicitHeight)

            // ── Left rail: saved profiles list + Save / Import actions ───
            Column {
                id: leftColumn

                width: pageRoot.stacked ? parent.width : 232
                spacing: Metrics.space12

                Rectangle {
                    id: profilesListCard

                    readonly property string searchAnchor: "profilesList"

                    objectName: "profilesListCard"
                    width: parent.width
                    height: listColumn.implicitHeight + 2 * Metrics.space6
                    radius: Metrics.radiusCard
                    color: Theme.card

                    Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, profilesListCard)
                    Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, profilesListCard)

                    Column {
                        id: listColumn

                        x: Metrics.space6
                        y: Metrics.space6
                        width: parent.width - 2 * Metrics.space6

                        Item {
                            width: parent.width
                            height: Metrics.listRowHeight
                            visible: root.profilesList.length === 0

                            Text {
                                anchors.left: parent.left
                                anchors.leftMargin: Metrics.space10
                                anchors.right: parent.right
                                anchors.rightMargin: Metrics.space10
                                anchors.verticalCenter: parent.verticalCenter
                                text: PlacementI18n.i18n("No profiles saved.")
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                color: Theme.muted
                                font.family: Metrics.fontUi
                                font.pixelSize: Metrics.textBody
                                font.weight: Metrics.weightBody
                            }
                        }

                        Repeater {
                            model: root.profilesList

                            ListRow {
                                id: profileItem

                                required property var modelData
                                property string _anchorId: ""
                                readonly property real _indent: Math.min(Number(modelData.depth || 0), 3) * Metrics.space12

                                objectName: "profileRow_" + modelData.id
                                x: _indent
                                width: Math.max(0, listColumn.width - _indent)
                                icon: "user"
                                text: String(modelData.name || "")
                                value: modelData.active ? (modelData.modified ? PlacementI18n.i18n("Modified") : PlacementI18n.i18n("Active")) : ""
                                description: modelData.isRoot ? PlacementI18n.i18n("Based on defaults") : PlacementI18n.i18n("Inherits from %1", modelData.parentName)
                                selected: root.selectedProfile !== null && root.selectedProfile.id === modelData.id
                                onClicked: root.selectedProfileId = modelData.id

                                Component.onCompleted: {
                                    if (modelData && modelData.id) {
                                        profileItem._anchorId = "profile:" + modelData.id;
                                        scroller.registerSearchAnchor(profileItem._anchorId, profileItem);
                                    }
                                }
                                Component.onDestruction: {
                                    if (profileItem._anchorId.length > 0)
                                        scroller.unregisterSearchAnchor(profileItem._anchorId, profileItem);
                                }
                            }
                        }
                    }
                }

                Column {
                    width: parent.width
                    spacing: Metrics.space8

                    Style.Button {
                        id: saveCurrentButton

                        readonly property string searchAnchor: "saveCurrent"

                        objectName: "saveCurrentButton"
                        text: PlacementI18n.i18n("Save current settings")
                        onClicked: saveProfilePopup.open()

                        Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, saveCurrentButton)
                        Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, saveCurrentButton)
                    }

                    Row {
                        spacing: Metrics.space4

                        Style.Button {
                            id: importProfileButton

                            readonly property string searchAnchor: "importProfile"

                            objectName: "importProfileButton"
                            flat: true
                            text: PlacementI18n.i18n("Import profile")
                            onClicked: importDialog.open()

                            Component.onCompleted: scroller.registerSearchAnchor(searchAnchor, importProfileButton)
                            Component.onDestruction: scroller.unregisterSearchAnchor(searchAnchor, importProfileButton)
                        }

                        TipIconButton {
                            objectName: "openProfilesFolderButton"
                            anchors.verticalCenter: parent.verticalCenter
                            iconName: "folder"
                            text: PlacementI18n.i18n("Open profiles folder")
                            onClicked: {
                                if (root.bridge)
                                    root.bridge.openProfilesDirectory();
                            }
                        }
                    }
                }
            }

            // ── Right detail pane: error banner + diff + action strip ────
            Column {
                id: rightColumn

                x: pageRoot.stacked ? 0 : leftColumn.width + Metrics.space20
                y: pageRoot.stacked ? leftColumn.implicitHeight + Metrics.space20 : 0
                width: pageRoot.stacked ? parent.width : Math.max(0, parent.width - leftColumn.width - Metrics.space20)
                spacing: Metrics.space12

                InlineMessage {
                    objectName: "profilesErrorBanner"
                    width: parent.width
                    visible: root._errorMessage !== ""
                    kind: "error"
                    text: root._errorMessage
                    dismissable: true
                    onDismissed: root._errorMessage = ""
                }

                EmptyState {
                    objectName: "profilesEmptyState"
                    width: parent.width
                    height: 220
                    visible: root.profilesList.length === 0
                    iconName: "user"
                    text: PlacementI18n.i18n("No profiles saved")

                    Style.Button {
                        text: PlacementI18n.i18n("Save current settings")
                        highlighted: true
                        onClicked: saveProfilePopup.open()
                    }
                }

                ProfileDiffPanel {
                    id: profileDiffPanel

                    objectName: "profileDiffPanel"
                    width: parent.width
                    visible: root.selectedProfile !== null
                    controller: root.controller
                    bridge: root.bridge
                    profile: root.selectedProfile
                }
            }
        }
    }

    // ── Save current settings modal dialog ───────────────────────────────
    T.Popup {
        id: saveProfilePopup

        objectName: "saveProfilePopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: T.Overlay.overlay
        anchors.centerIn: T.Overlay.overlay
        width: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(saveProfileCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : saveProfileCard.implicitWidth);
        }
        height: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(saveProfileCard.implicitHeight, host && host.height > 0 ? Math.max(200, host.height - 2 * Metrics.pageMargin) : saveProfileCard.implicitHeight);
        }

        onOpened: {
            saveNameField.clear();
            saveDescField.clear();
            root._saveParentId = "";
            root._saveError = "";
            saveNameField.forceActiveFocus();
        }
        onClosed: root._saveError = ""

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: saveProfileCard

            objectName: "saveProfileCard"
            width: saveProfilePopup.width
            title: PlacementI18n.i18n("Save current settings")
            text: PlacementI18n.i18n("Choose a name for the new profile. Select a parent to store only differences.")
            acceptText: PlacementI18n.i18n("Save")
            acceptEnabled: saveNameField.text.trim().length > 0
            rejectText: PlacementI18n.i18n("Cancel")
            onAccepted: {
                if (!saveProfilePopup.opened || !root.bridge)
                    return;
                const trimmed = saveNameField.text.trim();
                if (trimmed.length === 0)
                    return;
                const created = root.bridge.createProfile(trimmed, saveDescField.text.trim(), root._saveParentId);
                if (created.length > 0) {
                    root._saveError = "";
                    root.selectedProfileId = created;
                    saveProfilePopup.close();
                } else {
                    root._saveError = PlacementI18n.i18n("Could not save the profile.");
                }
            }
            onRejected: saveProfilePopup.close()

            Style.TextField {
                id: saveNameField

                objectName: "saveProfileNameField"
                width: parent.width
                placeholderText: PlacementI18n.i18n("Profile name")
                Accessible.name: PlacementI18n.i18n("Profile name")
                errorText: root._saveError
                onTextEdited: root._saveError = ""
            }

            Style.TextField {
                id: saveDescField

                objectName: "saveProfileDescField"
                width: parent.width
                placeholderText: PlacementI18n.i18n("Description (optional)")
                Accessible.name: PlacementI18n.i18n("Profile description")
            }

            Column {
                width: parent.width
                spacing: Metrics.space6

                Text {
                    text: PlacementI18n.i18n("Inherit from")
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }

                Style.ComboBox {
                    id: saveParentCombo

                    objectName: "saveProfileParentCombo"
                    width: parent.width
                    model: root.parentOptions.map(o => o.name)
                    Accessible.name: PlacementI18n.i18n("Parent profile")
                    onModelChanged: {
                        if (!popup.visible && count > 0)
                            currentIndex = root._indexForOption(root.parentOptions, root._saveParentId);
                    }
                    onActivated: idx => {
                        if (idx >= 0 && idx < root.parentOptions.length)
                            root._saveParentId = root.parentOptions[idx].id;
                    }

                    Binding {
                        target: saveParentCombo
                        property: "currentIndex"
                        value: root._indexForOption(root.parentOptions, root._saveParentId)
                        when: !saveParentCombo.popup.visible
                        restoreMode: Binding.RestoreNone
                    }
                }
            }
        }
    }

    // ── Rename profile modal dialog ──────────────────────────────────────
    T.Popup {
        id: renameProfilePopup

        objectName: "renameProfilePopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: T.Overlay.overlay
        anchors.centerIn: T.Overlay.overlay
        width: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(renameProfileCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : renameProfileCard.implicitWidth);
        }
        height: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(renameProfileCard.implicitHeight, host && host.height > 0 ? Math.max(200, host.height - 2 * Metrics.pageMargin) : renameProfileCard.implicitHeight);
        }

        onOpened: {
            renameNameField.forceActiveFocus();
            renameNameField.selectAll();
        }
        onClosed: {
            root._dialogTargetId = "";
            root._renameError = "";
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: renameProfileCard

            objectName: "renameProfileCard"
            width: renameProfilePopup.width
            title: PlacementI18n.i18n("Rename profile")
            text: PlacementI18n.i18n("Enter a new name and optional description.")
            acceptText: PlacementI18n.i18n("Rename")
            acceptEnabled: renameNameField.text.trim().length > 0
            rejectText: PlacementI18n.i18n("Cancel")
            onAccepted: {
                if (!renameProfilePopup.opened || !root.bridge || root._dialogTargetId === "")
                    return;
                const trimmed = renameNameField.text.trim();
                if (trimmed.length === 0)
                    return;
                if (root.bridge.renameProfile(root._dialogTargetId, trimmed, renameDescField.text.trim())) {
                    root._renameError = "";
                    renameProfilePopup.close();
                } else {
                    root._renameError = PlacementI18n.i18n("Could not rename the profile.");
                }
            }
            onRejected: renameProfilePopup.close()

            Style.TextField {
                id: renameNameField

                objectName: "renameProfileNameField"
                width: parent.width
                placeholderText: PlacementI18n.i18n("Profile name")
                Accessible.name: PlacementI18n.i18n("Profile name")
                errorText: root._renameError
                onTextEdited: root._renameError = ""
            }

            Style.TextField {
                id: renameDescField

                objectName: "renameProfileDescField"
                width: parent.width
                placeholderText: PlacementI18n.i18n("Description (optional)")
                Accessible.name: PlacementI18n.i18n("Profile description")
            }
        }
    }

    // ── Change parent modal dialog ───────────────────────────────────────
    T.Popup {
        id: parentProfilePopup

        objectName: "parentProfilePopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: T.Overlay.overlay
        anchors.centerIn: T.Overlay.overlay
        width: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(parentProfileCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : parentProfileCard.implicitWidth);
        }
        height: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(parentProfileCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : parentProfileCard.implicitHeight);
        }

        onOpened: setParentCombo.forceActiveFocus()
        onClosed: {
            root._dialogTargetId = "";
            root._dialogExcludeIds = [];
            root._dialogParentId = "";
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: parentProfileCard

            objectName: "parentProfileCard"
            width: parentProfilePopup.width
            title: PlacementI18n.i18n("Change parent")
            text: PlacementI18n.i18n("Only settings that differ from the parent are stored in this profile.")
            acceptText: PlacementI18n.i18n("Save")
            rejectText: PlacementI18n.i18n("Cancel")
            onAccepted: {
                if (!parentProfilePopup.opened || !root.bridge || root._dialogTargetId === "")
                    return;
                if (root.bridge.setParent(root._dialogTargetId, root._dialogParentId)) {
                    parentProfilePopup.close();
                } else {
                    root._errorMessage = PlacementI18n.i18n("Could not change the parent profile.");
                    parentProfilePopup.close();
                }
            }
            onRejected: parentProfilePopup.close()

            Style.ComboBox {
                id: setParentCombo

                objectName: "setParentCombo"
                width: parent.width
                model: root._filteredParentOptions.map(o => o.name)
                Accessible.name: PlacementI18n.i18n("Parent profile")
                onModelChanged: {
                    if (!popup.visible && count > 0)
                        currentIndex = root._indexForOption(root._filteredParentOptions, root._dialogParentId);
                }
                onActivated: idx => {
                    if (idx >= 0 && idx < root._filteredParentOptions.length)
                        root._dialogParentId = root._filteredParentOptions[idx].id;
                }

                Binding {
                    target: setParentCombo
                    property: "currentIndex"
                    value: root._indexForOption(root._filteredParentOptions, root._dialogParentId)
                    when: !setParentCombo.popup.visible
                    restoreMode: Binding.RestoreNone
                }
            }
        }
    }

    // ── Activate confirmation modal dialog (when unsaved changes exist) ──
    T.Popup {
        id: activateConfirmPopup

        objectName: "activateConfirmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: T.Overlay.overlay
        anchors.centerIn: T.Overlay.overlay
        width: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(activateConfirmCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : activateConfirmCard.implicitWidth);
        }
        height: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(activateConfirmCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : activateConfirmCard.implicitHeight);
        }

        onOpened: activateConfirmCard.forceActiveFocus()
        onClosed: {
            root._confirmProfileId = "";
            root._confirmProfileName = "";
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: activateConfirmCard

            objectName: "activateConfirmCard"
            width: activateConfirmPopup.width
            title: PlacementI18n.i18n("Use this profile?")
            text: PlacementI18n.i18n("You have unsaved changes. Switching to \"%1\" replaces them.", root._confirmProfileName)
            acceptText: PlacementI18n.i18n("Use profile")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!activateConfirmPopup.opened || !root.bridge || root._confirmProfileId === "")
                    return;
                const profileId = root._confirmProfileId;
                const profileName = root._confirmProfileName;
                root._errorMessage = "";
                const ok = root.bridge.activateProfile(profileId);
                activateConfirmPopup.close();
                if (!ok)
                    root._errorMessage = PlacementI18n.i18n("Could not activate profile \"%1\".", profileName);
            }
            onRejected: activateConfirmPopup.close()
        }
    }

    // ── Delete confirmation modal dialog ─────────────────────────────────
    T.Popup {
        id: deleteConfirmPopup

        objectName: "deleteConfirmPopup"
        modal: true
        dim: true
        focus: true
        padding: 0
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside
        parent: T.Overlay.overlay
        anchors.centerIn: T.Overlay.overlay
        width: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(deleteConfirmCard.implicitWidth, host && host.width > 0 ? Math.max(280, host.width - 2 * Metrics.pageMargin) : deleteConfirmCard.implicitWidth);
        }
        height: {
            const host = T.Overlay.overlay ?? parent;
            return Math.min(deleteConfirmCard.implicitHeight, host && host.height > 0 ? Math.max(180, host.height - 2 * Metrics.pageMargin) : deleteConfirmCard.implicitHeight);
        }

        onOpened: deleteConfirmCard.forceActiveFocus()
        onClosed: {
            root._confirmProfileId = "";
            root._confirmProfileName = "";
        }

        background: Item {}

        T.Overlay.modal: Rectangle {
            color: Theme.shade
        }

        contentItem: DialogCard {
            id: deleteConfirmCard

            objectName: "deleteConfirmCard"
            width: deleteConfirmPopup.width
            title: PlacementI18n.i18n("Delete profile?")
            text: PlacementI18n.i18n("This deletes \"%1\". Child profiles move to its parent and keep their settings.", root._confirmProfileName)
            acceptText: PlacementI18n.i18n("Delete")
            rejectText: PlacementI18n.i18n("Cancel")
            defaultAnswer: "reject"
            onAccepted: {
                if (!deleteConfirmPopup.opened || !root.bridge || root._confirmProfileId === "")
                    return;
                const profileId = root._confirmProfileId;
                const profileName = root._confirmProfileName;
                root._errorMessage = "";
                const removed = root.bridge.removeProfile(profileId);
                deleteConfirmPopup.close();
                if (!removed)
                    root._errorMessage = PlacementI18n.i18n("Could not delete profile \"%1\".", profileName);
            }
            onRejected: deleteConfirmPopup.close()
        }
    }

    // ── Export / Import file dialogs ─────────────────────────────────────
    FileDialog {
        id: exportDialog

        property string profileId: ""

        title: PlacementI18n.i18n("Export profile")
        nameFilters: [PlacementI18n.i18n("Profile files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.SaveFile
        defaultSuffix: "json"
        onAccepted: {
            if (!root.bridge || exportDialog.profileId === "")
                return;
            root._errorMessage = "";
            if (!root.bridge.exportProfile(exportDialog.profileId, FileUrl.toLocalFile(selectedFile)))
                root._errorMessage = PlacementI18n.i18n("Could not export the profile.");
        }
    }

    FileDialog {
        id: importDialog

        title: PlacementI18n.i18n("Import profile")
        nameFilters: [PlacementI18n.i18n("Profile files (*.json)"), PlacementI18n.i18n("All files (*)")]
        fileMode: FileDialog.OpenFile
        onAccepted: root._importProfile(FileUrl.toLocalFile(selectedFile))
    }
}
