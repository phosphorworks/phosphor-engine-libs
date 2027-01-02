// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphortileengine_export.h"
#include <PhosphorEngine/PerScreenKeys.h>
#include <PhosphorLayoutApi/EdgeGaps.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTiles/AutotileConstants.h>
#include <PhosphorEngine/EngineTypes.h>
#include <PhosphorTiles/SingleWindowAspect.h>
#include <PhosphorTiles/TilingState.h>
#include <QHash>
#include <QString>
#include <QVariantMap>
#include <functional>
#include <optional>

namespace PhosphorTiles {
class TilingAlgorithm;
}

namespace PhosphorTileEngine {

namespace PerScreenKeys = PhosphorEngine::PerScreenKeys;

class AutotileEngine;

/**
 * @brief Resolves per-screen configuration overrides for autotiling
 *
 * PerScreenConfigResolver manages per-screen autotile overrides (gaps,
 * algorithm, split ratio, master count, etc.) and resolves effective values
 * by falling back to the global AutotileConfig when no override exists.
 *
 * Uses a back-pointer to AutotileEngine for access to global config, algorithm
 * registry, and tiling state. Declared as a friend class in AutotileEngine.
 *
 * @see AutotileEngine for the owning engine
 * @see AutotileConfig for global configuration
 */
class PHOSPHORTILEENGINE_EXPORT PerScreenConfigResolver
{
public:
    explicit PerScreenConfigResolver(AutotileEngine* engine);

    // ═══════════════════════════════════════════════════════════════════════════
    // Per-screen override storage
    // ═══════════════════════════════════════════════════════════════════════════

    /**
     * @brief Apply per-screen configuration overrides
     *
     * Merges per-screen autotile settings into the PhosphorTiles::TilingState for a screen.
     * Overrides take precedence over global config for that screen.
     *
     * @param screenId Screen to configure
     * @param overrides Key-value map of autotile settings
     */
    void applyPerScreenConfig(const QString& screenId, const QVariantMap& overrides);

    /**
     * @brief Clear per-screen configuration overrides
     *
     * Removes all overrides for the screen and gives the values of the algorithm
     * to its PhosphorTiles::TilingState.
     *
     * @param screenId Screen to clear overrides for
     */
    void clearPerScreenConfig(const QString& screenId);

    /**
     * @brief Get currently applied per-screen overrides for comparison
     */
    QVariantMap perScreenOverrides(const QString& screenId) const;

    /**
     * @brief Check if a screen has a per-screen override for a specific key
     */
    bool hasPerScreenOverride(const QString& screenId, const QString& key) const;

    /**
     * @brief Update a single per-screen override value in-place
     *
     * Used by shortcut handlers to write a runtime-adjusted value (e.g. split
     * ratio, master count) back into the stored override map. The next
     * applyPerScreenConfig replaces the map. The value itself stays, because the
     * state is marked as tuned.
     */
    void updatePerScreenOverride(const QString& screenId, const QString& key, const QVariant& value);

    /**
     * @brief Drop the overrides of a screen in memory (autotile toggle-off, or a virtual screen that goes away).
     *
     * This is a teardown and not a change of the configuration: no state changes, and no retile runs. The states of
     * the other desktops keep their TuningSource, so a re-enable with the same overrides changes nothing in them.
     */
    void removeOverridesForScreen(const QString& screenId);

    /**
     * @brief Give the state of @p screenId in the current context the values of its algorithm and overrides.
     *
     * The desktops of a screen can run different algorithms, and an override can change while another desktop shows.
     * So each state is compared with its own TuningSource when its desktop comes into view. A state whose source is
     * the same keeps all that the user tuned. Call it only when the overrides are those of the current context.
     */
    void settleCurrentState(const QString& screenId);

    /// The source of the values that the current overrides of @p screenId give.
    PhosphorTiles::TuningSource tuningSource(const QString& screenId) const;

    /// Give @p source and its values to the new @p state.
    void seedState(PhosphorTiles::TilingState& state, const PhosphorTiles::TuningSource& source) const;

    /**
     * @brief removeOverridesForScreen for every stored id matching @p pred — the
     * whole-OUTPUT reap. The maps key on effective ("/vs:N") ids, so a
     * removed physical monitor needs a predicate sweep to reach its
     * virtual sub-screens' entries.
     */
    void removeOverridesMatching(const std::function<bool(const QString&)>& pred);

    /**
     * @brief Move the overrides of the screen @p oldId and its virtual screens to @p newId.
     *
     * The identifier flip of an output that stays connected (AutotileEngine::renameScreen). The states move with the
     * id.
     */
    void renameScreen(const QString& oldId, const QString& newId);

    /**
     * @brief Give the new global algorithm to every state that follows it, on every desktop.
     *
     * The TuningSource of a state tells whether it does. The overrides in memory do not: they are those of the
     * desktop in view, and a screen that is toggled off has none.
     */
    void applyGlobalAlgorithmChange();

    /**
     * @brief Inject a per-context (window-rule) gap-override provider.
     *
     * Returns a QVariantMap keyed by the same PerScreenKeys gap keys this
     * resolver already understands (InnerGap, OuterGap, OuterGap{Top,Bottom,
     * Left,Right}, UsePerSideOuterGap) for the screen's CURRENT context
     * (desktop / activity, resolved by the daemon closure). These take
     * precedence over the static per-screen overrides, matching the snapping
     * gap pipeline where a context-rule gap override is the highest-priority
     * layer. Engine library stays settings-agnostic (LGPL boundary): the daemon
     * adapts its LayoutRegistry::resolveContextGaps result into the map. Empty /
     * unset → no context override (the historical behavior).
     */
    using ContextGapProvider = std::function<QVariantMap(const QString& screenId)>;
    void setContextGapProvider(ContextGapProvider provider)
    {
        m_contextGapProvider = std::move(provider);
    }

    // ═══════════════════════════════════════════════════════════════════════════
    // Effective per-screen values (per-screen override → global fallback)
    // ═══════════════════════════════════════════════════════════════════════════

    int effectiveInnerGap(const QString& screenId) const;
    ::PhosphorLayout::EdgeGaps effectiveOuterGaps(const QString& screenId) const;
    struct EffectiveGaps
    {
        int inner = 0;
        ::PhosphorLayout::EdgeGaps outer;
    };
    /// Both gap keys from ONE context resolve. Prefer this over calling the two
    /// accessors above in sequence: each of those runs a full
    /// LayoutRegistry::resolveContextGaps through the context-gap provider, so
    /// the pair costs two resolves per screen per retile.
    EffectiveGaps effectiveGaps(const QString& screenId) const;
    bool effectiveSmartGaps(const QString& screenId) const;
    PhosphorTiles::AutotileSingleWindowAspect effectiveSingleWindowAspect(const QString& screenId) const;
    bool effectiveRespectMinimumSize(const QString& screenId) const;
    int effectiveMaxWindows(const QString& screenId) const;
    PhosphorTiles::AutotileOverflowBehavior effectiveOverflowBehavior(const QString& screenId) const;
    PhosphorTiles::AutotileInsertPosition effectiveInsertPosition(const QString& screenId) const;
    /// The per-screen custom-parameter override map (a SetAlgorithmParam rule the
    /// daemon injected), or an empty map when none. Layered over the global
    /// per-algorithm config by the engine; the daemon has already gated it on the
    /// screen's effective algorithm.
    QVariantMap effectiveCustomParamsOverride(const QString& screenId) const;
    qreal effectiveSplitRatioStep(const QString& screenId) const;
    QString effectiveAlgorithmId(const QString& screenId) const;
    PhosphorTiles::TilingAlgorithm* effectiveAlgorithm(const QString& screenId) const;

private:
    std::optional<QVariant> perScreenOverride(const QString& screenId, const QString& key) const;

    /// The overrides of @p screenId changed, and not only their copy in memory: settle its current context.
    void overridesChanged(const QString& screenId);

    /// Write the values of @p now into @p state where its source is another one, and drop what another algorithm
    /// left there.
    void settleState(const PhosphorEngine::PlacementStateKey& key, PhosphorTiles::TilingState& state,
                     const PhosphorTiles::TuningSource& now);

    /// The Algorithm id stored in @p map, or @p fallback when the key is absent
    /// OR stores an empty string. The empty case matters: effectiveAlgorithmId
    /// treats an empty stored id as "no override", so every other reader has to
    /// agree or the wipe fires on a change nobody else can see.
    static QString algorithmIdFromMap(const QVariantMap& map, const QString& fallback);

    /// The per-context (window-rule) gap map for @p screenId, or an empty map
    /// when no provider is wired. Resolving it runs a full
    /// LayoutRegistry::resolveContextGaps on the daemon side, so callers that
    /// need more than one key resolve it once and pass it to the *FromMap
    /// helpers below rather than calling this per key.
    QVariantMap contextGapMap(const QString& screenId) const;

    /// Clamped per-context override for a single gap key (InnerGap / OuterGap),
    /// or nullopt when @p ctx lacks the key.
    static std::optional<int> contextGapFromMap(const QVariantMap& ctx, QLatin1String key);

    /// The full inner / outer resolution against an ALREADY-resolved context
    /// map. The public accessors and effectiveGaps() are thin wrappers that
    /// differ only in how many times they resolve that map.
    int innerGapFromMap(const QString& screenId, const QVariantMap& ctx) const;
    ::PhosphorLayout::EdgeGaps outerGapsFromMap(const QString& screenId, const QVariantMap& ctx) const;

    /// Per-context outer-gap override resolved as one atomic layer (per-side
    /// honored only when UsePerSideOuterGap is set), mirroring the snapping
    /// pipeline. nullopt when the context layer carries no outer-gap info.
    std::optional<::PhosphorLayout::EdgeGaps> contextOuterGapsFromMap(const QVariantMap& ctx) const;

    /// The uniform outer-gap value the per-side resolution fills missing sides
    /// from: the context layer's uniform OuterGap, else the per-screen override,
    /// else the global config. Only a BASE for the missing sides — it skips the
    /// per-side layers that effectiveOuterGaps resolves on top of it.
    int outerGapBase(const QString& screenId, const QVariantMap& ctx) const;

    AutotileEngine* m_engine = nullptr;
    QHash<QString, QVariantMap> m_perScreenOverrides;
    ContextGapProvider m_contextGapProvider{};
};

} // namespace PhosphorTileEngine
