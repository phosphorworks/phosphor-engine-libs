// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.phosphor.placementsettings

/**
 * @brief Small form dialog for renaming and reparenting a profile.
 *
 * Reused across two flows via `mode`:
 *   "rename"  — name + description (no parent picker) → accepted(name, desc, "")
 *   "parent"  — parent picker only → accepted("", "", parentId)
 *
 * Creating is NOT here: the Profiles page takes a new profile through an inline
 * form on its "Save current settings" card, the way the sets pages do.
 *
 * The host wires `profiles` (the availableProfiles() rows) so the parent combo
 * can list the inheritance candidates, and `excludeIds` to drop the ones the
 * store would refuse: the profile being edited and every profile inheriting
 * from it (ProfileStore::selfAndDescendantIds). The host sets it on every open.
 */
Kirigami.Dialog {
    id: root

    property string mode: "rename"
    property var profiles: []
    property list<string> excludeIds: []
    property alias nameText: nameField.text
    property alias descriptionText: descField.text
    property string parentId: ""

    signal profileAccepted(string name, string description, string parentId)

    readonly property bool _showName: mode === "rename"
    readonly property bool _showParent: mode === "parent"

    // "Defaults" (empty id) first, then every profile except the excluded ones.
    readonly property var _parentModel: {
        const rows = [
            {
                "id": "",
                "name": PlacementI18n.i18n("Defaults")
            }
        ];
        for (let i = 0; i < profiles.length; ++i) {
            if (root.excludeIds.indexOf(profiles[i].id) < 0)
                rows.push(profiles[i]);
        }
        return rows;
    }

    title: mode === "parent" ? PlacementI18n.i18n("Set Parent Profile") : PlacementI18n.i18n("Rename Profile")
    standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
    // Ok is meaningless for create/rename without a name.
    readonly property bool _acceptable: !root._showName || nameField.text.trim().length > 0

    onOpened: {
        // Installed on open, not at construction, matching the sets pages'
        // edit dialog: Ok stays disabled while the name is empty so a blank
        // rename cannot silently close as a no-op (Enter is gated the same
        // way in the fields' onAccepted).
        standardButton(Kirigami.Dialog.Ok).enabled = Qt.binding(function () {
            return root._acceptable;
        });
        // Seed the parent picker imperatively on every open. A declarative
        // currentIndex binding would be severed the first time the user picks
        // an item (ComboBox assigns currentIndex internally), and this dialog
        // is a single reused instance — a severed binding would show, and
        // silently commit, the previous invocation's parent. Reset the
        // recorded pick too, so a mid-open model refresh re-seeds from THIS
        // invocation's parentId and not a previous invocation's choice.
        parentCombo.chosenParentId = "";
        let seeded = 0;
        for (let i = 0; i < root._parentModel.length; ++i) {
            if (root._parentModel[i].id === root.parentId) {
                seeded = i;
                break;
            }
        }
        parentCombo.currentIndex = seeded;
        if (root._showName)
            nameField.forceActiveFocus();
        else
            parentCombo.forceActiveFocus();
    }

    onAccepted: {
        if (!root._acceptable)
            return;

        const chosenParent = root._showParent ? (parentCombo.currentValue !== undefined ? parentCombo.currentValue : "") : "";
        root.profileAccepted(nameField.text.trim(), descField.text.trim(), chosenParent);
    }

    ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        TextField {
            id: nameField

            visible: root._showName
            Layout.fillWidth: true
            Layout.minimumWidth: Kirigami.Units.gridUnit * 18
            placeholderText: PlacementI18n.i18n("Profile name…")
            Accessible.name: PlacementI18n.i18n("Profile name")
            onAccepted: if (root._acceptable)
                root.accept()
        }

        TextField {
            id: descField

            visible: root._showName
            Layout.fillWidth: true
            placeholderText: PlacementI18n.i18n("Description (optional)…")
            Accessible.name: PlacementI18n.i18n("Profile description")
            onAccepted: if (root._acceptable)
                root.accept()
        }

        Label {
            visible: root._showParent
            text: PlacementI18n.i18n("Inherit from")
            color: Kirigami.Theme.disabledTextColor
        }

        ProfileComboBox {
            id: parentCombo

            visible: root._showParent
            Layout.fillWidth: true
            Layout.minimumWidth: Kirigami.Units.gridUnit * 18
            model: root._parentModel
            Accessible.name: PlacementI18n.i18n("Parent profile")
            // currentIndex is seeded imperatively in root.onOpened — see the
            // note there; a binding here would not survive the first user pick.
            // If the profile list refreshes while the dialog is open (a
            // debounced settings-edit re-read), the model rebuild resets
            // currentIndex — re-seed from the user's pick (or the original
            // parent when nothing was picked yet), mirroring the save form.
            property string chosenParentId: ""
            onActivated: chosenParentId = currentValue !== undefined ? currentValue : ""
            onModelChanged: {
                if (!root.visible)
                    return;
                const wanted = chosenParentId !== "" ? chosenParentId : root.parentId;
                const idx = indexOfValue(wanted);
                currentIndex = idx >= 0 ? idx : 0;
            }
        }

        Label {
            visible: root._showParent
            Layout.fillWidth: true
            Layout.maximumWidth: Kirigami.Units.gridUnit * 20
            text: PlacementI18n.i18n("Only settings that differ from the parent are stored in this profile.")
            color: Kirigami.Theme.disabledTextColor
            font: Kirigami.Theme.smallFont
            wrapMode: Text.WordWrap
        }
    }
}
