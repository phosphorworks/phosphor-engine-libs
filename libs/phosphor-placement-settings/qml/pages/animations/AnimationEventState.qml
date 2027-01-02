// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

/**
 * @brief What one animation event has and plays, without a look.
 *
 * AnimationEventCard (the condensed page) and AnimationEventRow (Transitions
 * and Motion) show the same event in two forms. This item reads the event from
 * the two trees, keeps the values that the controls show, and has the writers.
 *
 * Overrides are per field: an edit of the duration writes only the duration of
 * the event, and the curve keeps following the events above it. The writers
 * are in AnimationEventCardWriters, AnimationEventCardTimingIo and
 * AnimationEventCardShaderIo, and this item has a function for each.
 */
Item {
    id: root

    required property string eventPath
    required property string eventLabel
    /// The animations controller (AnimationsPageController): the `shaders`
    /// part of the ConfigPage of the host page. The card reads and writes the
    /// per-event trees through it.
    required property QtObject shaders
    /// The named parameter presets of the animation packs (ShaderPresetBridge):
    /// the `presets` part of the ConfigPage of the host page.
    required property QtObject presets
    /// Simple-mode trim, forwarded to the embedded AnimationProfileEditor:
    /// hides the timing-mode machinery, keeping duration + shader + params.
    property bool simpleTiming: false
    /// Extra event paths that receive every write this card makes, so one
    /// card can drive a group of analogous events (e.g. a combined
    /// "opened & closed" card writing both window.appearance.open and
    /// .close). The card still READS from `eventPath` alone. The mirrors
    /// are write-only followers.
    ///
    /// Mirroring is intrinsic to the write, deliberately NOT implemented by
    /// observing profile-change signals: the shader signal is a path-agnostic
    /// broadcast, so an observer cannot tell a user edit on this card from an
    /// unrelated card's edit, a Discard, or a profile switch, and would clobber
    /// divergent mirror values. Writing through the call the user's action
    /// triggers has none of those failure modes.
    /// Deliberately `var` (a JS array), not `list<string>`: _writePaths does
    /// `[eventPath].concat(mirrorPaths)`, and Array.prototype.concat SPREADS
    /// only true JS arrays. A QML list proxy would be appended as one element,
    /// silently turning every mirror write into a write to a bogus path.
    property var mirrorPaths: []

    /// True while _setOverrideMerged is writing, so the overrideChanged each
    /// write emits does not re-enter refreshFromTree mid-loop.
    property bool _committing: false

    /// The shader-axis counterpart, for every writer that moves the shader
    /// tree (_setShaderOverrideOnAll, _setShaderParamsOnAll and the two
    /// shader clears).
    property bool _committingShader: false

    /// The declared mirrors minus any the controller rejects as an event path.
    /// A misspelled entry is refused by every writer, so it can never receive
    /// an edit and its stored state can never match the primary's. That
    /// latches the divergence banner on with no control able to clear it.
    /// Dropping it here is what actually prevents that; Component.onCompleted
    /// warns so the drop is not silent.
    /// `|| []` because mirrorPaths is deliberately untyped `var`, so a consumer
    /// can leave it undefined.
    readonly property var _validMirrorPaths: {
        const declared = root.mirrorPaths || [];
        var kept = [];
        for (var i = 0; i < declared.length; ++i) {
            if (root.shaders.isValidEventPath(declared[i]))
                kept.push(declared[i]);
        }
        return kept;
    }
    /// Every path this card writes: its own, then the surviving mirrors.
    readonly property var _writePaths: [root.eventPath].concat(root._validMirrorPaths)
    // ── Internal state, one source of truth per UX axis ─────────────
    // The on-disk schema is `Profile::toJson()`: a single `curve`
    // string that's either an easing wire format ("x1,y1,x2,y2",
    // "elastic-out:amp,per", etc.) or a spring ("spring:omega,zeta").
    // The card unpacks it on read into the working state below, and
    // re-packs on write. Easing and spring values are remembered
    // independently across timing-mode toggles so the user doesn't
    // lose their easing curve when previewing spring physics.
    property bool overrideEnabled: false
    /// This path's own stored TIMING profile, assigned by refreshFromTree from
    /// the read it already performs (so no extra file open). Drives the
    /// per-field status captions and the ownership tests below.
    ///
    /// Only the PRIMARY path's, not a map over the whole write group. The group
    /// writers used to need every path's stored profile to merge over, and
    /// cached them here to stay off the file-open path on a drag tick; that
    /// merge now happens C++-side against its own memoized reads, so the cache
    /// and its per-path read loop are gone with it.
    ///
    /// Not `readonly` because it is assigned rather than derived, but
    /// `refreshFromTree` is its only writer. An outside assignment is
    /// overwritten on the next refresh, like every other derived value here.
    property var _primaryRaw: ({})
    /// Whether this event DIRECTLY owns each timing field. Matches the
    /// presence tests the resolver uses: any engaged duration counts, and a
    /// curve counts only as a non-empty string.
    readonly property bool _ownsDurationOverride: root._primaryRaw.duration !== undefined
    readonly property bool _ownsCurveOverride: typeof root._primaryRaw.curve === "string" && root._primaryRaw.curve.length > 0
    /// This path's own STORED shader profile, assigned by refreshFromTree from
    /// the `rawShaderProfile` read it already performs. The shader-axis twin of
    /// `_primaryRaw` above, and not `readonly` for the same reason: it is
    /// assigned rather than derived, with refreshFromTree its only writer.
    ///
    /// Kept as the raw map so the three ownership tests below are DERIVED from
    /// it rather than each being assigned separately. The imperative form would
    /// have re-created, three times over, the staleness the comment on
    /// refreshShaderFromTree warns about: a future caller running that function
    /// alone would leave every one of them describing the previous state.
    property var _primaryRawShader: ({})
    /// Whether this event DIRECTLY owns its shader pack, as opposed to showing
    /// one inherited from an ancestor. The id the editor renders is the
    /// RESOLVED one and cannot answer this on its own.
    ///
    /// Engaged-EMPTY is deliberately NOT ownership: that is the explicit "no
    /// shader here" sentinel, which is a refusal rather than a pack this event
    /// chose. `_storesShaderOverride` is what covers that state.
    readonly property bool _ownsShaderPack: typeof root._primaryRawShader.effectId === "string" && root._primaryRawShader.effectId.length > 0
    /// Whether this event inherits its pack but owns every parameter VALUE.
    /// This is what a parameter slider writes on an inheriting event.
    readonly property bool _ownsShaderParamsOnly: !root._ownsShaderPack && Boolean(root._primaryRawShader.parameters) && Object.keys(root._primaryRawShader.parameters).length > 0
    /// Whether this event stores a shader override of ANY shape, sentinel
    /// included. Gates the revert affordance, which has to reach the state
    /// where the pack row is not rendered at all.
    readonly property bool _storesShaderOverride: Object.keys(root._primaryRawShader).length > 0
    /// This event's OWN preset reference, empty when it stores none.
    ///
    /// Read from the raw profile, never the resolved one: a resolved id may have
    /// been inherited from an ancestor, and picking "None" against an inherited
    /// preset is a different gesture from clearing one this event stores.
    readonly property string _primaryPresetId: typeof root._primaryRawShader.presetId === "string" ? root._primaryRawShader.presetId : ""
    /// Whether this event owns a preset reference and nothing else. This is the
    /// state that `setShaderPresetOnPaths` deliberately stores when a user picks a preset on
    /// an event that inherits its pack. It IS a stored override that changes what
    /// renders, which is why `overrideEnabled` below has to count it.
    readonly property bool _ownsShaderPresetOnly: !root._ownsShaderPack && !root._ownsShaderParamsOnly && root._primaryPresetId.length > 0
    /// Whether this event holds the engaged-EMPTY sentinel specifically: it
    /// resolves to no shader AND blocks what an ancestor would have given it.
    /// Narrower than `_storesShaderOverride`, because a params-only override
    /// also renders empty once its ancestor's pack goes away and that is a
    /// different thing to tell the user.
    readonly property bool _shaderBlocksInherited: typeof root._primaryRawShader.effectId === "string" && root._primaryRawShader.effectId.length === 0
    /// True when ANY path in the write group owns a pack, which is what the
    /// row's remove control keys on.
    ///
    /// Separate from `_ownsShaderPack` because the caption describes THIS event
    /// while that control WRITES the whole group, and a group whose members
    /// disagree would otherwise get a label derived from one member and an
    /// action applied to all of them. Assigned by refreshFromTree from a single
    /// controller call rather than derived, because the answer lives in the
    /// shader tree and only C++ can read the group in one pass.
    property bool _anyWritePathOwnsShaderPack: false
    /// True when EVERY write path stores the pack the row is currently showing,
    /// which is what makes it honest to name that pack on the remove control.
    ///
    /// `shaderName` comes from the primary path's RESOLVED id while the control
    /// clears the whole group, so on a group whose members hold different packs
    /// the named one need not be the one removed. Assigned from the same
    /// shader refresh as the id it is about, for the reason spelled out there:
    /// `refreshFromTree` cannot compute it, because the id is not current yet
    /// the first time that function runs.
    property bool _allWritePathsHoldShownPack: false
    // ── The values that the controls show ───────────────────────────
    // refreshFromTree() and refreshShaderFromTree() set them from the trees. A
    // control sets one before it calls the writer for it.
    property int currentTimingMode: CurvePresets.timingModeEasing
    property int currentDuration: CurvePresets.defaultDurationMs
    property string currentEasingCurve: CurvePresets.defaultEasingCurve
    property real currentSpringOmega: CurvePresets.defaultSpringOmega
    property real currentSpringZeta: CurvePresets.defaultSpringZeta
    property string currentShaderEffectId: ""
    property string currentShaderPresetId: ""
    property var currentShaderParams: ({})
    property var lockedShaderParams: ({})
    readonly property string currentCurveString: root.currentTimingMode === CurvePresets.timingModeSpring ? "spring:" + root.currentSpringOmega.toFixed(2) + "," + root.currentSpringZeta.toFixed(2) : root.currentEasingCurve
    // Cached resolved-profile lookup. The C++ Q_INVOKABLE walks the
    // parent chain on every call; before this cache, the inheritance-
    // banner Label re-evaluated `inheritSummaryText()` on every
    // `currentTimingMode` / `currentDuration` / `currentEasingCurve`
    // change (each binding dependency), so a single keystroke on the
    // duration slider drove N round-trips into C++ where N is the
    // number of cards on the page. The revision tick (_inheritRev)
    // invalidates only when the profile chain actually changes. See
    // the Connections block below that bumps it on overrideChanged.
    property int _inheritRev: 0

    // The Global timing values live on ISettings, not in a profile file, so
    // they emit no overrideChanged. Without this the inheritance breadcrumb and
    // every inheriting card's seeded controls keep showing the previous
    // Global until the page is rebuilt. This is visible on the simple page,
    // where the Global card and the cards inheriting from it share one screen.
    Connections {
        // Route through _reseedFromInherited (cache bump plus, for a card
        // not owning both timing fields, the one chain walk the "Current:"
        // label was going to trigger anyway) rather than a full refreshFromTree, which
        // would re-create the very N-round-trip storm _inheritRev exists to
        // prevent: this fires at slider rate while the Global duration is
        // dragged, and every built card would re-read the whole override tree
        // several times per tick.
        function onAnimationDurationChanged() {
            root._reseedFromInherited();
        }
        function onAnimationEasingCurveChanged() {
            root._reseedFromInherited();
        }

        target: PlacementContext.settings
    }
    /// Invalidate the cached inheritance walk, and re-seed the working
    /// controls from it for every timing field this card does not directly
    /// own. Without the re-seed, a card following the Global values keeps the
    /// pre-change ones in currentDuration / currentEasingCurve, and the next
    /// edit the user makes persists those stale values while the italic
    /// "Current:" line beside them reads the new ones.
    ///
    /// Overrides are per field, so "owns an override" is decided per field
    /// too: a card that pins only the duration still has to track Global
    /// curve changes. Only a card owning BOTH fields short-circuits before
    /// the walk, because Global cannot reach any of its controls. The overlay of the
    /// card's own stored fields reads `_primaryRaw`, already in hand, so the
    /// cost stays one chain walk with no file open on THIS side. resolvedProfile
    /// itself reads a per-ancestor override file first and consults the
    /// registry only where no user file exists, which is what keeps the walk
    /// honest immediately after a mutation.
    function _reseedFromInherited() {
        root._inheritRev = root._inheritRev + 1;
        if (root._ownsCurveOverride && root._ownsDurationOverride)
            return;
        const r = root._inheritResolved;
        // Own fields win over the fresh inherited values, exactly like the
        // resolver's deeper-wins overlay.
        const effective = Object.assign({}, r, root._primaryRaw);
        root._applyEffective(effective, r.curve);
    }

    readonly property var _inheritResolved: {
        _inheritRev;
        // Coerce to {} when the Q_INVOKABLE returns undefined / null
        // (mid-warmup, malformed path) so downstream `r.curve` /
        // `r.duration` reads don't throw and the bindings fall back
        // cleanly to the curve / duration defaults below.
        return root.shaders.resolvedProfile(root.eventPath) || ({});
    }
    // True only for event paths the daemon's overlay service actually
    // consumes as a shader-leg surface. Gates the shader picker, the
    // inline param editor, and the inheritance "Shader: X" banner so
    // a user can't pick a shader on an unsupported path (e.g. the
    // "All Panel Events" parent or `panel.slideIn`) and silently
    // persist a dead override that the daemon resolver would shadow
    // any user-intended setting with via deeper-leaf-wins overlay.
    // The list of the supported paths is PhosphorEngineRuntime/AnimationShaderSupportedPaths.h.
    // On the card ROOT, not in the editor: the card reaches the controller
    // and hands the answer down as `shaderLegSupported`, which keeps the editor
    // reusable by hosts with no event path (GlobalTimingDefaultsCard).
    readonly property bool _shaderLegSupported: root.shaders.supportsShaderLeg(root.eventPath)
    // Number of shader overrides on paths strictly DEEPER than this card's
    // eventPath. Only meaningful for parent-node cards: a stale leaf
    // override (e.g. `popup.layoutPicker.show = "dissolve"` set in
    // a previous session) silently wins the deeper-leaf-overlay merge in
    // `ShaderProfileTree::resolve` and shadows the parent's value at
    // runtime. Surfaced via the warning banner below with a one-click
    // "Clear shadowing children" button. Refreshed on any
    // shaderProfileChanged signal. See `onShaderProfileChanged` in the
    // `target: root.shaders` Connections block below.
    property int _shadowingChildrenCount: 0
    /// How many events below this one kept parameter values authored against a
    /// pack this card no longer resolves. Assigned by refreshShaderFromTree
    /// from one group call, like the shadowing count above it.
    property int _staleParamChildrenCount: 0
    /// Whether THIS event's own parameter values are the orphaned kind, which
    /// is what the row's ownership caption needs to say so rather than calling
    /// them "settings of its own".
    property bool _shaderParamsStale: false
    /// The parameter map this event plays because an ancestor stores it, as
    /// `{ path, label, parameters }`, or empty. Assigned by refreshShaderFromTree
    /// from `inheritedShaderParameters`, so the preset row can say that the event
    /// does not play its preset as saved (workspace#132).
    property var _inheritedShaderParams: ({})
    /// The parameter values of the nearest event above this one that stores
    /// some. Unlike the map above, also while this event stores its own.
    property var _aboveShaderParams: ({})
    // Bumped on every `shaderEffectsChanged` so any binding that reads
    // a shader-registry Q_INVOKABLE (`availableShaderEffects()`,
    // `shaderParameters()`, etc.) can become reactive to registry
    // mutations by mentioning this revision tick. The Q_INVOKABLE return
    // values are not observed by QML's binding engine. Without a
    // tracked dependency on this tick, the bindings would evaluate once
    // and stick at the initial (often empty, mid-warmup) result.
    property int _shaderRegistryRev: 0
    // True when at least one mirror path's STORED state differs from the
    // primary's. The card reads `eventPath` alone, so a mirror that was given
    // its own value in advanced mode is invisible here, and the next edit on
    // this card silently replaces it (every write goes through the group
    // writers). Surfaced by the divergence banner below so the user knows the
    // overwrite is coming before they make it. Always false for the
    // no-mirrors cards, which is every card outside the simple page.
    property bool _mirrorsDiverged: false
    /// How many events hold a value that differs from another: every mirror
    /// whose stored state differs from the primary, plus the primary itself.
    /// Zero when nothing diverges. This counts the events the banner's "set
    /// differently" clause names, which is NOT the same set the next edit
    /// rewrites: both group writers loop _writePaths, so a converging edit
    /// lands on every mirror including the ones already in step. The banner
    /// therefore reports this for the divergence and _writePaths.length for
    /// the reach of the next write. Using one number for both clauses
    /// under-reported the write the moment a card declared two or more
    /// mirrors and only one of them diverged.
    property int _divergentPathCount: 0

    // ── Inheritance summary (italic "Current: …" line when inheriting) ──
    function inheritSummaryText() {
        var r = root._inheritResolved;
        var curve = r.curve || CurvePresets.defaultEasingCurve;
        var dur = r.duration !== undefined ? r.duration : CurvePresets.defaultDurationMs;
        if (typeof curve === "string" && curve.indexOf("spring:") === 0) {
            const s = CurvePresets.parseSpring(curve);
            return PlacementI18n.i18n("Spring · ω=%1 · ζ=%2", s.omega.toFixed(1), s.zeta.toFixed(2));
        }
        return PlacementI18n.i18nc("curve, then duration in milliseconds", "%1 · %2 ms", CurvePresets.curveDisplayName(curve), Math.round(dur));
    }

    /// The isolation root governing this event's SHADER resolution, or "" when
    /// the pack inherits normally.
    ///
    /// The parent chain below is the TIMING story and is always true: ProfileTree
    /// isolates nothing. The shader resolver does isolate. It cuts the chain at
    /// this root and substitutes an empty baseline, so on a `shell.*` event the
    /// two axes genuinely disagree about what is inherited, and a card that shows
    /// only the chain states something false about the pack. Asked of C++ rather
    /// than derived from a path prefix here, which is what ShaderProfileTree.h
    /// asks callers to do so a second copy cannot drift from the resolver.
    readonly property string _shaderIsolationRoot: root.shaders.shaderIsolationRoot(root.eventPath)

    function parentChainText() {
        // Labels, not raw dotted paths: this text is read by the user.
        var chain = root.shaders.parentChainLabels(root.eventPath);
        // Drop chain[0] (self). Show only ancestors as "window ← global"
        if (chain.length <= 1)
            return "";

        return chain.slice(1).join(" ← ");
    }

    // ── Timing read / writes ────────────────────────────────────────
    // Split by axis like the shader block below: the bodies live in
    // AnimationEventCardTimingIo. These forwarders keep every call site
    // (handlers, bindings and the QML-contract scrape) reading `root._foo(...)`.
    function _applyEffective() {
        return timingIo._applyEffective.apply(timingIo, arguments);
    }
    function commitDurationOverride() {
        return timingIo.commitDurationOverride.apply(timingIo, arguments);
    }
    function commitCurveOverride() {
        return timingIo.commitCurveOverride.apply(timingIo, arguments);
    }

    // Never read by name. See the `_shaderIo` note below.
    readonly property AnimationEventCardTimingIo _timingIo: AnimationEventCardTimingIo {
        id: timingIo

        card: root
    }

    // ── Shader read / parameter writes ──────────────────────────────
    // The bodies live in AnimationEventCardShaderIo, one axis per sibling like
    // the timing block above. These forwarders keep every `root._foo(...)` call
    // site reading exactly as before, the QML-contract scrape included.
    // `arguments` forwarding rather than named parameters so a signature
    // change needs no edit here.
    function _writeShaderParam() {
        return shaderIo._writeShaderParam.apply(shaderIo, arguments);
    }
    function _writeAllShaderParams() {
        return shaderIo._writeAllShaderParams.apply(shaderIo, arguments);
    }
    function _groupIsAtPackDefaults() {
        return shaderIo._groupIsAtPackDefaults.apply(shaderIo, arguments);
    }
    function _sameParamValues() {
        return shaderIo._sameParamValues.apply(shaderIo, arguments);
    }
    function refreshShaderFromTree() {
        return shaderIo.refreshShaderFromTree.apply(shaderIo, arguments);
    }

    // Never read by name. The forwarders above go through the `shaderIo` id.
    // The property exists to give the object an owner so it lives as long as
    // the card, exactly like `_writers` below.
    readonly property AnimationEventCardShaderIo _shaderIo: AnimationEventCardShaderIo {
        id: shaderIo

        card: root
    }

    // ── Group writers ───────────────────────────────────────────────
    // The bodies live in AnimationEventCardWriters, beside the timing and
    // shader siblings above. These forwarders keep every `root._foo(...)` call
    // site (handlers, bindings and the QML-contract scrape) reading exactly
    // as before. `arguments` forwarding rather than named parameters so a
    // signature change needs no edit here.
    function _setShaderOverrideOnAll() {
        return writers._setShaderOverrideOnAll.apply(writers, arguments);
    }

    function _setShaderParamsOnAll() {
        return writers._setShaderParamsOnAll.apply(writers, arguments);
    }
    function _setShaderParamOnAll() {
        return writers._setShaderParamOnAll.apply(writers, arguments);
    }
    function _setShaderPresetOnAll() {
        return writers._setShaderPresetOnAll.apply(writers, arguments);
    }
    function _setOverrideMerged() {
        return writers._setOverrideMerged.apply(writers, arguments);
    }
    function _anyWritePathSupportsShaderLeg() {
        return writers._anyWritePathSupportsShaderLeg.apply(writers, arguments);
    }
    function _clearShaderOverrideOnAll() {
        return writers._clearShaderOverrideOnAll.apply(writers, arguments);
    }
    function _clearOverrideOnAll() {
        return writers._clearOverrideOnAll.apply(writers, arguments);
    }
    function _clearFieldOnAll() {
        return writers._clearFieldOnAll.apply(writers, arguments);
    }
    function _clearFieldsOnAll() {
        return writers._clearFieldsOnAll.apply(writers, arguments);
    }
    function _clearStaleParamDescendantsOnAll() {
        return writers._clearStaleParamDescendantsOnAll.apply(writers, arguments);
    }
    function _clearShaderOverrideDescendantsOnAll() {
        return writers._clearShaderOverrideDescendantsOnAll.apply(writers, arguments);
    }
    function _allWritePathsHold() {
        return writers._allWritePathsHold.apply(writers, arguments);
    }
    function _refreshMirrorDivergence() {
        return writers._refreshMirrorDivergence.apply(writers, arguments);
    }

    // Never read by name. The forwarders above go through the `writers` id.
    // The property exists to give the object an owner so it lives as long as
    // the card. Deleting it as "unused" takes every group writer with it.
    readonly property AnimationEventCardWriters _writers: AnimationEventCardWriters {
        id: writers

        card: root
    }

    /// The user deleted a preset. An event that only follows the preset of an event above stores nothing: "None" in its
    /// own map would stop each later preset from above.
    function dropDeletedPreset(presetId: string): void {
        writers._dropPresetOnOwners(presetId);
    }

    /// Clears both shader and timing overrides for every path in this card's
    /// write group, returning the event to inheritance.
    function resetOverrides(): void {
        if (root._anyWritePathSupportsShaderLeg())
            root._clearShaderOverrideOnAll();
        root._clearOverrideOnAll();
    }

    /// Refreshes the card's derived override flags and working controls from
    /// the profile trees.
    function refreshFromTree() {
        var raw = root.shaders.rawProfile(root.eventPath);
        // Every caller that can MOVE the timing chain bumps _inheritRev before
        // calling (the three timing group writers and onOverrideChanged), so
        // the cached walk is current here and a second C++ chain walk would be
        // redundant. The callers that do not bump cannot move it:
        // Component.onCompleted runs before the binding has ever evaluated, and
        // the shader-side ones (onShaderProfileChanged and the three shader
        // group writers' finally blocks) move the shader tree, which the timing
        // chain does not read. Any NEW caller that can move the chain MUST bump
        // before calling.
        var resolved = root._inheritResolved;
        var hasRaw = raw && Object.keys(raw).length > 0;
        // `overrideEnabled` reflects ANY direct override at this path: timing
        // curve, duration, shader pack, shader parameters, or a shader PRESET.
        // Without the shader half, the card would report pure inheritance while
        // a shader override was actively firing on every event (timing override
        // clear, shader override still set). Reading rawShaderProfile here keeps
        // the override banners and Reset button honest about every axis.
        //
        // There are THREE shader axes, not two. The preset one was added
        // later and reads as its own stored state, so a test that covers
        // only effectId and parameters misses a preset-only override. Any
        // FOURTH axis has to be added here too. rawShaderProfile returns {}
        // when there's no direct override at this path; any non-empty map
        // indicates a direct override, mirroring rawProfile above.
        // Engaged-empty effectId is the "explicitly disabled" sentinel
        // (writes an inheritance-blocking override at this path; see
        // AnimationsPageController::setShaderOverride). `overrideEnabled` stays
        // false for that state because the user disabled the shader rather than
        // configuring one; `_storesShaderOverride` still exposes the Reset
        // button and empty-state revert link.
        var rawShader = root.shaders.rawShaderProfile(root.eventPath);
        // Boolean-coerce every short-circuit result. The `&&` chain
        // returns the first falsy operand (which can be `null` or
        // `undefined`, NOT `false`), and QML's typed `bool` property
        // setter rejects `undefined` with "Cannot assign [undefined] to
        // bool". Wrap each predicate in Boolean() so the assignment
        // always lands a real true/false.
        var hasShaderEffect = Boolean(rawShader && typeof rawShader.effectId === "string" && rawShader.effectId.length > 0);
        var hasShaderParams = Boolean(rawShader && rawShader.parameters && Object.keys(rawShader.parameters).length > 0);
        // The preset axis counts too, and it is a THIRD axis rather than a
        // variant of the other two. `setShaderPresetOnPaths` deliberately stores
        // a profile whose only engaged field is the preset (exactly what picking
        // a preset on an event that inherits its pack produces), and that
        // override changes what renders. Without this `overrideEnabled` read
        // false and the banner claimed pure inheritance while a preset was
        // actively tuning the event, leaving this test disagreeing with
        // `_storesShaderOverride`, which already counted it.
        var hasShaderPreset = Boolean(rawShader && typeof rawShader.presetId === "string" && rawShader.presetId.length > 0);
        var hasShader = hasShaderEffect || hasShaderParams || hasShaderPreset;
        // Stored once; the three ownership tests at the top of this file derive
        // from it. Feeds the editor's ownership caption and the revert
        // affordance's gate.
        root._primaryRawShader = rawShader || ({});
        // The remove control writes the whole group, so its label is answered
        // for the whole group. One controller call rather than a loop: the
        // shader tree is not memoized, so a per-path query would rebuild it
        // once per write path inside a refresh that runs at drag rate.
        root._anyWritePathOwnsShaderPack = root.shaders.anyPathOwnsShaderPack(root._writePaths);
        root.overrideEnabled = root.shaders.hasOverride(root.eventPath) || hasShader;
        // Effective values feed the controls. With no direct override the
        // controls preview the resolved profile from the parent chain.
        // Overrides are per field, so a direct override decides only the
        // fields it actually holds, and the resolved chain fills the rest.
        // A curve-only override (a duration revert, or a curve edit on a
        // path with no prior override) must NOT reset the Duration slider
        // to the library default while the caption beside it says the
        // duration is inherited.
        var effective = hasRaw ? Object.assign({}, resolved, raw) : resolved;
        // The resolved curve still travels as the explicit fallback: the
        // merge above fills a missing raw curve from `resolved`, but a raw
        // curve that is present-yet-empty would survive the merge, and
        // _applyEffective's non-empty check then needs somewhere to fall.
        root._applyEffective(effective, resolved.curve);
        // The stored profile this card's own captions read, taken from the
        // `raw` read at the top of this function rather than repeated.
        root._primaryRaw = raw || ({});
        root._refreshMirrorDivergence();
    }

    // Per-axis commits. Each writes ONLY the field the user edited, so the
    // other field keeps inheriting. currentDuration / currentCurveString are
    // seeded from the RESOLVED (inherited) profile whenever this card owns no
    // override on that field, so committing the untouched axis would pin a
    // copy of the Global value here as a direct override: this event would
    // then silently stop tracking later Global changes on a field the user
    // never edited. That was exactly the old commitOverride's bug in advanced
    // mode (a Duration drag pinned the curve and vice versa); simple mode had
    // already carved the curve out, and the per-axis split extends the same
    // rule to both fields in both modes. The controller strips any `name`
    // field on the way in.
    // Two emitters pass an empty path, and both mean "reload everything":
    // `shaderProfileChanged` on a full-tree reload, and `overrideChanged` from
    // the controller's `revertPending`, which cannot say which paths a
    // whole-config reload moved. Ordinary edits carry precise per-path signals
    // instead.
    function _pathAffectsThisCard(path) {
        if (path === "")
            return true;

        // Mirrors are included even though the card never READS them: the
        // divergence banner's state depends on their stored values, so an
        // edit landing on a mirror alone (the same event's own card on the
        // advanced page) has to re-run this card's refresh or the banner goes
        // stale. Refreshing costs a re-read of the unchanged primary.
        // "global" is the tree ROOT, and ProfilePaths::parentPath maps every
        // category root to it as a bare literal, so a startsWith(path + ".")
        // test never matches it. Every other ancestor IS spelled as a dotted
        // prefix, so the loop below covers them; the root is the only gap.
        // The case this closes is a `global.json` override FILE (a motion-set
        // import writes one, and a Discard / Reset / scoped revert emits
        // overrideChanged("global") for it). Edits to the Global CARD are a
        // different path. That writes ISettings, handled by the Connections
        // block above.
        if (path === "global")
            return true;

        const paths = root._writePaths;
        for (var i = 0; i < paths.length; ++i) {
            if (path === paths[i] || paths[i].startsWith(path + "."))
                return true;
        }
        return false;
    }

    /// Removes the edits that this event plays from the event that stores them.
    /// Only that one is written, not the group of this event: its other
    /// descendants follow too.
    function revertInheritedShaderParams(): void {
        const source = root._inheritedShaderParams.path || "";
        if (source.length > 0)
            root.shaders.setShaderParametersOnPaths([source], ({}));
    }

    /// The user picked a pack, or "None" with an empty @p id.
    function pickShader(id: string): void {
        var sid = id || "";
        // The no-op guards below test EVERY write path, not
        // just the primary: with mirrorPaths set, the primary
        // can already hold the picked value while a mirror
        // still carries a divergent one, and returning early
        // on the primary alone would leave the group split.
        if (root._allWritePathsHold(sid))
            return;

        // "None" picks the engaged-empty inheritance-blocking
        // sentinel. Otherwise this is one of two different things
        // wearing one signal, and they must not write the same
        // parameter map.
        //
        // A SWITCH to a different pack drops the previous pack's
        // parameters, because parameter ids are per-pack and the
        // old map means nothing to the new one. That is the
        // long-standing behavior and it is correct.
        //
        // A PROMOTION (picking the pack this event is already
        // showing, to own it rather than inherit it) must keep
        // them. Passing an empty map here silently deleted the
        // parameters the user had just tuned, because the guard
        // above cannot short-circuit a promotion: after a
        // params-only write the event holds no `effectId` at all,
        // and `allPathsHoldShaderEffect` treats an absent id as
        // equal to nothing, sentinel included. So the write went
        // ahead and `setShaderOverrideOnPaths` rebuilt the profile
        // from the id alone.
        //
        // What is carried is what this event STORES, never
        // `currentShaderParams`. That one is the RESOLVED map, so
        // on an event that owns nothing it holds the ancestor's
        // values, and carrying it would pin a frozen copy of them
        // onto an event that had tuned nothing. That severs the same
        // cascade this handler exists to preserve. Reading the
        // stored map instead answers both cases with one test:
        // empty means there is nothing of this event's own to
        // keep, so an empty map goes down and
        // `setShaderOverrideOnPaths` leaves `parameters` unset,
        // which keeps the ancestor's values resolving.
        const ownParams = (root._primaryRawShader && root._primaryRawShader.parameters) || ({});
        const keepParams = sid.length > 0 && sid === root.currentShaderEffectId && Object.keys(ownParams).length > 0;
        root._setShaderOverrideOnAll(sid, keepParams ? ownParams : ({}));
    }

    /// The user reset the parameters. @p defaults has the values of the pack.
    function resetShaderParams(defaults: var): void {
        // Same batch path as randomize: one
        // setShaderParametersOnPaths carrying every param at its
        // default.
        //
        // Except when the reset would change nothing a user can
        // see. On an event that owns no parameters of its own,
        // whose ancestors left theirs at the pack defaults too,
        // writing those defaults creates a params-only override
        // that renders identically and silently stops the event
        // following later parameter edits from its ancestor. There
        // is nothing to reset, so nothing is written.
        //
        // Deliberately here and NOT in `_writeAllShaderParams`:
        // randomize shares that writer, and on an inheriting event
        // creating ownership is exactly what randomize is for. A
        // guard in the shared writer would make it a silent no-op.
        //
        // The comparison reads the tree, NOT `currentShaderParams`.
        // The editor of a card assigns the default map to it
        // BEFORE emitting this signal. So comparing against it
        // would compare `defaults` with itself, come back true
        // every time, and collapse this guard into "the event owns
        // no parameters". Reset would then be a silent no-op on
        // every inheriting event, including the one case that must
        // still write: an ancestor whose parameters are tuned away
        // from the pack defaults.
        //
        // The refresh is not optional either, for the same staging
        // reason: returning without it leaves the parameter rows
        // showing values that no longer describe anything stored.
        const resolvedNow = root.shaders.resolvedShaderProfile(root.eventPath);
        const resolvedParams = (resolvedNow && resolvedNow.parameters) || ({});
        // Asked of the whole GROUP, because the write below is a
        // group write. Parameters reach a resolve only from a stored
        // override (the built-in per-event default contributes an
        // effectId and nothing else), so a path inheriting nothing
        // resolves an EMPTY map while its rows already render the
        // pack's own defaults. `_groupIsAtPackDefaults` overlays
        // what each path resolves onto the defaults and compares
        // that, which answers the question actually being asked and
        // stays right for a partial ancestor map, where comparing
        // the stored map directly is wrong in both directions.
        // With a preset engaged the baseline is the PRESET, which is
        // what the rows are showing. So reset means "drop my deltas",
        // not "write the pack defaults". Writing the defaults would
        // pin every parameter over a preset that stays selected, and
        // the guard below would not even let that happen on an event
        // carrying a preset and no deltas: it is preset-blind, reads
        // both maps as empty, and returns early, so reset was a silent
        // no-op while the rows visibly showed the preset's values.
        // The RESOLVED preset id, not the event's own: the rows display
        // the resolved one, and an event that inherits a preset and owns
        // nothing has an empty own id, so testing that let it fall into
        // the preset-blind branch below and hit exactly the defect this
        // comment describes. Writing an empty own map is right for the
        // inherited case too, because an empty map keeps the inherited
        // preset resolving. The sibling hosts already test the resolved
        // id (OverlayShaderAssignmentCard's `_editPresetId`,
        // DecorationSurfaceCard's `_presetIds`).
        if (root.currentShaderPresetId.length > 0) {
            root._writeAllShaderParams(root.currentShaderEffectId, ({}));
            return;
        }
        if (root._groupIsAtPackDefaults(defaults)) {
            root.refreshShaderFromTree();
            return;
        }
        root._writeAllShaderParams(root.currentShaderEffectId, defaults);
    }

    Component.onCompleted: {
        // Name whatever _validMirrorPaths dropped. The drop itself is the
        // guard. It keeps a rejected mirror out of every writer and out of the
        // divergence check, so the banner cannot latch on a path no edit could
        // ever converge. This turns the remaining silence into a one-line
        // console message naming the dropped path.
        //
        // Derived from the SET DIFFERENCE against _validMirrorPaths rather than
        // by re-running isValidEventPath here. Re-deciding would make this a
        // second, independent copy of the keep rule, so any future change to
        // what _validMirrorPaths keeps would leave the warning describing a
        // drop that did not happen (or staying silent about one that did).
        const declared = root.mirrorPaths || [];
        const kept = root._validMirrorPaths;
        for (var i = 0; i < declared.length; ++i) {
            if (kept.indexOf(declared[i]) === -1)
                console.warn("AnimationEventCard(" + root.eventPath + "): mirrorPaths entry '" + declared[i] + "' was not accepted as an event path; it has been dropped and will receive no writes");
        }
        refreshFromTree();
        refreshShaderFromTree();
    }

    Connections {
        function onOverrideChanged(path) {
            // _pathAffectsThisCard treats path === "" as "tree fully
            // reloaded" broadcast and returns true unconditionally, so
            // a single check covers both per-path filtering and the
            // global-broadcast carve-out.
            if (root._committing || !root._pathAffectsThisCard(path))
                return;

            // The signal is per-path but the resolved profile depends on
            // the entire ancestor chain, so any change at-or-above this
            // path can shift the inheritance banner. Bump the revision
            // tick FIRST so _inheritResolved is already current when
            // refreshFromTree reads it.
            root._inheritRev++;
            root.refreshFromTree();
        }

        function onShaderProfileChanged(path) {
            // Empty-string path is the controller's "tree fully reloaded"
            // broadcast. set/clear/clearDescendants all route through
            // `Settings::setShaderProfileTree` which the controller
            // relays as a single path-agnostic emit (see
            // `animationspagecontroller.cpp`: `Q_EMIT
            // shaderProfileChanged(QString())`). _pathAffectsThisCard
            // treats "" as the broadcast sentinel and returns true so
            // every card refreshes for it; per-path emits still get
            // the prefix filter.
            if (root._committingShader || !root._pathAffectsThisCard(path))
                return;

            root.refreshShaderFromTree();
            // `overrideEnabled` reflects whether either a timing OR a shader
            // override exists at this path, so a shader-only change must
            // refresh it too. Without this, clearing the shader on a path with
            // no timing override leaves the Reset button visible and banners
            // stale until something else triggers refreshFromTree.
            root.refreshFromTree();
        }

        function onShaderEffectsChanged() {
            // One tick invalidates every Q_INVOKABLE-derived shader binding
            // on this card (picker's `_effects`, param editor's `_paramSchema`).
            root._shaderRegistryRev++;
        }

        target: root.shaders
    }
}
