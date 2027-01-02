// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

import QtQuick
import org.phosphor.placementsettings

/**
 * @brief The card's side of a group write: the re-entrancy latch and the
 *        refresh that follows.
 *
 * The write POLICY itself now lives in C++, as the `*OnPaths` group-write
 * Q_INVOKABLEs on AnimationsPageController (see the "Group writes" block in
 * animationspagecontroller.h). The per-field merge rules were the same
 * drop-versus-substitute semantics `rawProfile` already implements, and keeping
 * them in two languages meant two places to hold in step. The settings mirror
 * and the library validator drifting apart is exactly the class of bug that
 * motivated the move.
 *
 * What is left here is genuinely the card's: while its own write is in flight,
 * the card must ignore the signals that write emits (`_committing` /
 * `_committingShader`), and afterwards it must refresh once. Neither means
 * anything C++-side. Every WRITER below is therefore the same shape (latch,
 * one controller call, unlatch and refresh), and each still exists separately
 * so `mirrorPaths` cannot be bypassed by a future call site reaching a per-path
 * mutator directly. The shape is not identical across all of them: the timing
 * writers refresh once and bump `_inheritRev`, while the shader writers refresh
 * BOTH axes, because a shader write can change what the timing side inherits.
 *
 * The queries at the end of the file carry neither latch nor refresh, because
 * none of them moves anything in the STORE for a signal to report.
 * `_anyWritePathSupportsShaderLeg` and `_allWritePathsHold` are pure reads.
 * `_refreshMirrorDivergence` is not, because it assigns the card's
 * `_mirrorsDiverged` and `_divergentPathCount`. But what it writes is view
 * state the card owns, so it needs no latch either.
 *
 * The try/finally is not decoration. QML has no RAII, and a throw inside a
 * write (a Q_INVOKABLE argument conversion, or the controller resolving
 * undefined during a page teardown) would otherwise leave the latch TRUE for
 * the rest of the session: `onOverrideChanged` would early-return forever, so
 * the card would stop tracking Discard, profile switches and external edits
 * while still writing on every slider tick, and the list's Loaders latch built
 * and never unload, so it is never reconstructed to recover. The refresh is in
 * the `finally` for the same reason: every signal the write emitted was
 * deliberately swallowed on the promise that one refresh follows it.
 */
QtObject {
    id: writers

    /// The AnimationEventCard these writers belong to.
    required property var card

    // ── Timing group writes ─────────────────────────────────────────
    /// Merge `profile` into every write path's stored override.
    ///
    /// `curveFromCommit` is a curve the user actually edited, so it travels to
    /// every path. Pass `undefined` whenever the user did not edit the curve (a
    /// duration commit, or simple mode where no curve control exists): each
    /// path then keeps its own, so a path that owns one has it preserved and a
    /// path that inherits stays inheriting. The card must not decide a curve on
    /// the user's behalf. `undefined` arrives C++-side as an invalid QVariant,
    /// which is how that distinction survives the call. Spell it explicitly:
    /// OMITTING the argument is not the same thing, it raises
    /// `Error: Insufficient arguments` and the write never happens.
    function _setOverrideMerged(profile, curveFromCommit) {
        card._committing = true;
        try {
            // Return whether the write landed (>= 0), like every sibling writer
            // here. -1 means the controller REFUSED and nothing was attempted,
            // which is the one thing the card's latch should stop re-issuing; a
            // partial failure toasts on its own and reports the count that did
            // land, so the user can keep trying.
            return card.shaders.setOverrideMergedOnPaths(card._writePaths, profile, curveFromCommit) >= 0;
        } finally {
            card._committing = false;
            card._inheritRev++;
            card.refreshFromTree();
        }
    }

    /// Return ONE timing field (`"curve"` or `"duration"`) to inheritance on
    /// every write path, leaving the other field and the motion-set fields put.
    ///
    /// False when the controller returned -1: the call was refused (an async
    /// discard is in flight) or some write failed, and it toasted the reason.
    /// A caller that shows its own feedback must honor it rather than report a
    /// revert that did not happen.
    function _clearFieldOnAll(field) {
        card._committing = true;
        try {
            return card.shaders.clearFieldOnPaths(card._writePaths, field) >= 0;
        } finally {
            card._committing = false;
            card._inheritRev++;
            card.refreshFromTree();
        }
    }

    /// The same for more than one field, in one write. It takes each field of a profile, also those of an animation set.
    function _clearFieldsOnAll(fields) {
        card._committing = true;
        try {
            return card.shaders.clearFieldsOnPaths(card._writePaths, fields) >= 0;
        } finally {
            card._committing = false;
            card._inheritRev++;
            card.refreshFromTree();
        }
    }

    /// Remove the override on every write path outright, in ONE controller
    /// call rather than clearOverride in a loop: the batch entry point removes
    /// every entry in a single tree write and emits one dirty signal for the
    /// net flip.
    ///
    /// The controller's count is never negative in practice (a -1 means it had
    /// no settings object, i.e. a wiring bug), so this reads as "did the call
    /// run", not "did it clear something". A clear that found nothing to clear
    /// returns 0 and is still a success.
    function _clearOverrideOnAll() {
        card._committing = true;
        try {
            return card.shaders.clearOverridesUnder(card._writePaths) >= 0;
        } finally {
            card._committing = false;
            card._inheritRev++;
            card.refreshFromTree();
        }
    }

    // ── Shader group writes ─────────────────────────────────────────
    // These refresh BOTH trees: a shader write moves the shader tree, and the
    // timing refresh is what re-derives the card's `overrideEnabled` flag,
    // which reports either axis.
    /// Set the shader override on every write path that can host a shader leg.
    /// Reached from the PICKER, not from the param sliders: choosing a pack is
    /// the one action that should stamp an id. The sliders go through
    /// `_setShaderParamsOnAll` below, which is what leaves an inheriting
    /// event's pack alone. The controller still applies the whole group to one
    /// tree read and one write.
    ///
    /// False only when the controller rejected the effect id itself
    /// (over-length, NUL-bearing, path-separator, or naming no installed pack).
    /// That is a caller bug rather than something the user did, and it warns
    /// rather than toasting.
    function _setShaderOverrideOnAll(effectId, params) {
        card._committingShader = true;
        try {
            return card.shaders.setShaderOverrideOnPaths(card._writePaths, effectId, params) >= 0;
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    /// Set the shader PARAMETERS on every write path, leaving each path's pack
    /// exactly as stored.
    ///
    /// The param sliders use this rather than the setter above, and the
    /// difference matters on a leaf that inherits its pack: the setter stamps
    /// the id it is handed, which for an inheriting leaf is the id it inherited,
    /// so one slider nudge used to pin the parent's pack as a direct override.
    /// The leaf then stopped following the parent, and the parent's card raised
    /// a "descendant shadows this parent" warning whose clear action deleted the
    /// tweak that had just been made.
    function _setShaderParamsOnAll(params) {
        card._committingShader = true;
        try {
            return card.shaders.setShaderParametersOnPaths(card._writePaths, params) >= 0;
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    /// Merge ONE parameter into every write path's stored map, leaving each
    /// path's pack, preset and other parameters as stored.
    ///
    /// What the sliders use. `_setShaderParamsOnAll` above replaces the whole map,
    /// which is what a Reset or a Randomize wants (each stages a complete map on
    /// purpose). It is a hazard for a single-value edit, because the map a slider
    /// has to hand over is the one the card is DISPLAYING. That holds stored values
    /// only because `currentShaderParams` comes from a tree walk-up that never
    /// consults the preset registry. Bind it to the effective map instead, or move
    /// the flatten into that walk-up the way the daemon side already does, and one
    /// nudge would pin every value the preset supplies as this event's own.
    function _setShaderParamOnAll(paramId, value) {
        card._committingShader = true;
        try {
            return card.shaders.setShaderParameterOnPaths(card._writePaths, paramId, value) >= 0;
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    /// Point every write path at @p presetId, leaving each path's pack and its
    /// own parameter edits alone.
    ///
    /// An empty @p presetId means "no preset here", and which of its two readings
    /// applies is decided HERE rather than in the controller, because only the card
    /// knows whether the preset it is showing is this event's own or inherited: the
    /// combo is fed the RESOLVED id. On an event that stores none of its own, None
    /// has to BLOCK what the ancestor supplies, or it is a dead control. The write
    /// would clear a reference the path does not have, and the refresh would
    /// re-resolve the ancestor's and snap the combo back with no feedback.
    function _setShaderPresetOnAll(presetId) {
        card._committingShader = true;
        const blockInherited = presetId.length === 0 && card._primaryPresetId.length === 0 && card.currentShaderPresetId.length > 0;
        try {
            return card.shaders.setShaderPresetOnPaths(card._writePaths, presetId, blockInherited) >= 0;
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    /// Remove the preset from each write path that stores @p presetId itself. The other paths stay as they are.
    function _dropPresetOnOwners(presetId) {
        const owners = card._writePaths.filter(path => card.shaders.rawShaderProfile(path).presetId === presetId);
        if (owners.length === 0)
            return;
        card._committingShader = true;
        try {
            card.shaders.setShaderPresetOnPaths(owners, "", false);
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    /// Clear the shader override on every write path, returning the event to
    /// inheritance. Distinct from writing the engaged-empty sentinel, which is
    /// an explicit "None" that BLOCKS inheritance. That is the picker's job,
    /// not the Reset button's.
    /// The controller's count is never negative here, so this reads as "did the
    /// call run". A clear with nothing to clear returns 0 and is a success.
    function _clearShaderOverrideOnAll() {
        card._committingShader = true;
        try {
            return card.shaders.clearShaderOverrideOnPaths(card._writePaths) >= 0;
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    /// Clear the shader overrides BELOW every write path. Returns the number
    /// cleared, which is never negative.
    /// Discard the orphaned parameter overrides below every write path.
    ///
    /// Returns the controller's count verbatim, the
    /// same way `_clearShaderOverrideDescendantsOnAll` below does. The caller
    /// is a banner action, not a drag, so there is no latch to arm.
    function _clearStaleParamDescendantsOnAll() {
        card._committingShader = true;
        try {
            return card.shaders.clearStaleParamDescendantsOnPaths(card._writePaths);
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    function _clearShaderOverrideDescendantsOnAll() {
        card._committingShader = true;
        try {
            return card.shaders.clearShaderOverrideDescendantsOnPaths(card._writePaths);
        } finally {
            card._committingShader = false;
            card.refreshShaderFromTree();
            card.refreshFromTree();
        }
    }

    // ── Group queries ───────────────────────────────────────────────
    // No latch and no refresh: none of these moves anything in the STORE. The
    // first two are pure reads; `_refreshMirrorDivergence` at the end assigns
    // two of the card's own view properties, which is why the group is not
    // called read-only.
    /// True when ANY write path takes a shader leg. Gating a group mutation on
    /// the primary alone would skip a mirror that does support one, whose
    /// shader override would then survive a reset and show as a divergence
    /// no control could clear.
    function _anyWritePathSupportsShaderLeg() {
        return card.shaders.anyPathSupportsShaderLeg(card._writePaths);
    }

    /// True iff every write path already carries `effectId` as its DIRECT
    /// shader override (the empty string being the engaged-empty sentinel,
    /// which is distinct from "no override at all").
    function _allWritePathsHold(effectId) {
        return card.shaders.allPathsHoldShaderEffect(card._writePaths, effectId);
    }

    /// Recompute `_mirrorsDiverged` and `_divergentPathCount`. Called from
    /// refreshFromTree (which every shader-side refresh chains into), so it
    /// tracks every signal that can move either tree.
    ///
    /// The curve is compared only outside simple mode, because simple mode has
    /// no curve control at all: no edit there could converge a divergent mirror
    /// curve, and counting it would latch the banner ON permanently over an
    /// axis nothing on the card can clear.
    function _refreshMirrorDivergence() {
        const count = card.shaders.divergentPathCount(card.eventPath, card._validMirrorPaths, !card.simpleTiming);
        card._mirrorsDiverged = count > 0;
        card._divergentPathCount = count;
    }
}
