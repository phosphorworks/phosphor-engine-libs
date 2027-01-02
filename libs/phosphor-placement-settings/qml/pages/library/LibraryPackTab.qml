// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import QtQuick.Dialogs
import Phosphor.Design
import org.phosphor.placementsettings

// The packs of one kind, in the groups of their categories.
Column {
    id: root

    /// The page controller of the kind: the animations, the decorations or the overlays.
    required property var bridge
    /// The presets of the packs, a ShaderPresetBridge.
    required property QtObject presets
    /// The presets of the pointer packs. Only the decorations have these.
    property QtObject pointerPresets: null
    /// Deletes a pack of the user, a PackRemoval.
    required property QtObject removal
    property bool tabActive: true

    property var effects: root.bridge.availableShaderEffects()
    /// The ids of the packs that the app uses, as keys.
    property var _used: ({})
    // The cards are made when the user opens the tab for the first time.
    property bool _opened: false

    readonly property var _groups: {
        if (!root._opened)
            return [];
        const needle = search.text.trim().toLowerCase();
        const groups = {};
        for (const effect of root.effects) {
            const mine = Boolean(effect.isUserEffect);
            if (source.value !== "all" && mine !== (source.value === "user"))
                continue;
            const words = [effect.name, effect.id, effect.description, effect.category, effect.author].join(" ").toLowerCase();
            if (needle.length > 0 && words.indexOf(needle) < 0)
                continue;
            const category = String(effect.category || "");
            (groups[category] = groups[category] || []).push(effect);
        }
        // The packs without a category are the last group.
        const order = Object.keys(groups).sort((a, b) => a === "" ? 1 : b === "" ? -1 : a.localeCompare(b));
        return order.map(category => ({
                    "text": category !== "" ? category : PlacementI18n.i18nc("@title:group fallback for shaders without a category", "Uncategorized"),
                    "packs": groups[category].sort((a, b) => root._nameOf(a).localeCompare(root._nameOf(b)))
                }));
    }

    /// Before the groups change: the page keeps its scroll position.
    signal aboutToRebuild

    function _nameOf(effect: var): string {
        return String(effect.name || effect.id || "");
    }

    function _refreshUses(): void {
        const used = {};
        for (const effect of root.effects) {
            if ((root.bridge.shaderEffectUsages(effect.id) || []).length > 0)
                used[effect.id] = true;
        }
        root._used = used;
    }

    function _usesChanged(): void {
        if (root._opened)
            Qt.callLater(root._refreshUses);
    }

    function _install(folder: url): void {
        // The controller tells the reason of a failure.
        if (!root.bridge.installShaderPack(folder.toString()))
            return;
        const parts = FileUrl.toLocalFile(folder).split("/").filter(part => part.length > 0);
        PlacementWindow.showToast(root, PlacementI18n.i18nc("@info shader install success", "Installed shader pack “%1”.", parts[parts.length - 1] ?? ""));
    }

    function _open(): void {
        if (root.tabActive && !root._opened) {
            root._refreshUses();
            root._opened = true;
        }
    }

    spacing: Metrics.gapSection
    onTabActiveChanged: root._open()
    Component.onCompleted: root._open()

    Connections {
        target: root.bridge
        // Each controller has one of the two signals for a change of the uses.
        ignoreUnknownSignals: true

        function onShaderEffectsChanged() {
            root.aboutToRebuild();
            root.effects = root.bridge.availableShaderEffects();
            root._refreshUses();
            if (!packDialog.opened)
                return;
            // A surface pack and a pointer pack can have the same id.
            const fresh = root.effects.find(effect => effect.id === packDialog.packId && effect.type === packDialog.effect.type);
            if (fresh)
                packDialog.reload(fresh);
            else
                packDialog.dismiss();
        }

        function onShaderProfileChanged() {
            root._usesChanged();
        }

        function onProfilesChanged() {
            root._usesChanged();
        }
    }

    Item {
        width: parent.width
        height: search.implicitHeight

        FindShortcut {
            field: search
        }

        SearchField {
            id: search

            objectName: "librarySearchField"
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(240, parent.width - source.width - addButton.width - 2 * Metrics.space12)
            placeholderText: PlacementI18n.i18n("Search")
            Accessible.name: PlacementI18n.i18n("Search")
        }

        Segmented {
            id: source

            objectName: "librarySourceChoice"
            anchors.left: search.right
            anchors.leftMargin: Metrics.space12
            anchors.verticalCenter: parent.verticalCenter
            label: PlacementI18n.i18nc("@label where a pack comes from", "Source")
            value: "all"
            options: [
                {
                    "value": "all",
                    "text": PlacementI18n.i18nc("@option show all packs", "All")
                },
                {
                    "value": "included",
                    "text": PlacementI18n.i18nc("@option show the packs of the app", "Included")
                },
                {
                    "value": "user",
                    "text": PlacementI18n.i18nc("@option show the packs of the user", "Mine")
                }
            ]
            onPicked: value => source.value = value
        }

        PushButton {
            id: addButton

            objectName: "libraryAddPackButton"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: PlacementI18n.i18nc("@action:button", "Add pack")
            onClicked: folderDialog.open()
        }
    }

    Repeater {
        model: root._groups

        SettingSection {
            id: group

            required property var modelData

            width: root.width
            text: modelData.text

            Flow {
                id: cards

                readonly property int _columns: Math.max(1, Math.min(3, Math.floor((width + spacing) / (200 + spacing))))

                width: parent.width
                spacing: Metrics.space12

                Repeater {
                    model: group.modelData.packs

                    LibraryPackCard {
                        id: card

                        required property var modelData

                        width: Math.floor((cards.width - (cards._columns - 1) * cards.spacing) / cards._columns)
                        effect: modelData
                        inUse: root._used[modelData.id] === true
                        onClicked: packDialog.show(modelData, card)
                    }
                }
            }
        }
    }

    EmptyState {
        objectName: "libraryNoPack"
        width: parent.width
        height: 280
        visible: root._opened && root._groups.length === 0
        iconName: "search"
        text: PlacementI18n.i18nc("@info the search found nothing", "No pack has this name")
    }

    LibraryPackDialog {
        id: packDialog

        fallbackFocus: search
        host: root
        bridge: root.bridge
        removal: root.removal
        presets: root.presets
        pointerPresets: root.pointerPresets
    }

    // A pack is a folder.
    FolderDialog {
        id: folderDialog

        title: PlacementI18n.i18nc("@title:window", "Add pack")
        onAccepted: root._install(selectedFolder)
    }
}
