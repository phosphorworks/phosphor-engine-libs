// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import Phosphor.Design
import org.phosphor.placementsettings

/**
 * @brief Reusable card for per-event animation configuration.
 *
 * Each card edits one event in the `PhosphorAnimation::ProfilePaths`
 * taxonomy (e.g. `editor.snapIn`, `osd.show`). Overrides are PER FIELD:
 * editing the duration writes only the duration field and editing the
 * curve writes only the curve field into this event's entry in the
 * `Animations/MotionProfileTree` config key, so the untouched field keeps following
 * the parent chain and the Global defaults. Timing and shader controls are
 * directly editable without an override switch; editing any field writes that
 * field's override, and per-field revert links or the card's Reset button
 * return the event to inheritance. A reload of the whole config (Discard, a
 * settings profile) reaches every card as a tree-wide `overrideChanged("")`
 * broadcast.
 *
 * The shader axis follows the same per-field principle through a different
 * store. It lives in the ShaderProfileTree rather than in a profile file, and
 * it splits into TWO fields: which pack the event uses, and the parameter
 * values for it. Moving a parameter slider writes only the parameters, so an
 * event that inherits its pack keeps inheriting it and follows the parent when
 * the parent's pack changes. Picking from the picker is what writes the pack.
 * The one asymmetry with timing is worth knowing: parameter values are stored
 * as a whole map rather than per key, so once an event owns any of them it
 * owns all of them and stops following the parent's parameter edits. The
 * shader row's ownership caption is where that is disclosed.
 *
 * Controls: timing-mode (Easing/Spring), curve thumbnail with
 * "Customize…" dialog, duration slider and inheritance breadcrumb. On
 * shader-supported paths it also has the shader picker and its per-shader
 * parameter editor (both wired through the shared AnimationProfileEditor). Setting
 * `simpleTiming` trims that down to duration, shader and shader parameters.
 *
 * Required properties:
 *   - eventPath:  full path string from `ProfilePaths::` (e.g. "editor.snapIn")
 *   - eventLabel: human-readable label
 *
 * Optional properties:
 *   - isParentNode: bool. Flips the inheritance banner copy
 *   - collapsible: bool. A header click collapses the body
 *   - simpleTiming: bool. Hides the timing-mode combo and the curve editor
 *     (the per-field write rule already keeps a duration-only edit from
 *     pinning the inherited curve; simple mode just trims the chrome)
 *   - mirrorPaths: list<string>. Extra event paths every write is echoed to,
 *     so one card can front several events (open mirrored onto close)
 *
 * AnimationEventState has the values and the writers, and this file has the look.
 */
AnimationEventState {
    id: root

    property bool isParentNode: false
    property bool collapsible: false
    /// The label of each card on the host page, by event path. The card names
    /// an ancestor by the label the user sees on its card ("All Windows"), and
    /// falls back to the controller's label for an ancestor with no card here.
    property var pageEventLabels: ({})
    /// The card's hosting SettingSection. The virtualized card list re-registers
    /// its search anchor against this once the card builds, so a deep-link
    /// reveal can expand the card when it's collapsed.
    readonly property Item settingsCard: card
    property alias expanded: card.expanded

    // The editor changes these two itself, so they are no bindings.
    onCurrentShaderParamsChanged: editor.shaderParams = root.currentShaderParams
    onLockedShaderParamsChanged: editor.lockedShaderParams = root.lockedShaderParams

    // The editor changes its timing before it sends a signal. A Binding keeps
    // working after such a change.
    component EditorTiming: Binding {
        target: editor
        restoreMode: Binding.RestoreNone
    }

    EditorTiming {
        property: "timingMode"
        value: root.currentTimingMode
    }
    EditorTiming {
        property: "duration"
        value: root.currentDuration
    }
    EditorTiming {
        property: "easingCurve"
        value: root.currentEasingCurve
    }
    EditorTiming {
        property: "springOmega"
        value: root.currentSpringOmega
    }
    EditorTiming {
        property: "springZeta"
        value: root.currentSpringZeta
    }

    objectName: "animationEventCard_" + root.eventPath
    implicitWidth: card.implicitWidth
    implicitHeight: card.implicitHeight

    SettingSection {
        id: card

        property bool expanded: true

        objectName: "eventCardSection"
        width: parent.width
        text: root.eventLabel

        trailing: Row {
            spacing: Metrics.space8

            TipIconButton {
                id: resetOverrideButton

                objectName: "resetOverrideButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root.overrideEnabled || root._storesShaderOverride
                width: visible ? implicitWidth : 0
                iconName: "restart"
                text: PlacementI18n.i18n("Reset %1 to inherited", root.eventLabel)
                onClicked: root.resetOverrides()
            }

            IconButton {
                id: collapseButton

                objectName: "collapseButton"
                anchors.verticalCenter: parent.verticalCenter
                visible: root.collapsible
                width: visible ? implicitWidth : 0
                iconName: card.expanded ? "chevronDown" : "chevronRight"
                text: card.expanded ? PlacementI18n.i18n("Collapse %1", root.eventLabel) : PlacementI18n.i18n("Expand %1", root.eventLabel)
                Accessible.description: card.expanded ? PlacementI18n.i18n("Expanded. Activate to collapse.") : PlacementI18n.i18n("Collapsed. Activate to expand.")
                onClicked: card.expanded = !card.expanded
            }
        }

        Column {
            id: cardBody

            objectName: "eventCardBody"
            width: parent.width
            spacing: Metrics.gapLoose
            visible: !root.collapsible || card.expanded

            // ── Inheritance banners + "Current:" line ─────────────────
            // Presentation-only stack, split into its own component. Every
            // value is fed from the card's derived state; the shadowing
            // warning's one action is emitted back.
            AnimationEventCardBanners {
                width: parent.width
                isParentNode: root.isParentNode
                overrideActive: root.overrideEnabled
                shadowingChildrenCount: root._shadowingChildrenCount
                staleParamChildrenCount: root._staleParamChildrenCount
                mirrorsDiverged: root._mirrorsDiverged
                divergentPathCount: root._divergentPathCount
                writePathCount: root._writePaths.length
                parentChain: root.parentChainText()
                shaderIsolationRoot: root._shaderIsolationRoot
                shaderIsolationRootLabel: root._shaderIsolationRoot.length > 0 ? root.shaders.eventLabel(root._shaderIsolationRoot) : ""
                inheritSummary: root.inheritSummaryText()
                // The return is deliberately not read. Both branches are
                // self-correcting: the writer's `finally` runs
                // refreshShaderFromTree() + refreshFromTree() whether the clear
                // landed or was refused, so the shadowing count and the banner
                // are current either way, and the controller owns the refusal
                // toast. Reading the -1 here would only duplicate that.
                onClearShadowingRequested: root._clearShaderOverrideDescendantsOnAll()
                onClearStaleParamsRequested: root._clearStaleParamDescendantsOnAll()
            }

            SettingGroup {
                id: cardGroup

                objectName: "eventCardGroup"
                width: parent.width

                // Timing controls are always visible so any event can be edited
                // directly without flipping an override switch; the shader
                // section appears whenever the event supports a shader leg.
                AnimationProfileEditor {
                    id: editor

                    width: parent.width
                    animations: root.shaders
                    eventLabel: root.eventLabel
                    shaderEffectId: root.currentShaderEffectId
                    shaderPresetId: root.currentShaderPresetId
                    shaderLegSupported: root._shaderLegSupported
                    onTimingModeChanged: root.currentTimingMode = timingMode
                    onDurationChanged: root.currentDuration = duration
                    onEasingCurveChanged: root.currentEasingCurve = easingCurve
                    onSpringOmegaChanged: root.currentSpringOmega = springOmega
                    onSpringZetaChanged: root.currentSpringZeta = springZeta
                    showTimingSection: true
                    simpleTiming: root.simpleTiming
                    showOverrideStatus: true
                    curveOverridden: root._ownsCurveOverride
                    // The caption describes THIS event, the remove control acts on
                    // the whole write group, so the two are fed from different
                    // predicates on purpose. See `_anyWritePathOwnsShaderPack`.
                    shaderOwnsPack: root._ownsShaderPack
                    shaderOwnsParamsOnly: root._ownsShaderParamsOnly
                    shaderOwnsPresetOnly: root._ownsShaderPresetOnly
                    // Not "only": the caption mentions the preset additively, so a card
                    // storing a preset AND a parameter says both.
                    shaderOwnsPreset: !root._ownsShaderPack && root._primaryPresetId.length > 0
                    shaderParamsStale: root._shaderParamsStale
                    // The raw map, NOT `currentShaderParams`: that one is the
                    // resolved walk-up this card displays, and the preset axis has
                    // to know what this event stores of its own.
                    shaderOwnParams: (root._primaryRawShader && root._primaryRawShader.parameters) || ({})
                    shaderInheritedParams: root._inheritedShaderParams.parameters || ({})
                    shaderInheritedFrom: root.pageEventLabels[root._inheritedShaderParams.path || ""] || root._inheritedShaderParams.label || ""
                    shaderOverrideStored: root._storesShaderOverride
                    shaderBlocksInherited: root._shaderBlocksInherited
                    shaderPackRemovable: root._anyWritePathOwnsShaderPack
                    shaderPackNameIsExact: root._allWritePathsHoldShownPack
                    durationOverridden: root._ownsDurationOverride
                    enableLocking: true
                    enableRandomize: true
                    enableImage: false
                    // Live preview of the picked pack in the expanded shader
                    // section, on the animations page's own preview controller.
                    // Gate on card expansion so collapsing the card tears down
                    // the live preview pane instead of leaving it active hidden.
                    previewActive: true
                    shaderPreviewController: (!root.collapsible || card.expanded) ? root.shaders.previewController : null
                    // Named parameter presets for the animation family. The bridge
                    // is shared across every card; each one only ever asks it about
                    // the pack it is showing.
                    shaderPresetBridge: root.presets
                    // Live per-field commit. The slider's 30 Hz drag fires
                    // `durationEdited` on every move, writing only the duration
                    // field of the merged Profile JSON. Curve edits (mode combo,
                    // curve dialog, spring dialog) write only the curve field.
                    onDurationEdited: root.commitDurationOverride()
                    onCurveEdited: root.commitCurveOverride()
                    // The per-field revert links restore inheritance for one
                    // field without touching the other or the shader leg.
                    onCurveRevertRequested: root._clearFieldOnAll("curve")
                    onDurationRevertRequested: root._clearFieldOnAll("duration")
                    // Picker model fed via the registry-tick dependency
                    // so the binding re-evaluates on
                    // `shaderEffectsChanged`.
                    // Path-aware list: pre-filtered to the shaders that can drive
                    // this event, so the category picker only offers compatible
                    // shaders (e.g. the geometry-only window-morph is omitted on a
                    // show/hide event).
                    availableShaders: {
                        void (root._shaderRegistryRev);
                        return root.shaders.availableShaderEffectsForPath(root.eventPath);
                    }
                    // Parameter schema for the picked shader, fed in the same
                    // registry-tick-bound way so the editor doesn't reach the
                    // controller itself.
                    shaderParamSchema: {
                        void (root._shaderRegistryRev);
                        return editor.shaderEffectId.length > 0 ? root.shaders.shaderParametersForPath(editor.shaderEffectId, root.eventPath) : [];
                    }
                    // Lock state is deliberately not handled here: it is working
                    // state only, and AnimationProfileEditor does not re-emit it
                    // (see its ShaderParamsEditor handler). Nothing to connect.
                    onShaderEffectActivated: id => root.pickShader(id)
                    // Drop this event's own shader choice so it follows its
                    // ancestors again. The opposite of the None sentinel above,
                    // which BLOCKS them.
                    onShaderRevertRequested: {
                        root._clearShaderOverrideOnAll();
                    }
                    onShaderParamWriteRequested: function (effectId, paramId, value) {
                        root._writeShaderParam(effectId, paramId, value);
                    }
                    onShaderPresetDeleted: presetId => root.dropDeletedPreset(presetId)
                    onShaderPresetWriteRequested: function (presetId) {
                        root._setShaderPresetOnAll(presetId);
                    }
                    onShaderPresetRevertRequested: {
                        // Dropping the deltas is the whole revert: every value then
                        // resolves from the preset again.
                        root._setShaderParamsOnAll({});
                    }
                    onShaderInheritedRevertRequested: root.revertInheritedShaderParams()
                    onRandomizeRequested: rolled => root._writeAllShaderParams(root.currentShaderEffectId, rolled)
                    onResetRequested: defaults => root.resetShaderParams(defaults)
                }
            }
        }
    }
}
