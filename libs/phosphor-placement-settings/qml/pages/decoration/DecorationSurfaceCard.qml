// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import Phosphor.Style as Style
import org.phosphor.placementsettings

// Per-surface decoration override card backed by DecorationProfileTree.
// Toggling ON calls engageOverride (persisting an empty direct profile without
// pinning inherited chain/params, or clearing the explicit undecorated marker
// on seeded surfaces) and latches _editorLatch. Toggling OFF clears the
// override so the surface inherits again (or records an explicit empty chain
// on seeded surfaces).
Item {
    id: root

    required property string surfacePath
    required property string cardLabel
    // The visible name of each surface path of the page.
    property var surfaceLabels: ({})
    property bool alwaysEnabled: false
    property bool isParentNode: false

    required property QtObject bridge
    required property QtObject presets
    required property QtObject pointerPresets

    readonly property bool _baselineIsolated: root.bridge ? root.bridge.isBaselineIsolated(root.surfacePath) : false
    readonly property bool _isPointer: root.surfacePath === "pointer"
    readonly property string _previewKind: root._isPointer ? "pointer" : "decoration"
    readonly property var _previewController: {
        if (!root.bridge)
            return null;
        return root._isPointer ? root.bridge.pointerPreviewController : root.bridge.previewController;
    }

    property bool _editorLatch: false
    readonly property bool _editing: root.alwaysEnabled || (root._hasOverride && !root._undecorated) || root._editorLatch

    property var _effects: []
    property bool _hasOverride: false
    property bool _undecorated: false
    property var _resolved: ({})
    property var _raw: ({})
    property var _chain: []
    property var _params: ({})
    property var _ownParams: ({})
    property var _presetIds: ({})
    property var _disabledPacks: []
    property string _parentChainText: ""
    property int _shadowingChildrenCount: 0

    function _stringListsEqual(a: var, b: var): bool {
        if (a === b)
            return true;
        if (!a || !b || a.length !== b.length)
            return false;
        for (let i = 0; i < a.length; ++i) {
            if (a[i] !== b[i])
                return false;
        }
        return true;
    }

    function _computeParentChainText(): string {
        if (!root.bridge)
            return "";
        const chain = root.bridge.parentChain(root.surfacePath);
        return chain.slice(1).map(path => root.surfaceLabels?.[path] ?? path).join(" ← ");
    }

    function _refreshEffects(): void {
        if (!root.bridge)
            return;
        root._effects = root.bridge.availableShaderEffectsForPath(root.surfacePath);
    }

    function refresh(): void {
        if (!root.bridge)
            return;
        const wasOverride = root._hasOverride && !root._undecorated;
        root._hasOverride = root.bridge.hasOverride(root.surfacePath);
        root._undecorated = root.bridge.isExplicitlyUndecorated(root.surfacePath);
        if (wasOverride && !(root._hasOverride && !root._undecorated))
            root._editorLatch = false;
        root._resolved = root.bridge.resolvedProfile(root.surfacePath);
        root._raw = root.bridge.rawProfile(root.surfacePath);

        const nextChain = root.bridge.chainAt(root.surfacePath);
        if (!root._stringListsEqual(root._chain, nextChain))
            root._chain = nextChain;

        root._params = (root._raw && root._raw.parameters) ? root._raw.parameters : ((root._resolved && root._resolved.parameters) ? root._resolved.parameters : ({}));
        root._ownParams = (root._raw && root._raw.parameters) ? root._raw.parameters : ({});
        root._presetIds = (root._raw && root._raw.presetIds) ? root._raw.presetIds : ((root._resolved && root._resolved.presetIds) ? root._resolved.presetIds : ({}));

        const nextDisabled = root.bridge.disabledPacksAt(root.surfacePath);
        if (!root._stringListsEqual(root._disabledPacks, nextDisabled))
            root._disabledPacks = nextDisabled;

        root._parentChainText = root._computeParentChainText();
        root._shadowingChildrenCount = root.bridge.overrideDescendantCount(root.surfacePath);
    }

    function _resolvedSummary(): string {
        const c = root._resolved && root._resolved.chain ? root._resolved.chain : [];
        return c.length > 0 ? root._packNames(c).join(", ") : PlacementI18n.i18nc("@item no decoration packs in the chain", "None");
    }

    function _packNames(ids: var): var {
        const out = [];
        for (let i = 0; i < ids.length; ++i) {
            let found = PlacementI18n.i18nc("@info item missing", "(missing: %1)", ids[i]);
            for (let j = 0; j < root._effects.length; ++j) {
                if (root._effects[j] && root._effects[j].id === ids[i]) {
                    found = root._effects[j].name;
                    break;
                }
            }
            out.push(found);
        }
        return out;
    }

    objectName: "decorationSurfaceCard_" + root.surfacePath
    implicitHeight: section.implicitHeight

    Component.onCompleted: {
        root._refreshEffects();
        root.refresh();
    }

    Connections {
        target: root.bridge

        function onProfilesChanged() {
            root.refresh();
        }
        function onShaderEffectsChanged() {
            root._refreshEffects();
            root.refresh();
        }
    }

    SettingSection {
        id: section

        width: parent.width
        text: root.cardLabel

        trailing: Style.Switch {
            id: overrideSwitch

            objectName: "overrideSwitch"
            visible: !root.alwaysEnabled
            width: visible ? implicitWidth : 0
            Accessible.name: PlacementI18n.i18n("Customize decoration for %1", root.cardLabel)
            onToggled: {
                if (checked) {
                    if (root.bridge && root.bridge.engageOverride(root.surfacePath))
                        root._editorLatch = true;
                } else {
                    root._editorLatch = false;
                    if (root.bridge)
                        root.bridge.clearOverride(root.surfacePath);
                }
            }

            Binding {
                target: overrideSwitch
                property: "checked"
                value: root._editing
                restoreMode: Binding.RestoreNone
            }
        }

        // Cascade banner (parent editing) or inheritance breadcrumb (leaf inheriting)
        InlineMessage {
            objectName: "inheritanceBanner"
            width: parent.width
            kind: "info"
            visible: root.isParentNode ? root._editing : !root._editing
            text: {
                if (root.isParentNode)
                    return PlacementI18n.i18n("Settings here apply to all child surfaces unless individually overridden.");
                const resolvedChain = (root._resolved && root._resolved.chain) ? root._resolved.chain : [];
                if (root._undecorated || (root._baselineIsolated && resolvedChain.length === 0))
                    return root._isPointer ? PlacementI18n.i18n("Not decorated. Add a pointer pack to style the cursor.") : PlacementI18n.i18n("Not decorated. Add a decoration pack to style this surface.");
                if (root._parentChainText.length > 0)
                    return PlacementI18n.i18n("Inheriting from: %1", root._parentChainText);
                return PlacementI18n.i18n("Using global defaults");
            }
        }

        // Shadowing-children warning (parent-node cards only)
        InlineMessage {
            objectName: "shadowingChildrenBanner"
            width: parent.width
            kind: "warning"
            visible: root.isParentNode && root._shadowingChildrenCount > 0
            text: PlacementI18n.i18np("%n descendant surface has its own override that shadows this parent.", "%n descendant surfaces have overrides that shadow this parent.", root._shadowingChildrenCount)

            PushButton {
                objectName: "clearShadowingButton"
                icon.name: "clear"
                text: PlacementI18n.i18n("Clear shadowing children")
                onClicked: {
                    if (root.bridge)
                        root.bridge.clearOverrideDescendants(root.surfacePath);
                }
            }
        }

        // Read-only summary when inheriting
        SettingGroup {
            width: parent.width
            visible: !root._editing

            SettingRow {
                objectName: "inheritingSummaryRow"
                text: PlacementI18n.i18n("Active chain")

                Text {
                    objectName: "inheritingCurrentChainLabel"
                    width: Math.min(implicitWidth, Math.max(0, section.width - Metrics.padCard * 2 - 140))
                    elide: Text.ElideRight
                    text: PlacementI18n.i18n("Current: %1", root._resolvedSummary())
                    textFormat: Text.PlainText
                    color: Theme.muted
                    font.family: Metrics.fontUi
                    font.pixelSize: Metrics.textLabel
                    font.weight: Metrics.weightBody
                }
            }
        }

        // Active chain editor when engaged
        SettingGroup {
            width: parent.width
            visible: root._editing

            ChainEditor {
                id: chainEditor

                objectName: "chainEditor"
                width: parent.width
                availableShaders: root._effects
                chain: root._chain
                packParameters: root._params
                packOwnParameters: root._ownParams
                packPresetIds: root._presetIds
                presetBridge: root._isPointer ? root.pointerPresets : root.presets
                supportsSingleParamClear: true
                disabledPacks: root._disabledPacks
                previewKind: root._previewKind
                previewController: root._previewController
                emptyChainText: root._isPointer ? PlacementI18n.i18n("No pointer packs.") : PlacementI18n.i18n("No decoration packs.")
                emptyChainAddHintText: root._isPointer ? PlacementI18n.i18n("No pointer packs. Add one below.") : PlacementI18n.i18n("No decoration packs. Add one below.")
                addRowTitle: root._isPointer ? PlacementI18n.i18n("Add pointer pack") : PlacementI18n.i18n("Add decoration pack")
                addRowDescription: root._isPointer ? PlacementI18n.i18n("Stack another pack onto the pointer's chain") : PlacementI18n.i18n("Stack another pack onto this surface's chain")
                noPacksInstalledText: root._isPointer ? PlacementI18n.i18n("No pointer packs are installed") : PlacementI18n.i18n("No decoration packs are installed")
                addComboAccessibleDescription: root._isPointer ? PlacementI18n.i18n("Add a pointer pack to the pointer's chain") : PlacementI18n.i18n("Add a decoration pack to this surface's chain")
                onChainChangeRequested: newChain => {
                    if (root.bridge)
                        root.bridge.setChain(root.surfacePath, newChain);
                }
                onLayerEnabledChangeRequested: (packId, enabled) => {
                    if (root.bridge)
                        root.bridge.setChainLayerEnabled(root.surfacePath, packId, enabled);
                }
                onParamChangeRequested: (packId, paramId, value) => {
                    if (root.bridge)
                        root.bridge.setChainParam(root.surfacePath, packId, paramId, value);
                }
                onParamResetRequested: (packId, paramId) => {
                    if (!root.bridge)
                        return;
                    const own = (root._ownParams && root._ownParams[packId]) ? root._ownParams[packId] : ({});
                    const remaining = {};
                    let hasRemaining = false;
                    for (const key in own) {
                        if (key !== paramId) {
                            remaining[key] = own[key];
                            hasRemaining = true;
                        }
                    }
                    root.bridge.setChainParams(root.surfacePath, packId, ({}));
                    if (hasRemaining)
                        root.bridge.setChainParams(root.surfacePath, packId, remaining);
                }
                onParamsRandomizeRequested: (packId, rolled) => {
                    if (root.bridge)
                        root.bridge.setChainParams(root.surfacePath, packId, rolled);
                }
                onParamsResetRequested: (packId, defaults) => {
                    if (!root.bridge)
                        return;
                    const engaged = root._presetIds && root._presetIds[packId] !== undefined && String(root._presetIds[packId]).length > 0;
                    root.bridge.setChainParams(root.surfacePath, packId, engaged ? ({}) : defaults);
                }
                onPresetChangeRequested: (packId, presetId) => {
                    if (root.bridge)
                        root.bridge.setChainPreset(root.surfacePath, packId, presetId);
                }
                onPresetRevertRequested: packId => {
                    if (root.bridge)
                        root.bridge.setChainParams(root.surfacePath, packId, ({}));
                }
            }
        }
    }
}
