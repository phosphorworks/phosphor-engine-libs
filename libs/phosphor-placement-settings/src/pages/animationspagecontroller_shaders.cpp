// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// Shader-leg methods for AnimationsPageController:
//   * Available-shader enumeration (availableShaderEffects,
//     availableShaderEffectsForPath, shaderParameters,
//     supportsShaderLeg).
//   * User shader directory + shader-pack install
//     (userShaderDirectoryPath, installShaderPack).
//   * Per-event shader read + override (rawShaderProfile,
//     resolvedShaderProfile, inheritedShaderParameters, setShaderOverride, storeShaderOfSet, clearShaderOverride,
//     shaderOverrideDescendantCount, clearShaderOverrideDescendants,
//     shaderEffectUsages).
//
// All methods are members of PhosphorPlacementSettings::AnimationsPageController and use its
// private state. Same class as animationspagecontroller.cpp, separate
// translation unit, no API change.

#include "animationspagecontroller.h"
#include <PhosphorEngineRuntime/ConfigLogging.h>
#include "placementsettingsnamespace.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/AnimationShaderSupportedPaths.h>
#include <PhosphorEngineRuntime/ISettings.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorEngineRuntime/Utils.h>
#include "placementi18n.h"
#include "utils/animationfileutils.h"
#include "utils/packidutils.h"
#include "animations_controller_detail.h"
#include "services/shaderpackinstaller.h"

#include <QJsonObject>

// IMPORTANT: include via the project-local path (PhosphorAnimation/),
// not the system PhosphorAnimationShaders/ path. There are two copies
// of this header in the dependency graph (the project's local one
// and a system-installed companion), and unity-build batches multiple
// TUs into one, so mixing the two paths produces "redefinition of
// struct" errors. The sibling animationspagecontroller.cpp picks the
// same path.
#include <PhosphorAnimation/AnimationShaderRegistry.h>
#include <PhosphorAnimation/ProfilePaths.h>

#include <QDir>
#include <QJsonValue>
#include <QLoggingCategory>
#include <QStandardPaths>

#include <algorithm>

namespace PhosphorPlacementSettings {

// Bring the shared effect/parameter/profile→QVariantMap helpers from
// animations_controller_detail.h into scope so the call sites below stay
// unqualified. This matches the sibling main TU's using-declaration.
using namespace animations_controller_detail;

bool AnimationsPageController::supportsShaderLeg(const QString& path) const
{
    return eventPathSupportsShaderLeg(path);
}

QVariantList AnimationsPageController::availableShaderEffects() const
{
    QVariantList result;
    if (!m_shaderRegistry)
        return result;
    const auto effects = m_shaderRegistry->availableEffects();
    result.reserve(effects.size());
    for (const auto& effect : effects)
        result.append(effectToMap(effect));
    return result;
}

QVariantList AnimationsPageController::availableShaderEffectsForPath(const QString& path) const
{
    QVariantList result;
    if (!m_shaderRegistry)
        return result;

    const auto effects = m_shaderRegistry->availableEffects();
    result.reserve(effects.size());
    for (const auto& effect : effects) {
        // Only offer shaders whose contract matches this event's class. A
        // geometry-morph on an appearance leg, or a window shader on a desktop
        // switch, would silently no-op. Filtering (rather than dimming) keeps
        // each picker to one coherent set: appearance shaders on the Appearance
        // page, the morph shaders on Movement, the drag-physics packs on the
        // "Dragged" leaf, the two-texture packs on Virtual Desktops.
        if (!PhosphorAnimationShaders::shaderEffectAppliesToEventPath(effect, path)) {
            continue;
        }
        result.append(effectToMap(effect));
    }
    return result;
}

QVariantList AnimationsPageController::shaderParameters(const QString& effectId) const
{
    if (!m_shaderRegistry || effectId.isEmpty() || !m_shaderRegistry->hasEffect(effectId))
        return {};
    const auto effect = m_shaderRegistry->effect(effectId);
    QVariantList result;
    result.reserve(effect.parameters.size());
    for (const auto& p : effect.parameters)
        result.append(parameterInfoToMap(p));
    return result;
}

QVariantList AnimationsPageController::shaderParametersForPath(const QString& effectId, const QString& path) const
{
    const QLatin1String fade("fade");
    QVariantList result = shaderParameters(effectId);
    if (effectId != fade || PhosphorAnimation::ProfilePaths::defaultShaderEffectIdForPath(path) != fade)
        return result;
    for (QVariant& entry : result) {
        QVariantMap parameter = entry.toMap();
        if (parameter.value(QLatin1String("id")) == QLatin1String("scaleAmount")) {
            parameter.insert(QStringLiteral("default"), surfaceScaleDepth(path));
            entry = parameter;
        }
    }
    return result;
}

QString AnimationsPageController::userShaderDirectoryPath() const
{
    // cleanPath normalizes away any stray double-slash from a future
    // ConfigDefaults::userAnimationsSubdir() refactor that forgets to
    // strip the leading `/`. Passing a `//<app>/animations`
    // path to QDir on some setups surfaces as
    // confusing "directory not found" downstream.
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return QDir::cleanPath(base + ConfigDefaults::userAnimationsSubdir());
}

bool AnimationsPageController::installShaderPack(const QString& sourceUrl)
{
    // All validation + copy lives in the shared ShaderPackInstaller
    // helper (src/services/shaderpackinstaller.{h,cpp}). The snapping-
    // shaders page uses the same primitive; the security-sensitive
    // bits (symlink rejection, metadata.json verification, rollback)
    // only need an audit in one place.
    const auto result = ShaderPackInstaller::install(sourceUrl, userShaderDirectoryPath());
    if (result != ShaderPackInstaller::Result::Success) {
        const QString message = ShaderPackInstaller::errorMessage(result);
        qCWarning(lcConfig) << "installShaderPack:" << message << "— source:" << sourceUrl;
        // Surface the reason to the user via the chrome's toast. The
        // QML drop handler shows a generic InlineMessage, but the actual
        // error (DestinationExists, MissingMetadata, PackTooLarge…) is
        // useful diagnostic context that would otherwise be lost to
        // journalctl.
        Q_EMIT toastRequested(message);
        return false;
    }
    // The registry's filewatcher rescans on its own. No explicit poke is
    // needed. If a poke is ever required, emit `shaderEffectsChanged`
    // here.
    return true;
}

QVariantMap AnimationsPageController::rawShaderProfile(const QString& path) const
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings || path.isEmpty())
        return {};
    const ShaderProfileTree& tree = shaderTree();
    if (!tree.hasOverride(path))
        return {};
    return shaderProfileToMap(tree.directOverride(path));
}

QVariantMap AnimationsPageController::allRawShaderProfiles() const
{
    using namespace PhosphorAnimationShaders;
    QVariantMap out;
    if (!m_settings)
        return out;
    // One tree fetch for every path, which is the whole point of this overload
    // existing beside rawShaderProfile().
    const ShaderProfileTree& tree = shaderTree();
    const QStringList paths = tree.overriddenPaths();
    for (const QString& path : paths)
        out.insert(path, shaderProfileToMap(tree.directOverride(path)));
    return out;
}

QVariantMap AnimationsPageController::resolvedShaderProfile(const QString& path) const
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings || path.isEmpty())
        return {};
    const ShaderProfileTree& tree = shaderTree();
    // resolveShaderWithDefault (not bare resolve) so the built-in per-event
    // default (window-morph for the window geometry events) shows as the current
    // value for an unset event. A user override (incl. an explicit "None")
    // still wins; the default is computed, never persisted.
    ShaderProfile resolved = resolveShaderWithDefault(tree, path);
    // Runtime-truth mirror of the compositor's applicability gate, routed
    // through the
    // same canonical predicate. A persisted effect that provably cannot
    // drive this event (a stale pre-split geometry pack on the drag leaf, a
    // hand-edited class mismatch) is refused at runtime, so displaying it
    // as "current" would advertise an animation that never plays, and the
    // class-filtered picker could not even show it as a selectable entry.
    // Blank only the VIEW: the persisted override is untouched and the
    // user's next pick overwrites it. An id the registry doesn't know
    // passes through, so a user pack that is still scanning doesn't flash
    // to "None" mid-warmup.
    const QString effectId = resolved.effectiveEffectId();
    if (!effectId.isEmpty() && m_shaderRegistry && m_shaderRegistry->hasEffect(effectId)
        && !shaderEffectAppliesToEventPath(m_shaderRegistry->effect(effectId), path)) {
        resolved.effectId.reset();
    }
    return shaderProfileToMap(resolved);
}

QVariantMap AnimationsPageController::inheritedShaderParameters(const QString& path) const
{
    if (!m_settings || !isValidEventPath(path))
        return {};
    // An engaged map of the path's own, even an empty one, replaces every
    // ancestor's map in `ShaderProfile::overlay`, so nothing is inherited.
    const PhosphorAnimationShaders::ShaderProfileTree& tree = shaderTree();
    if (tree.hasOverride(path) && tree.directOverride(path).parameters.has_value())
        return {};
    // The baseline of the tree has no path, so no reset of an event can remove its values.
    const QVariantMap above = ancestorShaderParameters(path);
    return above.value(QLatin1String("path")).toString().isEmpty() ? QVariantMap() : above;
}

QVariantMap AnimationsPageController::ancestorShaderParameters(const QString& path) const
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings || !isValidEventPath(path))
        return {};
    // A leaf that resolves in isolation takes only its own override.
    if (shaderPathResolvesInIsolation(path))
        return {};
    const ShaderProfileTree& tree = shaderTree();
    // The walk of `ShaderProfileTree::resolve`, nearest first: the nearest
    // ancestor with an engaged map is the last one the overlay applies. The
    // walk stops at the isolation root, above which nothing reaches the path.
    const QString isolationRoot = shaderPathIsolationRoot(path);
    if (path == isolationRoot)
        return {};
    QString cursor = PhosphorAnimation::ProfilePaths::parentPath(path);
    while (!cursor.isEmpty()) {
        if (tree.hasOverride(cursor)) {
            const ShaderProfile stored = tree.directOverride(cursor);
            if (stored.parameters.has_value()) {
                if (stored.parameters->isEmpty())
                    return {};
                return {{QStringLiteral("path"), cursor},
                        {QStringLiteral("label"), eventLabel(cursor)},
                        {QStringLiteral("parameters"), *stored.parameters}};
            }
        }
        if (cursor == isolationRoot)
            return {};
        cursor = PhosphorAnimation::ProfilePaths::parentPath(cursor);
    }
    const ShaderProfile baseline = tree.baseline();
    if (!isolationRoot.isEmpty() || !baseline.parameters.has_value() || baseline.parameters->isEmpty())
        return {};
    return {{QStringLiteral("path"), QString()},
            {QStringLiteral("label"), QString()},
            {QStringLiteral("parameters"), *baseline.parameters}};
}

QVariantMap AnimationsPageController::parametersFromAncestor(const QString& path) const
{
    return ancestorShaderParameters(path).value(QLatin1String("parameters")).toMap();
}

bool AnimationsPageController::playsSameParameters(const QString& path, const QVariantMap& left,
                                                   const QVariantMap& right) const
{
    // A parameter that a map does not have plays the value of the preset, and the default of the pack without one.
    // This controller does not know the values of a preset, so with a preset only equal maps play the same.
    const QVariantMap resolved = resolvedShaderProfile(path);
    const QString effectId = resolved.value(QLatin1String("effectId")).toString();
    const QVariantList declared = shaderParametersForPath(effectId, path);
    if (declared.isEmpty() || !resolved.value(QLatin1String("presetId")).toString().isEmpty())
        return QJsonValue::fromVariant(left) == QJsonValue::fromVariant(right);
    return std::ranges::all_of(declared, [&](const QVariant& entry) {
        const QVariantMap parameter = entry.toMap();
        const QString id = parameter.value(QLatin1String("id")).toString();
        const QVariant fallback = parameter.value(QLatin1String("default"));
        // As JSON, because a slider writes a double where the file has an integer.
        return QJsonValue::fromVariant(left.value(id, fallback)) == QJsonValue::fromVariant(right.value(id, fallback));
    });
}

bool AnimationsPageController::playsSame(const QString& path, const QString& other) const
{
    using PhosphorAnimation::Profile;
    const bool general = other == PhosphorAnimation::ProfilePaths::Global;
    const QVariantMap timing = resolvedProfile(path);
    const QVariantMap otherTiming = general ? generalTiming() : resolvedProfile(other);
    const auto same = [&](const char* field) {
        return timing.value(QLatin1String(field)).toInt() == otherTiming.value(QLatin1String(field)).toInt();
    };
    const QString curve = timing.value(QLatin1String(Profile::JsonFieldCurve)).toString();
    if (curve != otherTiming.value(QLatin1String(Profile::JsonFieldCurve)).toString())
        return false;
    // A spring has no duration, and the delay is only for windows that move one by one.
    if (!curve.startsWith(QLatin1String("spring:")) && !same(Profile::JsonFieldDuration))
        return false;
    if (!same(Profile::JsonFieldMinDistance) || !same(Profile::JsonFieldSequenceMode))
        return false;
    if (timing.value(QLatin1String(Profile::JsonFieldSequenceMode)).toInt() != 0
        && !same(Profile::JsonFieldStaggerInterval)) {
        return false;
    }
    if (!supportsShaderLeg(path))
        return true;
    const QVariantMap shader = resolvedShaderProfile(path);
    const QVariantMap otherShader = !general && supportsShaderLeg(other) ? resolvedShaderProfile(other) : QVariantMap();
    const QString effectId = shader.value(QLatin1String("effectId")).toString();
    if (effectId != otherShader.value(QLatin1String("effectId")).toString())
        return false;
    return effectId.isEmpty()
        || (shader.value(QLatin1String("presetId")).toString()
                == otherShader.value(QLatin1String("presetId")).toString()
            && playsSameParameters(path, shader.value(QLatin1String("parameters")).toMap(),
                                   otherShader.value(QLatin1String("parameters")).toMap()));
}

QStringList AnimationsPageController::stockSuppressedEvents() const
{
    using namespace PhosphorAnimationShaders;
    QStringList owned;
    if (!m_settings || !m_settings->animationsEnabled()) {
        return owned;
    }
    const ShaderProfileTree& tree = shaderTree();
    // Mirrors the compositor's packOwnsEvent gate (syncStockEffectSuppression
    // in the compositor plugin): tree-resolved effectId non-empty AND the pack
    // applies to the event's contract class. One deliberate divergence: an
    // effectId the registry does not know yet (a user pack still scanning at
    // startup) counts as owned here. resolvedShaderProfile grants unknown
    // ids the same warm-up grace, and flashing the conflict chip for a pack
    // that will suppress once scanned would be a false alarm.
    const auto packOwns = [this, &tree](const QString& path) {
        const ShaderProfile resolved = resolveShaderWithDefault(tree, path);
        const QString effectId = resolved.effectiveEffectId();
        if (effectId.isEmpty()) {
            return false;
        }
        if (m_shaderRegistry && m_shaderRegistry->hasEffect(effectId)) {
            const AnimationShaderEffect eff = m_shaderRegistry->effect(effectId);
            if (!eff.isValid() || !shaderEffectAppliesToEventPath(eff, path)) {
                return false;
            }
        }
        return true;
    };
    if (packOwns(PhosphorAnimation::ProfilePaths::WindowMinimize)) {
        owned.append(PhosphorAnimation::ProfilePaths::WindowMinimize);
    }
    // The stock maximize effect is unloaded when a pack owns EITHER placement
    // node (the compositor gate is the same disjunction), because the unload
    // is global and a window that maximizes on placeIn restores on placeOut.
    // Both are therefore reported as suppressed together: a rule scoped to
    // either has no stock effect left to conflict with.
    if (packOwns(PhosphorAnimation::ProfilePaths::WindowPlaceIn)
        || packOwns(PhosphorAnimation::ProfilePaths::WindowPlaceOut)) {
        owned.append(PhosphorAnimation::ProfilePaths::WindowPlaceIn);
        owned.append(PhosphorAnimation::ProfilePaths::WindowPlaceOut);
    }
    return owned;
}

/// Both boundary checks on an effect id, shared by `setShaderOverride` and the
/// group writer `setShaderOverrideOnPaths`.
///
/// Shared because the group writer is now the ONLY path QML uses: when it was
/// written to apply the whole group to one tree read, it stopped going through
/// `setShaderOverride` and silently inherited neither gate, so an over-length,
/// NUL-bearing or unknown id reached the persisted tree through the shipped
/// event card. An id is per-call rather than per-path, so one check covers a
/// whole group.
bool AnimationsPageController::acceptableShaderEffectId(const QString& effectId, QLatin1String context) const
{
    // Cheap sanity check BEFORE the registry-membership gate below. That gate
    // is skipped during the "registry not yet populated" startup window, so
    // without this a caller could smuggle a NUL byte, a path separator, or a
    // multi-KB string into the shader-profile tree where it would surface much
    // later as a corrupt resolve. 256 chars is well above any legitimate effect
    // id length and well below the cost of letting garbage through.
    if (!isWellFormedPackId(effectId)) {
        qCWarning(lcConfig) << context
                            << ": rejecting effectId with illegal length/character; size=" << effectId.size();
        return false;
    }

    // Reject unknown effect ids at the boundary. Without this, a typo from QML
    // silently writes garbage into the shader-profile tree, and the daemon's
    // lookup at runtime returns nothing with no settings-side diagnostic (the
    // failure mode is "no shader applied, no error").
    //
    // The `effectIds().isEmpty()` guard avoids tripping the gate when the
    // registry hasn't yet scanned XDG dirs (asynchronous on some setups, and
    // unit tests construct an empty registry on purpose). We cannot distinguish
    // "id is unknown" from "registry not yet populated" without a separate
    // readiness signal.
    //
    // The engaged-empty "None" sentinel is exempt: it is a real stored value
    // that blocks inheritance, not an effect the registry has to know.
    if (!effectId.isEmpty() && m_shaderRegistry && !m_shaderRegistry->effectIds().isEmpty()
        && !m_shaderRegistry->hasEffect(effectId)) {
        qCWarning(lcConfig) << context << ": unknown effectId" << effectId << ", ignoring assignment";
        return false;
    }
    return true;
}

bool AnimationsPageController::setShaderOverride(const QString& path, const QString& effectId,
                                                 const QVariantMap& parameters)
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings || path.isEmpty())
        return false;

    if (!acceptableShaderEffectId(effectId, QLatin1String("setShaderOverride"))) {
        return false;
    }

    // Reject writes on paths the daemon's overlay service doesn't
    // consume as a shader-leg surface. Defense in depth: the QML UI
    // gates the picker via `supportsShaderLeg`, but a Q_INVOKABLE is
    // callable from anywhere (future scripts, tests, deserialization
    // shims) and a stale tree entry on an unsupported path silently
    // shadows the user-intended parent override at runtime via the
    // resolver's deeper-leaf-wins overlay merge.
    if (!eventPathSupportsShaderLeg(path)) {
        qCWarning(lcConfig) << "setShaderOverride: path" << path
                            << "is not in shaderSupportedEventPaths(), ignoring (no daemon-side surface consumes it)";
        return false;
    }

    // Empty effectId writes an ENGAGED-EMPTY override at this path:
    // `ShaderProfile::effectId = std::optional<QString>("")`. This is
    // the "explicit no effect" sentinel. `ShaderProfile::overlay`
    // treats it as a real value that wins over a parent's effectId,
    // so inheritance from an ancestor (e.g. `popup` → "dissolve") is
    // BLOCKED at this path and every descendant resolves to no shader.
    // Parameters PASSED ALONGSIDE an empty effectId are preserved on
    // the disable sentinel. Callers that need to clear them entirely
    // should pass `parameters = {}` (the default). This lets a future
    // re-enable inherit the previous tuning rather than starting over.
    //
    // This is intentionally distinct from `clearShaderOverride`, which
    // removes the override entry entirely so resolution falls through
    // to the parent. Without this distinction, an
    // AnimationEventCard's "Override OFF" toggle on `popup`
    // (cleared override) cannot stop the parent's dissolve from
    // cascading down to every popup event. That is exactly the user-reported
    // "I disabled all popups but dissolve still plays" bug. The
    // engaged-empty profile gives the UI a way to express "disable
    // shader at this path AND every descendant that doesn't override".
    if (effectId.isEmpty()) {
        ShaderProfile disabledProfile;
        disabledProfile.effectId = QString();
        if (!parameters.isEmpty())
            disabledProfile.parameters = parameters;
        ShaderProfileTree tree = shaderTree();
        // Compare-and-skip relies on `ShaderProfile::operator==` being
        // engaged-state-sensitive (forwards to `std::optional::operator==`,
        // which treats `nullopt` and `optional(empty)` as DISTINCT).
        // `disabledProfile` round-trips through toJson/fromJson without
        // changing engaged-state, so a disk-loaded disable sentinel for an
        // unchanged path short-circuits here. The construction above only
        // engages `disabledProfile.parameters` when the incoming map was
        // non-empty, so the on-disk round-trip form is always a match.
        if (tree.directOverride(path) == disabledProfile)
            return true;
        tree.setOverride(path, disabledProfile);
        m_settings->setShaderProfileTree(tree);
        // pendingChangesChanged is emitted by the shaderProfileTreeChanged
        // handler (the sole emitter for tree edits); dirtiness is value-based.
        return true;
    }

    // Standard pattern: write through Settings::setShaderProfileTree.
    // The shaderProfileTreeJson Q_PROPERTY emits NOTIFY, the
    // SettingsSession meta-object loop catches it. No per-edit
    // notify here, no snapshot, no custom dirty plumbing.
    ShaderProfile profile;
    profile.effectId = effectId;
    if (!parameters.isEmpty())
        profile.parameters = parameters;

    ShaderProfileTree tree = shaderTree();
    // Carry the preset reference across a PROMOTION of the same pack, exactly as the
    // group writer does (setShaderOverrideOnPaths) and the overlay writer does. This
    // builds a fresh profile, so without it a motion set applying the pack it already
    // resolved to dropped the preset; a genuine pack SWITCH still drops it, because
    // presets are keyed by pack.
    const ShaderProfile stored = tree.directOverride(path);
    if (stored.effectId.has_value() && *stored.effectId == effectId)
        profile.presetId = stored.presetId;
    // Short-circuit when the tree is already at the requested state. This avoids
    // a same-tree write that would cycle through Settings + the boomerang
    // and fire a spurious pendingChangesChanged.
    if (tree.directOverride(path) == profile)
        return true;
    tree.setOverride(path, profile);
    m_settings->setShaderProfileTree(tree);
    // pendingChangesChanged is emitted by the shaderProfileTreeChanged handler.
    return true;
}

bool AnimationsPageController::storeShaderOfSet(const QString& path, const QVariantMap& shader)
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings || !eventPathSupportsShaderLeg(path))
        return false;
    const ShaderProfile profile = ShaderProfile::fromJson(QJsonObject::fromVariantMap(shader));
    ShaderProfileTree tree = shaderTree();
    if (tree.hasOverride(path) && tree.directOverride(path) == profile)
        return true;
    tree.setOverride(path, profile);
    m_settings->setShaderProfileTree(tree);
    // pendingChangesChanged is emitted by the shaderProfileTreeChanged handler.
    return true;
}

bool AnimationsPageController::clearShaderOverride(const QString& path)
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings || path.isEmpty())
        return false;
    ShaderProfileTree tree = shaderTree();
    if (!tree.hasOverride(path))
        return false;
    tree.clearOverride(path);
    m_settings->setShaderProfileTree(tree);
    // pendingChangesChanged is emitted by the shaderProfileTreeChanged handler.
    return true;
}

int AnimationsPageController::shaderOverrideDescendantCount(const QString& path) const
{
    if (!m_settings)
        return 0;
    return int(collectShaderOverrideDescendants(shaderTree(), path).size());
}

int AnimationsPageController::clearShaderOverrideDescendants(const QString& path)
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings)
        return 0;
    ShaderProfileTree tree = shaderTree();
    const QStringList toClear = collectShaderOverrideDescendants(tree, path);
    if (toClear.isEmpty())
        return 0;
    for (const QString& p : toClear)
        tree.clearOverride(p);
    m_settings->setShaderProfileTree(tree);
    // pendingChangesChanged is emitted by the shaderProfileTreeChanged handler.
    return int(toClear.size());
}

QVariantList AnimationsPageController::shaderEffectUsages(const QString& effectId) const
{
    using namespace PhosphorAnimationShaders;
    if (!m_settings || effectId.isEmpty())
        return {};
    const ShaderProfileTree& tree = shaderTree();
    const QStringList overridden = tree.overriddenPaths();
    QVariantList out;
    for (const QString& p : overridden) {
        const ShaderProfile profile = tree.directOverride(p);
        if (!profile.effectId || *profile.effectId != effectId)
            continue;
        QVariantMap entry;
        entry.insert(QStringLiteral("path"), p);
        entry.insert(QStringLiteral("label"), eventLabel(p));
        out.append(entry);
    }
    // Sort by label for deterministic UI order across runs. The tree's
    // `overriddenPaths()` returns the tree's insertion order, which IS stable
    // across runs (it is rebuilt from the persisted `overrides` JSON array), so
    // this sort is about the UI reading alphabetically rather than about
    // determinism.
    std::sort(out.begin(), out.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value(QLatin1String("label")).toString() < b.toMap().value(QLatin1String("label")).toString();
    });
    return out;
}

std::optional<PackFamily> AnimationsPageController::ruleFamily(const QString& type) const
{
    Q_UNUSED(type);
    return PackFamily::Animation;
}

std::optional<PackPlace> AnimationsPageController::ownPack(const QString& id, const QString& type) const
{
    Q_UNUSED(type);
    if (!m_shaderRegistry || !m_shaderRegistry->hasEffect(id)) {
        return std::nullopt;
    }
    const auto effect = m_shaderRegistry->effect(id);
    if (!effect.isUserEffect) {
        return std::nullopt;
    }
    return PackPlace{.name = effect.name.isEmpty() ? id : effect.name,
                     .folder = effect.sourceDir,
                     .userFolder = userShaderDirectoryPath(),
                     .searchPaths = m_shaderRegistry->searchPaths()};
}

bool AnimationsPageController::rescanForPack(const QString& id, const QString& type)
{
    Q_UNUSED(type);
    if (!m_shaderRegistry) {
        return false;
    }
    m_shaderRegistry->refresh();
    return m_shaderRegistry->hasEffect(id);
}

QList<PackUse> AnimationsPageController::packUses(const QString& id, const QString& type) const
{
    Q_UNUSED(type);
    QList<PackUse> uses;
    for (const QVariant& usage : shaderEffectUsages(id)) {
        uses.append(PackUse{.label = usage.toMap().value(QLatin1String("label")).toString()});
    }
    return uses;
}

void AnimationsPageController::dropPack(const QString& id, const QString& type)
{
    Q_UNUSED(type);
    for (const QVariant& usage : shaderEffectUsages(id)) {
        setShaderOverride(usage.toMap().value(QLatin1String("path")).toString(), QString(), {});
    }
}

} // namespace PhosphorPlacementSettings
