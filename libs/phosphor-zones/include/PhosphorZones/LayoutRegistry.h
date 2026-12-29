// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// LayoutRegistry is the single owner of layout storage, per-context
// assignments, quick slots, and the context resolve cascade. The
// implementation is split by concern across src/layoutregistry_*.cpp, and
// the member ordering here encodes which state each of those files owns.

#pragma once

#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/ContextResolveKey.h>
#include <PhosphorZones/IZoneLayoutRegistry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutSettingsStore.h>

#include <PhosphorRules/RuleEvaluator.h>
#include <PhosphorRules/RuleStore.h>

#include <QPointer>
#include <QHash>
#include <QJsonObject>
#include <QPair>
#include <QSet>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QUuid>
#include <chrono>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace PhosphorFsLoader {
class WatchedDirectorySet;
class WatchedFileSet;
} // namespace PhosphorFsLoader

namespace PhosphorZones {

class ScrollingTemplateStore;

/**
 * @brief Triple-axis key for the Combined-context batch API.
 *
 * Combined rules pin all three dimensions (screen + desktop + activity)
 * — the QPair-based keys used by the Activity / Desktop batch APIs can't
 * represent them. This struct + qHash overload below let
 * `combinedAssignments()` / `setAllCombinedAssignments()` round-trip
 * Combined rules without dropping any dimension. Pure-Activity, pure-
 * Desktop, and Monitor-only rules continue to use their dedicated
 * batches and stay invisible to this API.
 */
struct CombinedAssignmentKey
{
    QString screenId;
    int virtualDesktop = 0;
    QString activity;

    bool operator==(const CombinedAssignmentKey& other) const
    {
        return screenId == other.screenId && virtualDesktop == other.virtualDesktop && activity == other.activity;
    }
};

inline size_t qHash(const CombinedAssignmentKey& key, size_t seed = 0) noexcept
{
    return qHashMulti(seed, key.screenId, key.virtualDesktop, key.activity);
}

/**
 * @brief Manual zone-layout registry + per-context assignment store.
 *
 * Concrete counterpart to @ref IZoneLayoutRegistry - mirrors the
 * PhosphorTiles @c AlgorithmRegistry shape (interface for the provider
 * contract, one concrete class for everything else). Composition roots
 * construct one instance per process and inject it into every consumer;
 * there is no process-global singleton.
 *
 * Responsibilities:
 *   - In-memory catalog of @ref Layout instances (enumeration, add,
 *     remove, duplicate, active-layout selection - inherited from
 *     @ref IZoneLayoutRegistry).
 *   - Per-context @ref AssignmentEntry resolution keyed by
 *     (screenId, virtualDesktop, activity), with cascading fallback
 *     (narrower keys beat wider keys; base screen is the widest). The
 *     assignment authority is the injected
 *     @ref PhosphorRules::RuleStore — each per-context
 *     assignment is a context-only @c Rule and the cascade is the
 *     evaluator's descending-priority walk.
 *   - Numbered quick-layout shortcut slots (1..9), persisted to a
 *     @c quicklayouts.json sidecar beside the rule store's file.
 *   - Built-in layout templates (columns, rows, grid, priority, focus).
 *   - JSON-file persistence for layouts.
 */
class PHOSPHORZONES_EXPORT LayoutRegistry : public IZoneLayoutRegistry
{
    Q_OBJECT

    Q_PROPERTY(int layoutCount READ layoutCount NOTIFY layoutsChanged)
    // `activeLayout` Q_PROPERTY moved to IZoneLayoutRegistry alongside its
    // NOTIFY signal so the contract is visible to interface consumers.
    Q_PROPERTY(QString layoutDirectory READ layoutDirectory WRITE setLayoutDirectory NOTIFY layoutDirectoryChanged)

public:
    /**
     * @param ruleStore Borrowed unified Rule store. Required - asserted
     *                non-null. The store's @ref PhosphorRules::RuleSet
     *                is the single source of truth for every per-context
     *                assignment; the registry resolves @ref layoutForScreen /
     *                @ref assignmentEntryForScreen and the per-mode/snapping/
     *                tiling derivatives by building a windowless
     *                @ref PhosphorRules::WindowQuery and evaluating it
     *                through @ref PhosphorRules::RuleEvaluator. Mutators
     *                (@ref assignLayout etc.) translate to context-rule upserts
     *                via @c ContextRuleBridge and persist through the store.
     *                The caller owns the store and must outlive the registry.
     * @param layoutSubdirectory XDG-relative path used for layout JSON
     *                discovery (e.g. @c "phosphor-works/layouts"). The registry
     *                writes to
     *                @c QStandardPaths::writableLocation(GenericDataLocation)/\<subdir\>
     *                and reads the union of every @c GenericDataLocation
     *                entry containing that subdirectory, so system copies
     *                (in @c /usr/share/<subdir>) provide built-ins while
     *                the user-writable copy overrides them. Required -
     *                asserted non-empty. Quick-layout slots do NOT live here:
     *                they persist to a @c quicklayouts.json sibling of the
     *                rule store's file, so their location survives a later
     *                @ref setLayoutDirectory call.
     * @param parent Qt parent.
     *
     * @note Required post-construction call order. The constructor does NOT
     *       read the quick-layout sidecar — @ref loadAssignments must be
     *       called once after construction (and after @ref loadLayouts) for
     *       the numbered quick-layout slots to be populated; without it,
     *       @ref layoutForShortcut / @ref applyQuickLayout silently see empty
     *       slots. The per-context assignment cascade itself needs no such
     *       call: the injected @c ruleStore loads its rule set in its own
     *       constructor, so assignment resolution is live immediately.
     *       @ref loadAssignments additionally re-reads the shared rule store
     *       from disk, so composition roots also call it to pick up
     *       cross-process rule edits. Both the daemon and settings composition
     *       roots call @ref loadLayouts then @ref loadAssignments so quick
     *       slots and watcher hooks stay active. Editor roots that only edit
     *       layout files may skip @ref loadAssignments.
     */
    LayoutRegistry(PhosphorRules::RuleStore* ruleStore, QString layoutSubdirectory, QObject* parent = nullptr);
    ~LayoutRegistry() override;

    // ─── IZoneLayoutRegistry ──────────────────────────────────────────────

    int layoutCount() const override
    {
        return m_layouts.size();
    }
    QVector<Layout*> layouts() const override
    {
        return m_layouts;
    }
    Layout* layout(int index) const override;
    Layout* layoutById(const QUuid& id) const override;
    Layout* layoutByName(const QString& name) const override;

    Q_INVOKABLE void addLayout(Layout* layout) override;
    /// Write a new layout to its files, and only then add it. Null when a file
    /// was not written: the layout is gone then, and nothing changed. A layout
    /// without a name or zones gets no file, as in @ref saveLayout.
    [[nodiscard]] Layout* addSavedLayout(std::unique_ptr<Layout> layout);
    /// Change a layout with @p change, and write it. The files come first, from a
    /// copy, so @p change runs two times and must do the same each time. False
    /// when a file was not written, there is no such layout, or the changed one has no
    /// name or no zones. The layout is as it was then.
    [[nodiscard]] bool changeLayout(const QUuid& id, const std::function<void(Layout&)>& change);
    Q_INVOKABLE bool removeLayout(Layout* layout) override;
    Q_INVOKABLE bool removeLayoutById(const QUuid& id) override;
    /// Null when the files were not written.
    Q_INVOKABLE Layout* duplicateLayout(Layout* source) override;
    /// The same with a name for the copy.
    Layout* duplicateLayout(Layout* source, const QString& name);

    /// The literal suffix @ref duplicateLayout appends to the source layout's
    /// name. Public so callers that post-process a duplicate's name (e.g. a
    /// boundary clamp that must trim the base while keeping the suffix
    /// intact) reference the same string instead of duplicating the literal.
    static QString duplicateNameSuffix()
    {
        return QStringLiteral(" (Copy)");
    }

    Layout* activeLayout() const override
    {
        return m_activeLayout;
    }
    Q_INVOKABLE void setActiveLayout(Layout* layout) override;
    Q_INVOKABLE void setActiveLayoutById(const QUuid& id) override;

    // ─── Layout persistence (disk JSON) ───────────────────────────────────

    QString layoutDirectory() const
    {
        return m_layoutDirectory;
    }
    void setLayoutDirectory(const QString& directory);

    Q_INVOKABLE void loadLayouts();
    Q_INVOKABLE void saveLayouts();
    /// Write a layout that has changes. False when a file was not written: the
    /// files are as they were, and the layout keeps its changes for the next save.
    /// A layout without a name or zones gets no file, because no reader takes it.
    bool saveLayout(Layout* layout);
    /// Try a save again after @p interval when it failed because another program held the lock of a file, until it
    /// works or fails for another reason. Until then the layout keeps its changes, also through a reload, unless
    /// another program deletes its file. Such a try does not wait for the lock. Zero, the default, tries nothing by
    /// itself.
    void setRetryInterval(std::chrono::milliseconds interval);
    /// Try the saves and the moves in files that wait now, for example before the program ends. Returns false when one
    /// of them fails. A move that another program made itself since then applies twice, because the file does not say
    /// which numbers it has.
    bool savePending();

    /// Load a layout from @p filePath and add it to the registry.
    ///
    /// Returns the imported layout, so callers can name what was imported
    /// without guessing at registry order. Returns nullptr when the file is
    /// missing, unreadable, empty, not JSON, fails schema validation, or does
    /// not parse into a layout, or when the new files were not written. The
    /// reason is logged. Failures report through
    /// the return value rather than a signal because the D-Bus caller answers
    /// a user who is waiting on the result of a file picker, and every one of
    /// these branches used to be a silent early return.
    Q_INVOKABLE Layout* importLayout(const QString& filePath);
    /// The same for the content of the file. @p adjust changes the layout before
    /// it is written.
    Layout* importLayoutJson(QJsonObject json, const std::function<void(Layout&)>& adjust = {});

    /// The object in a JSON file, or why there is none. It refuses what is not a
    /// regular file and what is too large for a layout, because the user gives
    /// the path.
    static std::expected<QJsonObject, QString> readJsonFile(const QString& filePath);
    /// Write the file as a whole, or leave it as it was.
    [[nodiscard]] static bool writeJsonFile(const QString& filePath, const QJsonObject& json);

    /// Validate @p json against the bundled layout schema — the single gate
    /// every untrusted layout document passes before it reaches
    /// @c Layout::fromJson. Returns false when the document is not a
    /// well-formed layout, logging @p context (a file path, or a name for the
    /// ingress) followed by a per-error diagnostic.
    ///
    /// Static, and public so ingresses outside this library — the D-Bus layout
    /// surface — apply the identical gate the file ingresses do. Without it an
    /// out-of-range value (a zero-width zone, say) is accepted and persisted,
    /// then refused by this same schema on the next startup, and the layout
    /// disappears with no user-visible cause. The schema is compiled once
    /// process-wide and validation reads only it, so this holds no registry
    /// state and is safe to call from anywhere.
    static bool isLayoutJsonValid(const QJsonObject& json, const QString& context);

    /// Write @p layout to @p filePath as a standalone layout document.
    ///
    /// Returns false when the destination cannot be opened, written or
    /// committed. Failures report through the return value for the same
    /// file-picker reason as importLayout(). The write is atomic, so a failure
    /// leaves whatever was already at the destination untouched.
    Q_INVOKABLE bool exportLayout(Layout* layout, const QString& filePath);

    // ─── Assignment persistence (via config backend) ──────────────────────

    Q_INVOKABLE void loadAssignments();
    Q_INVOKABLE void saveAssignments();

    // ─── Default-layout resolution ────────────────────────────────────────

    /// Resolve the effective default layout. Returns, in order:
    ///   1. The layout whose id matches the default-id provider (if set
    ///      and non-empty).
    ///   2. The first registered layout (by @c defaultOrder).
    ///   3. nullptr if no layouts are registered.
    ///
    /// @note Snap-only fallback. Unlike @ref assignmentIdForScreen and
    /// @ref assignmentEntryForScreen - which on cascade-miss consult
    /// both the snap and autotile level-1 providers - this method only
    /// consults the snap provider, because @ref Layout has no autotile
    /// counterpart. Autotile-mode resolution is the autotile engine's
    /// job, driven by @ref assignmentIdForScreen returning an
    /// @c "autotile:<algo>" id from the level-1 cascade.
    Q_INVOKABLE Layout* defaultLayout() const override;

    /**
     * @brief Inject a callback that returns the user-configured default
     * layout id (or empty if unset).
     *
     * Used by composition roots that own a settings object the lib
     * doesn't know about. The registry invokes the callback on every
     * @ref defaultLayout call (no caching) so the callback can re-read
     * settings on each call. Pass an empty function to disable.
     */
    void setDefaultLayoutIdProvider(std::function<QString()> provider);

    /**
     * @brief Inject a callback that returns the user-configured default
     * autotile algorithm id (or empty if autotile is not the user's
     * active default).
     *
     * Symmetric to @ref setDefaultLayoutIdProvider, completing the
     * level-1 (global) tier of the assignment hierarchy:
     *   1. global default - snap layout id AND autotile algorithm id
     *   2. monitor-level assignment
     *   3. virtual-desktop-level assignment
     *
     * On cascade-miss, @ref assignmentIdForScreen and
     * @ref assignmentEntryForScreen consult the snap provider first,
     * then the autotile provider; the first non-empty return wins.
     * Providers are pass-throughs from the composition root's settings
     * layer - each is expected to return empty when its mode is
     * disabled in settings, which means "autotile-only" users see
     * autotile as the natural cascade fallback (snap provider returns
     * empty → autotile wins) without any mode-priority logic in the
     * composition root. @ref layoutForScreen ignores the autotile
     * provider (it returns a snap @ref Layout*, which has no autotile
     * counterpart) and falls back to @ref defaultLayout as before.
     *
     * Invoked on every cascade-miss with no caching, so providers can
     * re-read settings cheaply per call. Pass an empty function to
     * disable.
     *
     * Thread-safety: the provider is read on every cascade query and
     * swapped via this setter without synchronization; both must run
     * on the same thread (the LayoutRegistry's owner thread, typically
     * the main Qt thread). The same applies to
     * @ref setDefaultLayoutIdProvider.
     */
    void setDefaultAutotileAlgorithmProvider(std::function<QString()> provider);

    /**
     * @brief Inject a callback that returns the tiled-window count for a screen,
     * or std::nullopt when the context is not tiling (so a count
     * predicate stays inert there).
     *
     * The count is fed into the windowless WindowQuery built during
     * @ref resolveAssignmentEntry, letting a SetTilingAlgorithm rule match on
     * @c PhosphorEngineRules::MatchField::TiledWindowCount, for example to switch algorithm once a second
     * window opens. The value also participates in that resolver's cache key, so
     * a count change yields a distinct entry rather than a stale hit; the caller
     * (the daemon) re-resolves and re-applies the per-screen algorithm when the
     * count changes (on the engine's placementChanged).
     *
     * The provider is asked about the screen a public resolver was called
     * with, once per resolver call. A composite such as
     * @ref isContextActiveLayoutSuppressed runs up to two resolvers (it
     * returns early when the first finds an active layout) and so asks up to
     * twice. A virtual screen that falls back to its physical screen's
     * assignment keeps its own count on that retry, so the provider is never
     * asked about the physical id on the virtual screen's behalf. When it
     * answers nullopt for a connector name, that one reading asks again with
     * the connector's stable identifier, the form the tiling engines track.
     *
     * The (virtualDesktop, activity) parameters identify the resolution context,
     * and it can be a hidden one. The provider must answer with the count of
     * that context, never with the count of the desktop in view. A
     * virtualDesktop of 0 or an empty activity stands for the one in view.
     * Returning nullopt for an unknown context is valid (the predicate then
     * stays inert).
     *
     * Same threading contract as @ref setDefaultAutotileAlgorithmProvider.
     */
    void setTiledWindowCountProvider(
        std::function<std::optional<int>(const QString& screenId, int virtualDesktop, const QString& activity)>
            provider);

    /**
     * @brief Inject a callback that returns a screen's orientation token
     * ("portrait" / "landscape"), or std::nullopt when the geometry is unknown
     * (so an orientation predicate stays inert there).
     *
     * The token is stamped onto every windowless context WindowQuery this
     * registry builds (assignment, gap, lock, overlay, default-assignment,
     * osd, drag-selector, tiling-params, scrolling-params), so an orientation
     * rule can drive any context slot — for example a different
     * tiling algorithm on a rotated (portrait) monitor. Orientation derives from
     * screen geometry alone, independent of the resolved layout, so it carries no
     * recursion risk (unlike an active-layout query). The daemon wires this to
     * @c ScreenManager::screenGeometry. Consulted only while the
     * @ref setScreenPixelSizeProvider answer is unknown: a known size decides
     * the orientation itself (see @ref screenShape). Same threading contract as
     * @ref setTiledWindowCountProvider.
     */
    void setScreenOrientationProvider(std::function<std::optional<QString>(const QString& screenId)> provider);

    /**
     * @brief Inject a callback that reports the system color scheme
     * ("light" / "dark"), or std::nullopt when it is unknown (so a
     * color-scheme predicate stays inert).
     *
     * Session-wide, not per-screen — the scheme is one value for the whole
     * desktop, so the provider takes no arguments. The token is stamped onto
     * every windowless context WindowQuery this registry builds AND folded
     * into every cached resolver's key (see @ref contextCacheKeyToken): a
     * scheme flip is a non-rule-set input, exactly like a monitor rotation,
     * so key-based invalidation is what keeps cached verdicts honest across
     * it. Scheme derives from the application palette alone, independent of
     * the resolved layout, so it carries no recursion risk and is stamped in
     * the assignment cascade too. The daemon wires this to a palette read.
     * Same threading contract as @ref setScreenOrientationProvider.
     */
    void setColorSchemeProvider(std::function<std::optional<QString>()> provider);

    /**
     * @brief Inject a callback that returns a screen's size in DEVICE pixels
     * (its mode, as the display settings report it), or std::nullopt when the
     * size is unknown. A returned size with a non-positive width or height is
     * unknown too.
     *
     * Feeds @c Field::ScreenWidth, @c Field::ScreenHeight and
     * @c Field::ScreenAspectRatio on every windowless context query this
     * registry builds, and folds into every cached resolver's key (see
     * @ref ScreenShape), so one monitor can resolve a different layout at a
     * different resolution. A known size also decides the orientation (see
     * @ref screenShape). While the size is unknown a positive size or aspect
     * leaf is false, and every resolver refuses a rule that negates one.
     * Geometry-derived and layout-independent, so it carries no recursion
     * risk. The daemon wires it to the screen manager's pixel-size accessor.
     * Same threading contract as @ref setScreenOrientationProvider.
     */
    void setScreenPixelSizeProvider(std::function<std::optional<QSize>(const QString& screenId)> provider);

    /**
     * @brief Inject a callback that returns true when Snapping is the
     * user's preferred default mode (regardless of whether a default
     * snapping layout id is configured).
     *
     * Without this provider, @ref resolveDefaultAssignmentEntry can only
     * tell whether snap has a non-empty default *layout id*. When a user
     * has snapping enabled but never configured a global default layout
     * (a common, valid state - the user expects per-screen assignments
     * to drive everything), the @ref m_defaultLayoutIdProvider returns
     * empty and the cascade silently falls through to the autotile
     * branch - surfacing autotile content (e.g. "Tiling: Binary Split")
     * to a user who never wanted autotile.
     *
     * This provider lets the composition root express "snap mode is
     * preferred" independently of "snap has a default layout". When it
     * returns true, the resolver returns a Snapping entry with the
     * (possibly empty) snappingLayout from
     * @ref m_defaultLayoutIdProvider - `activeLayoutId()` then yields
     * empty, callers see "no assignment", and the OSD path correctly
     * suppresses rather than falling back to autotile.
     *
     * Optional. When unset, the resolver behaves as before
     * (snap-id-non-empty → snap; else autotile if available; else empty).
     * Same threading rules as the other two providers.
     */
    void setSnappingPreferredProvider(std::function<bool()> provider);

    /**
     * @brief Inject a callback that returns true when the user has opted to
     * suppress the synthesized level-1 default layout assignment globally.
     *
     * When the callback returns true, @ref resolveDefaultAssignmentEntry yields
     * a default-constructed (invalid) entry on cascade-miss instead of
     * synthesizing one from the snap / autotile / snapping-preferred providers —
     * i.e. a context with no explicit assignment gets NO active layout and no
     * engine activates until the user assigns one. This is the same effective
     * state as a system with every provider returning empty, so the daemon's
     * existing "empty entry ⇒ no default" handling covers it unchanged.
     *
     * The global baseline is overridable PER CONTEXT by a
     * `DefaultLayoutAssignment` rule (see @ref resolveContextDefaultAssignment):
     * a `false` rule suppresses a single context even when this provider is off,
     * a `true` rule forces the default through even when this provider is on.
     *
     * Optional. When unset, the resolver behaves as before (never suppresses).
     * Same threading rules as the other providers.
     */
    void setDefaultAssignmentSuppressedProvider(std::function<bool()> provider);

    /// True when the snapping-preferred provider is wired AND reports true — i.e.
    /// snapping is globally enabled (the consumer wires the provider to its
    /// global snapping-enabled setting). Mirrors the internal default-assignment
    /// branch's `m_snappingPreferredProvider && m_snappingPreferredProvider()`
    /// test, exposed so other engines can gate cross-engine coordination on the
    /// global snap toggle. When unset, returns false (no provider ⇒ not preferred).
    bool snappingPreferred() const;

    // ─── Session-only layout switches ─────────────────────────────────────
    //
    // A layout switch is an assignment write made while a LayoutSwitchScope
    // is alive: the next and previous cycle, a quick slot, the layout picker.
    // applyQuickLayout and the cycle open the scope themselves. Any other
    // caller that switches a layout on the user's behalf opens one around its
    // write. When the provider below returns true, a layout switch goes to an
    // in-memory session layer and not to the rule store. Nothing of that
    // layer is written to disk, so it is gone when the process ends.
    //
    // Resolution reads the session layer BEFORE the rule cascade. For a
    // context (screen, desktop, activity), the most specific session entry
    // wins: the exact tuple, then the desktop with any activity, then the
    // activity on any desktop, then the screen alone. Its engine mode always
    // applies, and each of its non-empty layout fields replaces the rule
    // result for that field. This is the same result a saved rule at the top
    // priority gives.
    //
    // A saved write drops each session entry on the same screen whose key
    // covers the written tuple, so a saved assignment is never hidden by a
    // session switch made before it. A clear does so too, also a batch that
    // leaves a saved assignment out. Each dropped entry gets a layoutAssigned
    // too, because it can cover more desktops than the written tuple. A rule
    // edit that does not come from this registry (the rules editor, a reload
    // of the rule file, a bus client) does the same for each changed rule
    // that pins a screen and fills an assignment slot. The exact-context
    // readers (hasExplicitAssignment, exactContextEntry) read only the saved
    // rules: they describe what is stored.

    /// Inject a callback that returns true when a layout switch must apply
    /// for the current session only. When unset or false, a layout switch
    /// is saved like any other assignment. Read on every write, with no
    /// caching. Same threading contract as the other providers.
    void setSessionOnlyLayoutSwitchProvider(std::function<bool()> provider);

    /// Marks the assignment writes made while it is alive as layout switches
    /// (see the section comment above). Scopes nest. The registry must
    /// outlive the scope.
    class LayoutSwitchScope
    {
    public:
        /// What an assignment does when the rule store refuses its save.
        enum class RefusedSave {
            Keep, ///< It is in effect until the process ends, and a later save writes it.
            Undo, ///< Nothing changes and no signal goes out. The function that assigns returns false.
                  ///< A scope inside of this one does the same.
        };
        explicit LayoutSwitchScope(LayoutRegistry* registry, RefusedSave refusedSave = RefusedSave::Keep)
            : m_registry(registry)
        {
            if (m_registry) {
                ++m_registry->m_layoutSwitchDepth;
                m_undidRefusedSave = m_registry->m_undoesRefusedSave;
                if (refusedSave == RefusedSave::Undo && !m_undidRefusedSave) {
                    m_registry->m_undoesRefusedSave = true;
                    m_registry->m_wasSaveRefused = false;
                }
            }
        }
        ~LayoutSwitchScope()
        {
            if (m_registry) {
                --m_registry->m_layoutSwitchDepth;
                m_registry->m_undoesRefusedSave = m_undidRefusedSave;
            }
        }
        /// True when a save was refused and undone inside the outermost scope with RefusedSave::Undo.
        bool wasSaveRefused() const
        {
            return m_registry && m_registry->m_undoesRefusedSave && m_registry->m_wasSaveRefused;
        }
        LayoutSwitchScope(const LayoutSwitchScope&) = delete;
        LayoutSwitchScope& operator=(const LayoutSwitchScope&) = delete;

    private:
        LayoutRegistry* m_registry;
        bool m_undidRefusedSave = false;
    };

    /// Move what names the screen @p oldId or one of its virtual screens to
    /// @p newId. The identifier of an output flips between its bare and its
    /// connector-qualified spelling when a monitor of the same model connects
    /// or leaves, and the output keeps its layouts.
    ///
    /// The session layer's entries move, and an entry already under the new
    /// id is replaced. The screens that each layout is allowed on move, and
    /// the layout is saved. @p renamedRules, when given, is the rule set with
    /// the rules of the output moved. The registry writes it as its own write,
    /// so the moved assignment rules do not drop the moved session entries.
    void renameScreen(const QString& oldId, const QString& newId,
                      const std::optional<QList<PhosphorRules::Rule>>& renamedRules = std::nullopt);

    /// Move the session layer with its desktops after the host's virtual
    /// desktops were renumbered: a desktop removed, inserted or moved, so
    /// that the desktops after it have other numbers now.
    ///
    /// @p position answers the new number of the desktop that had an old
    /// number, or 0 when that desktop was removed. Each session entry moves
    /// with its desktop, and the entries of a removed desktop go. An entry
    /// for every desktop (desktop 0) stays. An empty @p position leaves the
    /// session layer as it is. @p renumberedRules, when given, is the rule
    /// set with the rules moved by the host. The registry writes it after
    /// the session move, as its own write, so the moved assignment rules do
    /// not drop the moved session entries. Emits nothing else: the host
    /// resolves the contexts again after the renumber.
    void renumberDesktops(const std::function<int(int)>& position,
                          const std::optional<QList<PhosphorRules::Rule>>& renumberedRules = std::nullopt);

    /// Move the desktops that each layout is allowed on
    /// (Layout::allowedDesktops) after the host's virtual desktops were
    /// renumbered.
    ///
    /// @p settingTarget answers the number that a saved setting of the
    /// desktop that had an old number takes, or 0 when that setting is
    /// lost. It must own what it uses, because a file that cannot be written gets its
    /// move later. Each list changes as LayoutUtils::renumberAllowedDesktopList
    /// changes it, so a lost entry goes. A layout that loses every entry is
    /// allowed on every desktop again (an empty list), as a context whose
    /// settings were lost goes back to the defaults. @p applies, when set,
    /// picks the layouts that the renumber reaches. Each changed layout is
    /// saved, and layoutsChanged is emitted once when one changed, so that a
    /// cached layout list is built again. Returns the number of changed
    /// layouts.
    int renumberAllowedDesktops(const std::function<int(int)>& settingTarget,
                                const std::function<bool(const Layout&)>& applies = {});

    /// True when the session layer holds an entry for exactly this tuple.
    bool hasSessionAssignment(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// The entries of the session layer.
    [[nodiscard]] const QHash<CombinedAssignmentKey, AssignmentEntry>& sessionAssignments() const
    {
        return m_sessionAssignments;
    }

    /// The number of entries in the session layer.
    [[nodiscard]] int sessionAssignmentCount() const
    {
        return static_cast<int>(m_sessionAssignments.size());
    }

    /// The entry that an assignment write of this exact tuple starts from, so
    /// that the fields it does not name survive. Inside a layout switch with
    /// the session-only provider on, this is the session entry of the tuple
    /// when one exists. Otherwise it is @ref exactContextEntry. A caller that
    /// reads an entry, changes some fields and writes it back with
    /// @ref setAssignmentEntryDirect uses this, so the write keeps what the
    /// layer it goes to holds.
    AssignmentEntry assignmentWriteSeed(const QString& screenId, int virtualDesktop, const QString& activity) const;

    // ─── Assignments (per-context routing) ────────────────────────────────

    /// Get the previous active layout (before the most recent
    /// @ref setActiveLayout). On first call, equals @ref activeLayout.
    /// Used by resnap-to-new-layout.
    Layout* previousLayout() const
    {
        return m_previousLayout;
    }

    /// Assign a layout to a context. A saved assignment takes effect also when
    /// the user switched its rule off: it switches the rule on. The rule keeps
    /// its other actions switched off, and the assignment gets a rule of its own.
    /// The other functions that assign one context do the same. They return false only for a refused save inside a
    /// LayoutSwitchScope with RefusedSave::Undo.
    Q_INVOKABLE bool assignLayout(const QString& screenId, int virtualDesktop, const QString& activity, Layout* layout);
    Q_INVOKABLE bool assignLayoutById(const QString& screenId, int virtualDesktop, const QString& activity,
                                      const QString& layoutId);

    /// Store a full entry directly (from KCM via D-Bus). Stores
    /// regardless of @c isValid() - mode-only entries are valid when
    /// explicitly set.
    bool setAssignmentEntryDirect(const QString& screenId, int virtualDesktop, const QString& activity,
                                  const AssignmentEntry& entry);

    /// Read rules.json again when the last read failed. The store refuses each
    /// write until a read succeeds. A caller that builds entries from
    /// @ref exactContextEntry calls this first, so that they start from the
    /// repaired file.
    void rereadRulesAfterFailure();

    /// The same for quicklayouts.json, for a caller of @ref applyQuickLayoutSlotEdits.
    /// Emits quickLayoutSlotsChanged() when the repaired file has other slots.
    void rereadQuickLayoutsAfterFailure();

    /// One assignment context entry for @ref saveAssignmentEntries.
    struct AssignmentUpdate
    {
        QString screenId;
        int virtualDesktop = 0;
        QString activity;
        AssignmentEntry entry;
        /// Take the assignment of the context away. @c entry is not read.
        bool isCleared = false;
    };

    /// Upsert or clear a batch of per-context assignment entries directly in
    /// the backing RuleStore in one locked, 3-way-merged save. Preserves each
    /// existing rule's id, name, priority, managed flag, and non-assignment
    /// actions. An assignment takes effect, so its rule is switched on, and a rule
    /// without an engine mode gets the priority of a new one. A clear takes the
    /// assignment from each enabled rule of the context, and removes a rule that
    /// holds nothing else.
    /// Returns false if the store refused to persist (for example, unreadable
    /// rules.json or lock failure). Nothing changed then, so the caller can try
    /// the same entries again.
    [[nodiscard]] bool saveAssignmentEntries(const QList<AssignmentUpdate>& updates);
    /// The same, with another change of the rules in the same write. @p rules are the present rules of the store with
    /// that change. This registry announces only @p updates.
    [[nodiscard]] bool saveAssignmentEntries(const QList<AssignmentUpdate>& updates, QList<PhosphorRules::Rule> rules);

    /// The mode that @p screenId would have after @ref saveAssignmentEntries with @p update. Nothing changes. A rule
    /// with a higher priority than the assignment can give another mode than that of @p update. @p screenId is the
    /// screen of @p update, or a part of it that has no assignment of its own.
    AssignmentEntry::Mode modeAfterSaving(const AssignmentUpdate& update, const QString& screenId,
                                          const QString& activity) const;

    /// True inside a LayoutSwitchScope when the session-only provider
    /// returns true: the assignment writes then go to the session layer.
    bool sessionLayoutSwitchActive() const;

    /// The same batch for the current session only, as a layout switch with the
    /// session-only provider on makes it. No rule changes. A clear removes the
    /// session entry of exactly that context, and the saved assignment is in
    /// effect again.
    void setSessionAssignmentEntries(const QList<AssignmentUpdate>& updates);

    /// Assign @p templateId as the context's scrolling TEMPLATE (the native
    /// ScrollingTemplate whose vocabularies and blueprint the engine
    /// consumes) and flip the mode to Scrolling. The sibling fields survive
    /// per the lossless-toggle contract, and activeLayoutId() stays the bare
    /// "scrolling:" sentinel. An id unknown to the wired store is stored as
    /// "no template" (empty), matching the resolver's deleted-template
    /// degrade. Impl in layoutregistry_assignments.cpp.
    bool assignScrollingTemplate(const QString& screenId, int virtualDesktop, const QString& activity,
                                 const QString& templateId);
    /// The resolved ScrollingTemplate for a scrolling context, by value —
    /// invalid when the cascade has no Scrolling entry, the entry names no
    /// template and the default-template provider answers nothing, or the
    /// named template no longer exists in the store (deleted-template
    /// fallback: "no template").
    ScrollingTemplate scrollingTemplateForContext(const QString& screenId, int virtualDesktop,
                                                  const QString& activity) const override;

    /// Wire the native template store (borrowed, post-construction like the
    /// other injected collaborators; pass nullptr on teardown). Without a
    /// store every template resolve answers "no template".
    void setScrollingTemplateStore(ScrollingTemplateStore* store)
    {
        m_scrollingTemplateStore = store;
    }
    ScrollingTemplateStore* scrollingTemplateStore() const override
    {
        return m_scrollingTemplateStore;
    }

    /// Provider for the DEFAULT scrolling template id (a config setting the
    /// daemon owns): consulted when a Scrolling context's cascade entry
    /// names no template. Same injected-provider pattern as the screen
    /// orientation provider; registries without one (settings/KCM local
    /// views) simply resolve no default.
    void setDefaultScrollingTemplateProvider(std::function<QString()> provider)
    {
        m_defaultScrollingTemplateProvider = std::move(provider);
    }

    /// The RULES-VISIBLE ActiveLayout value the context resolvers stamp onto
    /// their windowless queries: the assignment id, except that a Scrolling
    /// context with a resolved template substitutes the PREFIXED
    /// "scrolling:<templateUuid>" (LayoutId::makeScrollingId) — parity with
    /// autotile's "autotile:<algorithmId>" stamp, so a rule can target one
    /// template. Assignment ids on every other surface stay the bare
    /// sentinel. Public so the daemon can push the same value to the effect
    /// for window-domain (appearance/animation) rule queries — both rule
    /// pipelines must see one ActiveLayout vocabulary.
    /// Impl in layoutregistry_contextresolve.cpp.
    QString rulesVisibleActiveLayoutId(const QString& screenId, int virtualDesktop, const QString& activity) const;

    Q_INVOKABLE Layout* layoutForScreen(const QString& screenId, int virtualDesktop = 0,
                                        const QString& activity = QString()) const override;

    /// Resolve layout for @p screenId using the current desktop/activity
    /// context. @ref layoutForScreen already falls back to
    /// @ref defaultLayout internally when no explicit assignment matches,
    /// so this helper is a thin context-filling forwarder.
    Q_INVOKABLE Layout* resolveLayoutForScreen(const QString& screenId) const override
    {
        // Resolve against THIS screen's current virtual desktop (Plasma 6.7
        // per-output virtual desktops, #648). Falls back to the global desktop
        // when the screen has no per-output value, so every caller (all of which
        // already pass a screenId) gets per-screen resolution with no edits.
        return layoutForScreen(screenId, currentVirtualDesktopForScreen(screenId), m_currentActivity);
    }

    /// Resolve the per-context gap override for (screen, desktop, activity) by
    /// evaluating a windowless WindowQuery through the RuleEvaluator and
    /// reading the gap action slots (InnerGap / OuterGap /
    /// UsePerSideOuterGap / per-side). Unlike @ref resolveAssignmentEntry this
    /// is a PER-SLOT read across all matching context rules (not a single
    /// winning rule), so independent gap rules compose and there is no
    /// engine-mode gate. Returns an all-unset @ref ContextGapOverride when no
    /// matching rule fills a gap slot. Same owner-thread affinity as the rest
    /// of the registry.
    /// An EMPTY @p mode is a supported caller shape meaning "mode-agnostic".
    /// It is not the same as a mode that happens to be empty: the resolver
    /// structurally excludes PhosphorEngineRules::MatchField::Mode in that case, so neither a positive
    /// `Mode Equals x` nor a negated `None{Mode Equals x}` rule participates.
    /// Without that exclusion the negated form would match every context.
    ///
    /// The exclusion is a WHOLE-TREE test, so it also drops a rule that merely
    /// mentions Mode in an unrelated branch — `Any{Mode Equals "tiling",
    /// ScreenId Equals "DP-1"}` is invisible to a mode-agnostic call even
    /// though its ScreenId branch would legitimately match. Deliberate: it
    /// fails safe (a rule goes unapplied) rather than open (a negated rule
    /// fires everywhere), and a per-branch test cannot be done without
    /// evaluating the tree, which is the thing being avoided. The same applies
    /// to the assignment / lock / overlay / default-assignment / osd /
    /// drag-selector resolvers, which are unconditionally mode-agnostic.
    ContextGapOverride resolveContextGaps(const QString& screenId, int virtualDesktop, const QString& activity,
                                          const QString& mode = QString()) const override;

    /// Resolve whether a context rule locks the active layout for the
    /// (screen, desktop, activity) context by evaluating a windowless
    /// WindowQuery through the RuleEvaluator and reading the
    /// `ActionSlot::Locked` slot. Mode-agnostic per-slot read (mirrors @ref
    /// resolveContextGaps); returns true iff the winning Locked-slot action's
    /// `value` is true. Same owner-thread affinity as the rest of the registry.
    bool resolveContextLocked(const QString& screenId, int virtualDesktop, const QString& activity) const override;

    /// Resolve a per-context override of the global default-layout-assignment
    /// baseline for the (screen, desktop, activity) context by evaluating a
    /// windowless WindowQuery and reading the `ActionSlot::DefaultAssignment`
    /// slot. Per-slot read (mirrors @ref resolveContextLocked): returns the
    /// winning `DefaultLayoutAssignment` action's boolean `value`
    /// (true = allow / force the default through, false = suppress), or
    /// @c std::nullopt when no matching rule fills the slot (the context then
    /// follows the global setting). Same owner-thread affinity as the rest of
    /// the registry.
    std::optional<bool> resolveContextDefaultAssignment(const QString& screenId, int virtualDesktop,
                                                        const QString& activity) const;

    /// Resolve a per-context override of the OSD toggles for the
    /// (screen, desktop, activity) context by evaluating a windowless
    /// WindowQuery and reading the `ActionSlot::OsdEnabled` slot. Per-slot
    /// read (mirrors @ref resolveContextLocked, including the activeLayout +
    /// screen-shape stamping — OSD resolution never runs inside the assignment
    /// cascade, so there is no recursion hazard): returns the winning
    /// `SetOsdEnabled` action's boolean `value` (true = force OSDs on past
    /// the per-trigger toggles, false = suppress them), or @c std::nullopt
    /// when no matching rule fills the slot (the context then follows the
    /// global toggles). Same owner-thread affinity as the rest of the
    /// registry.
    std::optional<bool> resolveContextOsdEnabled(const QString& screenId, int virtualDesktop,
                                                 const QString& activity) const;

    /// Resolve a per-context override of the drag selector popup — the
    /// edge-triggered zone / strip picker offered during a window drag — for
    /// the (screen, desktop, activity) context by evaluating a windowless
    /// WindowQuery and reading the `ActionSlot::DragSelectorEnabled` slot.
    /// Per-slot read, the exact twin of @ref resolveContextOsdEnabled
    /// (including the activeLayout + screen-shape stamping, and the same
    /// absence of a recursion hazard). One deliberate asymmetry: this one is
    /// an IZoneLayoutRegistry virtual (its consumer, the drag adaptor via
    /// OverlayService, holds the interface) while the OSD twin is
    /// concrete-only (its sole consumer holds the concrete registry) — so a
    /// stub registry can suppress the drag selector but not OSDs. Returns
    /// the winning
    /// `SetDragSelectorEnabled` action's boolean `value` (true = force the
    /// popup on past the global selector toggle, false = suppress it), or
    /// @c std::nullopt when no matching rule fills the slot (the context then
    /// follows the global toggle). Same owner-thread affinity as the rest of
    /// the registry.
    std::optional<bool> resolveContextDragSelectorEnabled(const QString& screenId, int virtualDesktop,
                                                          const QString& activity) const override;

    /// Resolve the per-context overlay-property override (shader / style)
    /// for (screen, desktop, activity) by evaluating a windowless WindowQuery and
    /// reading the OverlayShader / OverlayStyle slots. Per-slot
    /// read (mirrors @ref resolveContextGaps), so independent overlay rules
    /// compose; returns an all-unset @ref ContextOverlayOverride when no matching
    /// rule fills an overlay slot. Same owner-thread affinity as the rest of the
    /// registry.
    ContextOverlayOverride resolveContextOverlay(const QString& screenId, int virtualDesktop,
                                                 const QString& activity) const override;

    /// Resolve the per-context autotile parameter overrides (max windows / split
    /// ratio / master count) for (screen, desktop, activity) — a per-slot read
    /// like @ref resolveContextGaps. The daemon layers the returned values onto
    /// the per-screen autotile override map (config stays the base; the rule wins
    /// where present). NOT cached: called on screen / layout changes, not the hot
    /// per-cursor path — which also lets it stamp the active layout onto the query
    /// without a cache-key fold (there is no cache entry to go stale). Concrete
    /// (not on the interface): the daemon holds a concrete LayoutRegistry.
    ContextTilingParams resolveContextTilingParams(const QString& screenId, int virtualDesktop,
                                                   const QString& activity) const;

    /// Resolve the per-context scrolling parameter overrides (default column
    /// width / focused-column centering / default column display) for
    /// (screen, desktop, activity) — a per-slot read like
    /// @ref resolveContextTilingParams, and uncached for the same reason (screen /
    /// layout changes, not the hot per-cursor path). The daemon layers the
    /// returned values onto the scrolling engine's per-screen parameters, with
    /// config as the base. Concrete (not on the interface): the daemon holds a
    /// concrete LayoutRegistry.
    ContextScrollingParams resolveContextScrollingParams(const QString& screenId, int virtualDesktop,
                                                         const QString& activity) const;

    /// The rule-derived slot resolution of the assignment cascade, as
    /// @ref resolveRuleSlots produces it and @ref resolveAssignmentEntry caches
    /// it. Holds ONLY what the rule set produced for each of the four
    /// independent slots. Given a fixed cache key the value is a pure function
    /// of the rule set (the cache's revision-invalidation contract). The live
    /// tiled-window count, the screen shape and the color scheme are the
    /// non-rule-set inputs that affect the result; rather than break that
    /// contract they participate in the cache KEY (the "twc:N",
    /// "|or:<token>|sz:WxH" and "|cs:<token>" components), so each combination
    /// resolves its own entry. The global default — an external provider, not
    /// part of the rule set and not revision-tracked — is folded in AFTER the
    /// cache returns, so a default-setting change is reflected immediately
    /// without a rule-set revision bump (a settings edit produces none).
    /// @c modeEntry is engaged when an engine-mode rule won (it carries that
    /// rule's mode plus its own payload tokens); when disengaged the caller
    /// bases the entry on the live global default for the context.
    /// @c snappingLayout / @c tilingAlgorithm / @c scrollingTemplate are engaged
    /// when a payload rule filled that slot, and override the base's field.
    struct RuleSlotResolution
    {
        std::optional<AssignmentEntry> modeEntry;
        std::optional<QString> snappingLayout;
        std::optional<QString> tilingAlgorithm;
        std::optional<QString> scrollingTemplate;
    };

    /// The assignment cascade's rule walk for one windowless context @p query:
    /// the highest-priority admitted rule per slot (engine mode, snapping
    /// layout, tiling algorithm, scrolling template), ties by list order, or
    /// nullopt when no admitted rule fills any slot. Admission refuses a rule
    /// that references @c PhosphorEngineRules::MatchField::ActiveLayout or @c PhosphorEngineRules::MatchField::Mode
    /// (the cascade stamps neither), one that negates a window-sourced field, and one that negates a screen-shape field
    /// @p query leaves unknown. @p query must already carry everything the cascade stamps (context, tiled-window count,
    /// screen shape, color scheme). The one implementation:
    /// @ref resolveAssignmentEntry calls it on a cache miss, and the settings
    /// process calls it to show what a context resolves to under staged rules.
    static std::optional<RuleSlotResolution> resolveRuleSlots(const PhosphorRules::RuleEvaluator& evaluator,
                                                              const PhosphorRules::WindowQuery& query);

    /// The lock resolver's rule walk for one windowless context @p query: the
    /// highest-priority admitted rule carrying a LockContext action, or nullptr.
    /// Admission refuses a rule that references @c PhosphorEngineRules::MatchField::Mode or
    /// @c PhosphorEngineRules::MatchField::TiledWindowCount (neither is stamped), one that negates a
    /// window-sourced field, and one that negates a screen-shape field @p query
    /// leaves unknown. The one implementation: @ref resolveContextLocked calls
    /// it on a cache miss and reads the winner's value. The returned pointer
    /// aliases the evaluator's rule set and is valid until its next mutation.
    static const PhosphorRules::Rule* resolveLockRule(const PhosphorRules::RuleEvaluator& evaluator,
                                                      const PhosphorRules::WindowQuery& query);

    /// The geometry-derived context facts of one screen: its orientation token
    /// ("portrait" / "landscape") and its size in device pixels (from
    /// @ref m_screenPixelSizeProvider). @c pixelSize is engaged only for a size
    /// with a positive width and height, and @c orientation is empty only when
    /// neither the size nor @ref m_screenOrientationProvider answered. The
    /// aspect-ratio token is not carried: it is a pure function of the size,
    /// derived where a query is stamped (@ref applyScreenShape), so a cache hit
    /// never pays for it.
    struct ScreenShape
    {
        QString orientation;
        std::optional<QSize> pixelSize;
    };

    /// Read @p screenId's @ref ScreenShape from the providers, once. Shared by
    /// @ref stampScreenShape (the query values) and the cache-key fold (see
    /// @ref contextCacheKeyToken) so both describe the same reading.
    ///
    /// A known size decides the orientation (PhosphorRules::orientationTokenFor,
    /// the derivation the daemon's orientation provider shares), so a rotation
    /// reaches the rules as one change and the orientation provider is not
    /// consulted at all. That provider answers only while the size is unknown.
    ScreenShape screenShape(const QString& screenId) const
    {
        ScreenShape shape;
        if (m_screenPixelSizeProvider) {
            if (const auto size = m_screenPixelSizeProvider(screenId); size && !size->isEmpty()) {
                shape.pixelSize = *size;
                shape.orientation = PhosphorRules::orientationTokenFor(size->width(), size->height());
                return shape;
            }
        }
        if (m_screenOrientationProvider) {
            if (const auto token = m_screenOrientationProvider(screenId)) {
                shape.orientation = *token;
            }
        }
        return shape;
    }

    /// Write @p shape into @p query's screen-shape context fields, deriving the
    /// aspect-ratio token from the size here (empty while the size is unknown).
    /// The cached resolvers call this with the shape they already folded into
    /// their key, because re-reading the providers could hand the query a shape
    /// the key does not describe.
    static void applyScreenShape(PhosphorRules::WindowQuery& query, const ScreenShape& shape)
    {
        query.screenOrientation = shape.orientation;
        if (shape.pixelSize) {
            query.screenWidth = shape.pixelSize->width();
            query.screenHeight = shape.pixelSize->height();
            query.screenAspectRatio =
                PhosphorRules::aspectRatioTokenFor(shape.pixelSize->width(), shape.pixelSize->height());
        } else {
            query.screenWidth.reset();
            query.screenHeight.reset();
            query.screenAspectRatio.clear();
        }
    }

    /// Read @p screenId's shape and stamp it onto @p query. Used by the
    /// daemon's per-window rule query; every context resolver in this registry,
    /// cached or not, reads @ref screenShape once and passes it to
    /// @ref applyScreenShape, because it needs the same reading for its key or
    /// its active-layout resolve. Either way every windowless-context query
    /// carries the shape, so a @c Field::ScreenOrientation, @c Field::ScreenWidth, @c Field::ScreenHeight
    /// or @c Field::ScreenAspectRatio predicate matches regardless of which
    /// context slot is being resolved. The shape is geometry-derived and
    /// layout-independent, so this is safe to call from the assignment cascade
    /// (no recursion, unlike an active-layout read).
    void stampScreenShape(PhosphorRules::WindowQuery& query, const QString& screenId) const
    {
        applyScreenShape(query, screenShape(screenId));
    }

    /// The color-scheme token from @ref m_colorSchemeProvider ("light" /
    /// "dark"), or an empty string when the provider is unset or returns
    /// nullopt. Shared by the query stamp and the cache-key fold, the same
    /// one-read discipline as @ref screenShape.
    ///
    /// PROVIDER-DEPENDENT, and only the daemon wires one: in the settings and
    /// editor processes this reads back EMPTY, so a `ColorScheme Equals "dark"`
    /// leaf never matches there while a negated `none{ColorScheme Equals
    /// "dark"}` matches everything. A preview rendered in those processes can
    /// therefore disagree with what the daemon resolves. Wire a provider in any
    /// process that must agree with the daemon's verdict.
    QString colorSchemeToken() const
    {
        if (m_colorSchemeProvider) {
            if (const auto token = m_colorSchemeProvider()) {
                return *token;
            }
        }
        return QString();
    }

    /// Stamp the color-scheme token onto @p query from
    /// @ref m_colorSchemeProvider (a no-op when unset). Used by the two
    /// UNCACHED param resolvers; the cached resolvers assign
    /// @ref colorSchemeToken directly for the same key-vs-query consistency
    /// reason @ref applyScreenShape documents. Palette-derived and
    /// layout-independent, so safe from the assignment cascade.
    void stampColorScheme(PhosphorRules::WindowQuery& query) const
    {
        query.colorScheme = colorSchemeToken();
    }

    /// Compose the extra cache-key token a daemon-facing context resolver (gap /
    /// lock / overlay / default-assignment / osd / drag-selector) passes to
    /// @ref resolveCachedContext, folding in the placement @p modeToken (empty for
    /// every resolver but the gap one), the @p activeLayoutId, the screen
    /// @p shape and the @p colorSchemeToken. All three of the active layout, the
    /// screen shape and the color scheme are NON-rule-set inputs — each can
    /// change without a rule-set revision bump (the layout via the external
    /// global-default provider, the shape via a live monitor rotation or mode
    /// change, the scheme via a palette switch) — so, exactly like the
    /// tiledWindowCount "twc:" token, they must ride the cache KEY rather than the
    /// value, or the change would return a stale hit. See resolveCachedContext.
    static QString contextCacheKeyToken(const QString& modeToken, const QString& activeLayoutId,
                                        const ScreenShape& shape, const QString& colorSchemeToken)
    {
        return escapeKeyComponent(modeToken) + QLatin1String("|al:") + escapeKeyComponent(activeLayoutId)
            + screenShapeKeyToken(shape) + QLatin1String("|cs:") + escapeKeyComponent(colorSchemeToken);
    }

    /// The screen-shape component of both cache-key formats, "|or:<token>|sz:WxH":
    /// the orientation and the device-pixel size. The aspect-ratio token is a
    /// pure function of the size, so it adds nothing a key needs. An unknown
    /// size contributes an empty "sz:" component, which is the "size unknown"
    /// key.
    static QString screenShapeKeyToken(const ScreenShape& shape)
    {
        return QLatin1String("|or:") + escapeKeyComponent(shape.orientation) + QLatin1String("|sz:")
            + (shape.pixelSize ? QString::number(shape.pixelSize->width()) + QLatin1Char('x')
                       + QString::number(shape.pixelSize->height())
                               : QString());
    }

    /// The @ref resolveAssignmentEntry cache's own extra token. The assignment
    /// resolver stamps the tiled-window count but NOT the active layout (reading
    /// it there would recurse), so its key carries a "twc:" component the
    /// daemon-facing resolvers have no use for and no "al:" component — a
    /// different shape, composed here rather than open-coded at the call site so
    /// both key formats live next to each other and share
    /// @ref escapeKeyComponent. @p tiledCount contributes nothing when
    /// disengaged, which is the "count unknown" key.
    static QString assignmentCacheKeyToken(const std::optional<int>& tiledCount, const ScreenShape& shape,
                                           const QString& colorSchemeToken)
    {
        return (tiledCount ? (QLatin1String("twc:") + QString::number(*tiledCount)) : QString())
            + screenShapeKeyToken(shape) + QLatin1String("|cs:") + escapeKeyComponent(colorSchemeToken);
    }

    /// Make a cache-key component unambiguous under concatenation. The key
    /// formats above join their parts with a literal '|', so a component that
    /// itself contains one would let two different (layout, orientation, scheme)
    /// tuples compose the SAME key and share a cached verdict. Layout ids are
    /// normally braced UUIDs and orientation / scheme tokens are fixed words, so
    /// this is latent rather than live — but the "scrolling:<uuid>" and
    /// "autotile:<algorithmId>" prefixed forms carry an algorithm id that is
    /// only as constrained as the algorithm that supplied it. Escaping '%'
    /// first, then '|', keeps the mapping injective.
    static QString escapeKeyComponent(const QString& component)
    {
        QString escaped = component;
        escaped.replace(QLatin1Char('%'), QLatin1String("%25"));
        escaped.replace(QLatin1Char('|'), QLatin1String("%7C"));
        return escaped;
    }

    Q_INVOKABLE void clearAssignment(const QString& screenId, int virtualDesktop = 0,
                                     const QString& activity = QString());
    /// True iff a context-assignment rule whose match is exactly this
    /// (screen, desktop, activity) tuple's shape exists in the rule set —
    /// regardless of the rule's @c enabled state. A DISABLED explicit
    /// assignment is still an explicit assignment: this reports stored
    /// intent, not the effective cascade result. It therefore intentionally
    /// diverges from @ref assignmentEntryForScreen / the resolvers, which
    /// skip disabled rules and fall through to the gated default for a
    /// context whose only rule is disabled.
    Q_INVOKABLE bool hasExplicitAssignment(const QString& screenId, int virtualDesktop = 0,
                                           const QString& activity = QString()) const;

    /// As @ref hasExplicitAssignment, but only a rule that is switched on counts.
    bool hasEnabledAssignment(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// The EXPLICIT assignment entry pinned by the rules of this exact context
    /// tuple, or a default entry when none exists. Each slot comes from the
    /// enabled rule with the highest priority that fills it. When all of these
    /// rules are switched off, it is the entry of one of them. Unlike the cascade
    /// resolvers this never falls back to wider scopes or defaults — it is
    /// the UI's explicit-vs-resolved discriminator (the Monitors page must
    /// not re-pin a cascade default as explicit when carrying sibling-mode
    /// fields through a mode toggle).
    AssignmentEntry exactContextEntry(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// Whether the exact-context rule for this tuple DECLARES an engine mode,
    /// rather than merely being defaulted into one.
    ///
    /// Needed because @ref exactContextEntry cannot express "no mode stated":
    /// it decodes through entryFromRuleMatchActions, which starts every entry
    /// at Snapping, so a layout-only pin (a SetSnappingLayout or
    /// SetScrollingTemplate with no SetEngineMode — a shape the exact-context
    /// lookup deliberately admits) is indistinguishable from one that chose
    /// Snapping. A readback that publishes the entry's mode as stored state
    /// must ask this first, or it asserts a choice the user never made.
    /// Enabled-blind, like its two siblings.
    bool exactContextDeclaresEngineMode(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// Whether an enabled rule or assignment gives this context its engine mode, at any level of the cascade.
    /// It is false when the mode comes from the default, also when a rule fills only a layout or an algorithm.
    /// A switch that is only for this session does not count.
    bool assignsMode(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// Raw assignment id for a (screen, desktop, activity) context.
    /// Returns the stored string (manual-layout UUID,
    /// @c "autotile:<algorithmId>", or the bare @c "scrolling:" sentinel)
    /// without resolving to a @ref Layout*. An explicit mode-only Snapping
    /// pin settles as an EMPTY id (no layout identity exists for it).
    /// On cascade-miss, falls through to the level-1 global defaults
    /// (snap provider first, then autotile provider; see
    /// @ref setDefaultLayoutIdProvider /
    /// @ref setDefaultAutotileAlgorithmProvider). Empty when every
    /// cascade level misses AND both providers return empty. Callers
    /// that need to distinguish "stored" from "synthesized fallback"
    /// should use @ref storedAssignmentIdForScreen, which walks the same
    /// cascade but reports a miss as empty instead of synthesizing.
    Q_INVOKABLE QString assignmentIdForScreen(const QString& screenId, int virtualDesktop = 0,
                                              const QString& activity = QString()) const override;

    /// Like @ref assignmentIdForScreen, but WITHOUT the level-1 global
    /// default fallback: resolves the same per-context cascade (including
    /// the connector-name / virtual-screen retries) and returns empty on a
    /// cascade miss instead of synthesizing an id from the default
    /// providers. Answers "does this context have a layout of its OWN" —
    /// a rule-based assignment counts, the registry-wide default does not.
    /// The editor's screen switcher uses this to offer a fresh layout for
    /// a screen that has never been assigned one, rather than opening the
    /// default layout for in-place editing (discussion #858).
    Q_INVOKABLE QString storedAssignmentIdForScreen(const QString& screenId, int virtualDesktop = 0,
                                                    const QString& activity = QString()) const;

    /// Full entry for a (screen, desktop, activity) context. Shares
    /// the per-context cascade with @ref layoutForScreen up through
    /// level-2 (per-screen base entry), but the two diverge at level-1
    /// (global defaults): on cascade-miss this method synthesizes from
    /// BOTH providers - snap provider first, then autotile provider -
    /// using the same precedence as @ref assignmentIdForScreen, while
    /// @ref layoutForScreen consults only the snap provider via
    /// @ref defaultLayout. This means a caller mixing both APIs may
    /// see @c entry.mode == @c Autotile with @ref layoutForScreen
    /// returning a snap @ref Layout* (the historical pre-368 fallback
    /// shape, preserved so the autotile engine's
    /// @ref assignmentIdForScreen-driven activation path remains
    /// mode-aware while the snap engine's
    /// @ref layoutForScreen-driven path stays @ref Layout*-typed).
    /// Returns a default-constructed entry when neither provider
    /// returns a value. Callers that need raw stored state without
    /// the synth fallback must gate with @ref hasExplicitAssignment.
    AssignmentEntry assignmentEntryForScreen(const QString& screenId, int virtualDesktop = 0,
                                             const QString& activity = QString()) const;

    /// Where @ref assignmentEntryForScreen takes its entry from.
    enum class AssignmentSource {
        Default, ///< The default of the settings, with no assignment
        Saved, ///< A rule of the store
        Session ///< The session layer
    };
    /// @p matched gets the screen that has the assignment. It is the monitor for a part
    /// without one of its own, and empty for the default.
    AssignmentSource assignmentSource(const QString& screenId, int virtualDesktop, const QString& activity,
                                      QString* matched = nullptr) const;

    AssignmentEntry::Mode modeForScreen(const QString& screenId, int virtualDesktop = 0,
                                        const QString& activity = QString()) const;

    /// True iff the context has NO active layout specifically because the default
    /// assignment is suppressed — globally (see
    /// @ref setDefaultAssignmentSuppressedProvider) or by a per-context
    /// @c DefaultLayoutAssignment rule. Returns false when an active layout exists
    /// (an explicit assignment, or a default forced through by an "allow" rule),
    /// AND false for OTHER empty-assignment states (e.g. snapping enabled with no
    /// global default layout id, where callers still fall back to
    /// @ref defaultLayout). This lets daemon overlay / display paths — which
    /// otherwise fall back to @ref defaultLayout on a missing assignment — treat a
    /// suppressed context as "no layout, engine inactive" without regressing the
    /// no-global-default case. Mode-agnostic: a suppressed context has no layout
    /// for either engine.
    bool isContextActiveLayoutSuppressed(const QString& screenId, int virtualDesktop = 0,
                                         const QString& activity = QString()) const override;

    /// True iff the SYNTHESIZED default (the level-1 provider layout / autotile
    /// algorithm) is suppressed for this context — a per-context
    /// @c DefaultLayoutAssignment override decides locally (suppress → true,
    /// allow → false), otherwise the global suppress setting. Unlike
    /// @ref isContextActiveLayoutSuppressed this does NOT consider whether a
    /// mode-only assignment rule covers the context: such a rule sets the mode
    /// but still draws its layout / algorithm from the default. The autotile
    /// activation path uses this to refuse to tile a bare @c "autotile:" context
    /// (mode set, no concrete algorithm) with the global default algorithm when
    /// the default is suppressed — a concrete assigned algorithm is explicit and
    /// always tiles.
    bool isDefaultAssignmentSuppressedForContext(const QString& screenId, int virtualDesktop = 0,
                                                 const QString& activity = QString()) const;

    /// Per-field cascade readers — return the named field from the first
    /// entry in the cascade where it is non-empty. Crucially, these do
    /// NOT route through the @c activeLayoutId-based reject filter that
    /// @ref assignmentEntryForScreen uses, so a "stored-but-inactive"
    /// preference (e.g. an entry shaped like
    /// {mode=Snapping, snap="", tile="cluster"} that the partial-update
    /// path can produce) IS visible to the field-getter that targets
    /// the populated field. On total cascade miss they synthesize from
    /// the global default (snap provider for snap, autotile provider
    /// for tile) and may still return empty if no provider has a value.
    QString snappingLayoutForScreen(const QString& screenId, int virtualDesktop = 0,
                                    const QString& activity = QString()) const;
    QString tilingAlgorithmForScreen(const QString& screenId, int virtualDesktop = 0,
                                     const QString& activity = QString()) const override;
    /// Raw template-field sibling of the two getters above: NOT mode-gated,
    /// so a dormant template preserved on a non-Scrolling context (the
    /// lossless-toggle contract) reads back. The mode-gated
    /// @ref scrollingTemplateForContext is the resolver the engine push and
    /// picker use; this is the field-inspection twin, parity with
    /// snappingLayoutForScreen returning a preserved layout in autotile mode.
    QString scrollingTemplateLayoutForScreen(const QString& screenId, int virtualDesktop = 0,
                                             const QString& activity = QString()) const;
    /// Mode-gated like @ref scrollingTemplateForContext rather than like the
    /// raw getter above: a token preserved on a context that has since been
    /// switched to another engine is dormant data, and highlighting the
    /// picker's None card for it would describe a choice the screen is not
    /// currently making.
    bool scrollingTemplateExplicitlyNone(const QString& screenId, int virtualDesktop,
                                         const QString& activity) const override;

    /// Flip mode to @c Snapping for every entry currently in @c Autotile
    /// (preserves @c snappingLayout + @c tilingAlgorithm +
    /// @c scrollingTemplateLayout). The autotile quick-layout slots are kept,
    /// as the scrolling ones are, so a Tiling off/on round trip keeps the
    /// bindings. Emits @c layoutAssigned per affected screen; one save at end.
    void clearAutotileAssignments();

    /// Reverse direction of @ref clearAutotileAssignments FOR THE ASSIGNMENT
    /// RULES (the quick-layout slots were never touched): flip mode
    /// back to @c Autotile for every context-assignment entry sitting in
    /// @c Snapping while still carrying a @c tilingAlgorithm; preserves
    /// @c snappingLayout. Emits @c layoutAssigned once per affected
    /// (screen, desktop), carrying the layout that context now resolves to
    /// under the current activity, the same emit shape as
    /// @ref clearAutotileAssignments. One save at end. Needed because the disable is global across
    /// every desktop/activity while the daemon's re-enable writes only the
    /// current desktop per screen. The carried @c tilingAlgorithm is the only
    /// discriminator and survives a manual switch back to Snapping just as it
    /// survives the disable, so this revives every context that has ever run
    /// autotile, hand-switched ones included (see layoutregistry_batch.cpp).
    ///
    /// @return how many entries were flipped back — the daemon uses it to tell
    ///         a reviving global enable apart from one that changed nothing.
    int restoreAutotileAssignments();

    /// Batch setters: assign what changed, clear the contexts of the family that
    /// are not in the list, and save once.
    /// A rule that the user switched off comes on only when its layout changes,
    /// so a caller can give back the list that it read.
    void setAllScreenAssignments(const QHash<QString, QString>& assignments);
    void setAllDesktopAssignments(const QHash<QPair<QString, int>, QString>& assignments);
    void setAllActivityAssignments(const QHash<QPair<QString, QString>, QString>& assignments);
    /// Combined-context (screen + desktop + activity) batch setter — the
    /// triple-axis sibling of the Activity / Desktop batches. Combined
    /// rules cannot round-trip through `setAllActivityAssignments` (the
    /// (screen, activity) key drops the desktop dimension); this API
    /// keeps them as first-class. Pure-Activity, pure-Desktop, and
    /// Monitor-only rules are NOT touched — they remain in their own
    /// batches.
    void setAllCombinedAssignments(const QHash<CombinedAssignmentKey, QString>& assignments);

    /// The three projection readers return the FULL AssignmentEntry per
    /// context (mode + all three payload fields), so consumers see the
    /// scrolling template beside the activeLayoutId() the batch setters
    /// round-trip on. The setters stay id-string-keyed: the template travels
    /// through assignScrollingTemplate / setScrollingTemplateLayout, and the
    /// batch rebuild preserves it from the stored entry.
    QHash<QPair<QString, int>, AssignmentEntry> desktopAssignments() const;
    /// The assignments of a whole screen, for each desktop and activity.
    QHash<QString, AssignmentEntry> screenAssignments() const;
    QHash<QPair<QString, QString>, AssignmentEntry> activityAssignments() const;
    /// Strict Combined-context reader. See @ref setAllCombinedAssignments
    /// for the round-trip contract. Returns ONLY rules with all three
    /// dimensions pinned (screen + desktop + activity).
    QHash<CombinedAssignmentKey, AssignmentEntry> combinedAssignments() const;

    // ─── Quick-layout slots (1..9) ────────────────────────────────────────
    //
    // Quick slots are keyed by canonical ModeId, one INDEPENDENT slot map per
    // mode (built-in: "snapping", "autotile", "scrolling", plus any custom
    // mode). Snapping slots hold manual-layout UUIDs, Autotile slots hold
    // autotile algorithm IDs, and Scrolling slots hold native
    // ScrollingTemplate UUIDs. The mode maps are independent so the same
    // Meta+Alt+N can map to a zone layout in snapping mode, an algorithm in
    // autotile mode, and a template in scrolling mode. applyQuickLayout's
    // scrolling arm routes its slot id to applyScrollingTemplateToScreen. The
    // press changes the screen's template, never the engine.

    /// quicklayouts.json top-level keys for the built-in modes: one nested
    /// slot object per ModeId ("snapping", "autotile", "scrolling", plus any
    /// custom ModeId). This is the ONLY on-disk shape. There is no flat legacy
    /// variant.
    /// Shared with a consumer's v3→v4 schema migration, which writes the same
    /// nested format, so reader and migration cannot drift.
    static constexpr QLatin1String QuickSlotsSnappingKey{"snapping"};
    static constexpr QLatin1String QuickSlotsAutotileKey{"autotile"};
    static constexpr QLatin1String QuickSlotsScrollingKey{"scrolling"};

    /// How many quick-layout slots one mode carries, i.e. the legal slot
    /// numbers are 1..QuickSlotCount. The ONE authority for the bound inside
    /// this library: both writers validate against it and the persistence
    /// reader walks it, so a raise cannot half-land. Mirrors
    /// PhosphorProtocol::Service::QuickLayoutSlotCount by hand, since this
    /// library does not depend on phosphor-protocol — the same way
    /// MinTemplateFraction repeats the engine's floor. Public so the daemon's
    /// LayoutAdaptor, which links both, can static_assert the two equal.
    static constexpr int QuickSlotCount = 9;

    Q_INVOKABLE Layout* layoutForShortcut(AssignmentEntry::Mode mode, int number) const;
    Q_INVOKABLE void applyQuickLayout(AssignmentEntry::Mode mode, int number, const QString& screenId);
    void setQuickLayoutSlot(AssignmentEntry::Mode mode, int number, const QString& layoutId);
    void setQuickLayoutSlot(const QString& modeId, int number, const QString& layoutId);
    void setAllQuickLayoutSlots(AssignmentEntry::Mode mode, const QHash<int, QString>& slots);
    void setAllQuickLayoutSlots(const QString& modeId, const QHash<int, QString>& slots);

    /// One quick-slot change for @ref applyQuickLayoutSlotEdits. An empty
    /// @c layoutId clears the slot. Set @c modeId to target a custom placement
    /// mode. Leave it empty to use @c mode.
    struct QuickSlotEdit
    {
        AssignmentEntry::Mode mode = AssignmentEntry::Snapping;
        int slot = 0;
        QString layoutId;
        QString modeId = {};

        QString effectiveModeId() const
        {
            return modeId.isEmpty() ? modeToWireString(mode) : modeId;
        }
    };

    /// Apply a batch of quick-slot edits and persist quicklayouts.json once
    /// under an advisory file lock with 3-way merge. Rolls back in-memory
    /// changes and returns false if the write fails or is refused.
    [[nodiscard]] bool applyQuickLayoutSlotEdits(const QList<QuickSlotEdit>& edits);

    /// quicklayouts.json when its last write failed because another program
    /// held the lock of the file, else empty.
    QString quickLayoutsFileInUse() const
    {
        return m_quickLayoutsLockTimedOut ? quickLayoutsFilePath() : QString();
    }

    bool quickLayoutsLoadFailed() const
    {
        return m_quickLayoutsLoadFailed;
    }
    bool quickLayoutsBlankFile() const
    {
        return m_quickLayoutsBlankFile;
    }
    /// What the registry wrote to quicklayouts.json since the last call, or an empty object.
    QJsonObject takeWrittenQuickLayouts()
    {
        return std::exchange(m_writtenQuickLayouts, {});
    }
    /// What the registry wrote to layout-settings.json since the last call, or an empty object.
    QJsonObject takeWrittenLayoutSettings()
    {
        return m_layoutSettings.takeWrittenDocument();
    }
    bool layoutSettingsLoadFailed() const
    {
        return m_layoutSettings.loadFailed();
    }

    /// Update @c hiddenFromSelector for manual layout @p id in
    /// layout-settings.json (locked + 3-way merged) without copying a system
    /// layout file. Returns false if @p id is unknown or the sidecar write fails.
    [[nodiscard]] bool setLayoutHidden(const QUuid& id, bool hidden);
    /// Update @c autoAssign for manual layout @p id in layout-settings.json
    /// (locked + 3-way merged) without copying a system layout file.
    [[nodiscard]] bool setLayoutAutoAssign(const QUuid& id, bool enabled);
    struct LayoutFlags
    {
        std::optional<bool> hidden;
        std::optional<bool> autoAssign;
        std::optional<int> aspectRatioClass;
    };
    /// Change the given flags with one save, all of them or none. A layout of the
    /// system gets a file of the user only for a new aspect ratio.
    [[nodiscard]] bool setLayoutFlags(const QUuid& id, const LayoutFlags& flags);
    /// Update @c aspectRatioClass for manual layout @p id and persist the
    /// layout file under its file lock.
    [[nodiscard]] bool setLayoutAspectRatioClass(const QUuid& id, int aspectRatioClass);

    /// Begin watching layouts/, quicklayouts.json, and layout-settings.json
    /// for external edits. Idempotent. Also started automatically by
    /// @ref loadLayouts and @ref loadAssignments while live reload is enabled.
    void startWatching();
    /// Stop all filesystem watchers cleanly (used during runtime teardown).
    void stopWatching();
    /// Enable or disable automatic watcher installation on load (default true).
    void setLiveReload(bool enabled);
    /// While @p held is true, a file that changes is not read. The watchers stay, and
    /// they still follow the files. A release reads nothing: call reloadChangedFiles().
    void setReloadHeld(bool held);
    /// Read the layouts, the quick slots and the layout settings again now, also
    /// without a watcher or while the reload is held. Emits only what changed. Does
    /// nothing before the first loadLayouts(). With @p onlyWhileReleased, it stops
    /// when a slot holds the reload.
    void reloadChangedFiles(bool onlyWhileReleased = false);
    /// Test-only: override the watcher debounce interval in milliseconds.
    void setWatchDebounceForTest(int ms);

    QHash<int, QString> quickLayoutSlots(AssignmentEntry::Mode mode) const
    {
        return quickLayoutSlots(modeToWireString(mode));
    }
    QHash<int, QString> quickLayoutSlots(const QString& modeId) const
    {
        return m_quickLayoutSlots.value(modeId);
    }
    QString quickLayoutSlot(AssignmentEntry::Mode mode, int slot) const
    {
        return quickLayoutSlot(modeToWireString(mode), slot);
    }
    QString quickLayoutSlot(const QString& modeId, int slot) const
    {
        return m_quickLayoutSlots.value(modeId).value(slot);
    }
    QStringList quickLayoutSlotModes() const
    {
        QStringList modes = m_quickLayoutSlots.keys();
        modes.sort();
        return modes;
    }

    // ─── Layout cycling ───────────────────────────────────────────────────

    Q_INVOKABLE void cycleToPreviousLayout(const QString& screenId);
    Q_INVOKABLE void cycleToNextLayout(const QString& screenId);

    /// Commit @p templateId as @p screenId's scrolling template on the
    /// screen's OWN desktop (the template twin of applyLayoutToScreen's
    /// per-screen commit; quick slots and the picker route here). Refuses
    /// an empty screen, a malformed id, or an id the wired store does not
    /// know. Impl beside applyLayoutToScreen.
    bool applyScrollingTemplateToScreen(const QString& screenId, const QString& templateId);

    /// Drop @p id from every assignment rule's @c SetSnappingLayout and
    /// @c SetScrollingTemplate actions, and from every quick-slot map.
    /// Both deletion flows drive this id-keyed scrub: layout deletion
    /// (removeLayout calls it) and native template deletion (the D-Bus delete
    /// verb calls it; the two id namespaces are disjoint UUID sets, so one
    /// walk is exact for both).
    /// A rule that still carries meaningful intent (an Autotile engine-mode,
    /// a preserved tilingAlgorithm, or the other surviving layout slot) is
    /// rebuilt with only the referencing slots cleared — the mode + remaining
    /// intent survives, preserving mode-toggle losslessness. A rule left with
    /// nothing but a default (Snapping) engine-mode and no payload is dropped
    /// entirely. The quick-slot sweep spans every mode's slot map (disjoint id
    /// namespaces again) and rewrites quicklayouts.json when it removes
    /// anything. Returns true if an assignment or any quick slot changed. When a
    /// file is not written, nothing changes, the result is false, and
    /// @p isWritten is false.
    bool purgeLayoutIdFromAssignments(const QString& layoutId, bool* isWritten = nullptr);

    // ─── Built-in layouts ─────────────────────────────────────────────────

    Q_INVOKABLE void createBuiltInLayouts();
    QVector<Layout*> builtInLayouts() const;

    // ─── Context (desktop / activity) ─────────────────────────────────────

    Q_INVOKABLE int currentVirtualDesktop() const override
    {
        return m_currentVirtualDesktop;
    }
    Q_INVOKABLE QString currentActivity() const override
    {
        return m_currentActivity;
    }
    void setCurrentVirtualDesktop(int desktop)
    {
        m_currentVirtualDesktop = desktop;
    }
    /// This screen's current virtual desktop, resolved through the injected
    /// provider (the daemon wires it to the VirtualDesktopManager — ONE
    /// authority, no push-updated mirror to lag) and falling back to the
    /// global m_currentVirtualDesktop when no provider is installed
    /// (KCM/editor-hosted registries) or the provider has no answer (#648).
    int currentVirtualDesktopForScreen(const QString& screenId) const override
    {
        if (m_currentVirtualDesktopProvider) {
            if (const auto desktop = m_currentVirtualDesktopProvider(screenId); desktop && *desktop >= 1) {
                return *desktop;
            }
        }
        return m_currentVirtualDesktop;
    }
    /// Inject the per-screen desktop resolver above. Same pattern and
    /// main-thread contract as @ref setScreenOrientationProvider; the daemon
    /// installs it at service init and clears it before teardown.
    void setCurrentVirtualDesktopProvider(std::function<std::optional<int>(const QString& screenId)> provider)
    {
        m_currentVirtualDesktopProvider = std::move(provider);
    }
    void setCurrentActivity(const QString& activity)
    {
        m_currentActivity = activity;
    }

    // ─── Autotile layout overrides (per-algorithm user overrides) ─────────

    /// Replaces each setting of the algorithm. A caller that changes only some of them
    /// calls rereadLayoutSettingsAfterFailure() before loadAutotileOverrides().
    bool saveAutotileOverrides(const QString& algorithmId, const QJsonObject& overrides);
    /// Read the settings file again after a failed read, because another program can
    /// have repaired it. This can replace the objects of the layouts. The functions
    /// here that take an ID and write call it. Another caller needs it before it reads
    /// the layout or the settings that its write starts from.
    void rereadLayoutSettingsAfterFailure();
    QJsonObject loadAutotileOverrides(const QString& algorithmId) const override;

    /// Seed curated default picker visibility into the sidecar, but ONLY on a
    /// fresh install — when layout-settings.json does not exist. @p defaults is keyed exactly as the
    /// sidecar (manual layouts by UUID, algorithms by "autotile:<id>"). Existing
    /// installs are never reseeded. Call before @ref loadLayouts so the merge
    /// picks up the seeded entries.
    void seedDefaultLayoutSettingsIfFresh(const QJsonObject& defaults);

    /// Current entry count in the @ref resolveAssignmentEntry hot-path cache.
    /// Used by tests to verify the cache populates and invalidates against
    /// rule-set revision bumps. Not for production callers — the value
    /// drifts as cursor-move resolves come in. Return type is `int` because
    /// the cache is bounded at 256 entries (`kMaxEntries` in the shared
    /// @ref resolveCachedContext template below), well within `int` range —
    /// keeps test assertions free of the `qsizetype` `int` widening dance.
    [[nodiscard]] int contextResolveCacheSize() const
    {
        return static_cast<int>(m_contextResolveCache.size());
    }

Q_SIGNALS:
    // layoutAdded / layoutRemoved / activeLayoutChanged / layoutAssigned are
    // inherited from IZoneLayoutRegistry - declared on the interface so
    // consumers that target the contract can connect without depending on
    // the concrete class. Emit sites still live in this TU and reach the
    // inherited signal via Q_OBJECT's metaobject chain.
    void layoutsChanged();
    void layoutDirectoryChanged();
    void layoutsLoaded();
    void layoutsSaved();
    /// Emitted when quick-layout slots change from a local edit or an external
    /// quicklayouts.json reload. Never emitted on a no-op reload.
    void quickLayoutSlotsChanged();
    /// The registry read a good layout-settings.json, also one with no change, or
    /// found none. @p wrong has the values that it did not take.
    /// It comes during the read, so a slot must not call the registry.
    void layoutSettingsFileRead(const QList<PhosphorZones::WrongSetting>& wrong);
    /// The same for quicklayouts.json
    void quickLayoutsFileRead(const QList<PhosphorZones::WrongSetting>& wrong);
    /// Emitted when layout-settings.json changes from a local edit or an
    /// external reload. Never emitted on a no-op reload.
    void layoutSettingsChanged();
    /// The rules changed, and not through this registry: the rules editor, a
    /// reload of the rule file, a client. The writer of such an edit moves no
    /// windows, so the receiver must do it. The session switches that the edit
    /// ends are gone already, and layoutAssigned for them comes after this.
    /// @p contexts has the screen and the desktop of each changed rule that
    /// can change the mode or the layout, for the current activity. An empty screen
    /// is each screen, and desktop 0 is each desktop. It also has the contexts of the
    /// session switches that the edit ends.
    void outsideRuleEdit(const QSet<QPair<QString, int>>& contexts);

private:
    class LayoutScanStrategy;

    /// Post-construction setup: path validation, evaluator binding, signal
    /// wiring.
    void initCommon();

    /// Own @p layout and save its later changes.
    void adoptLayout(Layout* layout);
    void ensureLayoutDirectory();
    QStringList layoutSearchDirectories() const;
    QStringList scanLayoutsFromDirectories(const QStringList& directories, QVector<Layout*>& outLayouts,
                                           QSet<QString>& outFailedPaths,
                                           QVector<QPair<Layout*, QString>>* outReissued = nullptr) const;
    QStringList reloadLayoutsFromWatcher(bool reloadSettings = true, bool settingsAlreadyChanged = false);
    /// Another program deleted the layouts of @p before that the registry does not have now. As in
    /// removeLayout(), this comes while their objects exist and before the choice of a new active layout.
    void announceGoneLayouts(const QVector<Layout*>& before);
    /// Read the layouts now, through the watcher when there is one.
    void readLayoutFilesNow();
    /// A layout whose screens or desktops the registry moves itself, in a batch of the layout.
    struct MovedLayout
    {
        QPointer<Layout> layout;
        bool wasDirty = false;
    };
    /// Changes the object of a layout file and returns whether it did. It must own what it uses.
    using LayoutFileEdit = std::function<bool(QJsonObject&)>;
    /// End the batches of @p moved, which announces the edits and saves the layouts. While the
    /// reload is held, a save would write the layouts of memory over a change of another program.
    /// The files then get the same move apart, through @p moveFile, and nothing is read. A file
    /// that cannot be written keeps its copy of @p moveFile for later.
    void finishLayoutMoves(const QList<MovedLayout>& moved, const LayoutFileEdit& moveFile);
    [[nodiscard]] bool hasUserFile(const Layout& layout) const;
    /// Write the file at @p path when @p edits change its object. False when the file could not be read or written.
    [[nodiscard]] bool editLayoutFile(const QString& path, const QList<LayoutFileEdit>& edits);
    /// The layouts of the memory, with new objects where a setting changed since @p before.
    [[nodiscard]] QVector<Layout*> layoutsWithNewSettings(const LayoutSettingsStore& before);
    /// @p layout, or a new object when a setting of it changed since @p before.
    [[nodiscard]] Layout* withNewSettings(Layout* layout, const LayoutSettingsStore& before);
    /// Add the layouts of the memory that have no file yet to @p read. Such a layout has no zones, or its first save
    /// failed. Its missing file does not mean that another program deleted it.
    void keepLayoutsWithoutFile(QVector<Layout*>& read, const LayoutSettingsStore& before);
    /// Puts the layouts whose save or whose move waits in the place of those that a scan read from the files.
    void keepWaitingLayouts(QVector<Layout*>& read, const LayoutSettingsStore& before);
    /// Whether another program deleted the file of @p layout.
    [[nodiscard]] bool isFileGone(const Layout& layout) const;
    /// Take @p merged, which has settings of another program that a write of the runtime found in the file.
    void absorbLayoutSettings(LayoutSettingsStore merged);
    void ensureSidecarWatcher();
    void ensureLayoutDirWatcher();
    void onSidecarFilesChanged(const QStringList& paths);
    void reloadLayoutSettingsFromWatcher();
    void scheduleDeferredSettingsReload();
    /// The content of the file of the system, when a layout with @p id can come from it.
    static std::optional<QJsonObject> readSystemLayout(const QUuid& id, const QString& systemPath);
    Layout* restoreSystemLayout(const QUuid& id, const QString& systemPath);
    /// The file of the user for @p layout: the one that it comes from, which can have
    /// each name, or the one with the name of its ID.
    QString userFilePath(const Layout& layout) const;
    /// Whether the file belongs to a layout with an ID that is not @p id.
    [[nodiscard]] bool isFileOfAnother(const QString& path, const QUuid& id) const;
    /// The files of the user that have the ID now, in the order of the load, without
    /// the ones of another layout.
    [[nodiscard]] QStringList userFilesWithId(const QUuid& id) const;
    /// The file that the layout comes from, or empty for one of the system, or when
    /// another layout has it now.
    [[nodiscard]] QString userSourcePath(const Layout& layout) const;
    struct RemovedFile
    {
        QString path;
        QByteArray content;
    };
    /// Delete each file of the user with the layout. Null when one stays, and then all
    /// of them are there again.
    std::optional<QList<RemovedFile>> removeUserFiles(const Layout& layout);
    void restoreUserFiles(const QList<RemovedFile>& files);
    QString quickLayoutsFilePath() const;
    QString layoutSettingsFilePath() const;
    /// Saves @p settings, but not while the conversion of older settings is
    /// due. The conversion keeps a file that exists.
    bool writeLayoutSettings(LayoutSettingsStore& settings);
    void readLayoutSettingsFile(bool* changed = nullptr);
    bool readQuickLayouts();
    bool writeQuickLayouts();
    /// The flags of the settings file. The aspect ratio is not one of them.
    bool updateLayoutSettings(const QUuid& id, const LayoutFlags& flags);
    std::optional<QString> normalizeQuickSlotLayoutId(const QString& modeId, const QString& layoutId,
                                                      bool requireLoadedLayouts) const;
    Layout* cycleLayoutImpl(const QString& screenId, int direction);
    bool shouldSkipLayoutAssignment(const QString& layoutId, const QString& context) const;
    void emitLayoutAssigned(const QString& screenId, int virtualDesktop, const QString& layoutId);
    /**
     * @brief Commit a targeted per-screen layout switch (from a quick-slot
     * shortcut, layout cycle, or any caller that wants to change ONLY the
     * named screen - not fan activeLayoutChanged across every screen).
     *
     * Writes the per-desktop assignment for @p screenId with empty activity
     * (so D-Bus/KCM lookups using empty activity see the entry), clears any
     * stale activity-keyed assignment that would shadow it in the cascade,
     * then updates the global active-layout pointer under a QSignalBlocker
     * so @ref activeLayoutChanged does NOT fire - preventing resnap on the
     * other screens. Equivalent to the write+update pattern both
     * applyQuickLayout and cycleLayoutImpl were open-coding before the
     * extraction.
     */
    /// @return true when the assignment was applied. A Scrolling-mode screen
    /// is REFUSED outright (returns false without writing anything): since the
    /// native-template pivot a manual Layout* is neither a placement nor a
    /// template on such a screen, so applying one would either flip the screen
    /// off the scrolling engine or clear its template. Templates are committed
    /// through @ref applyScrollingTemplateToScreen instead.
    bool applyLayoutToScreen(const QString& screenId, Layout* layout);

    // ─── Rule-backed assignment resolution ────────────────────────────────
    // The unified RuleStore is the single source of truth for every
    // per-context assignment. These helpers translate the legacy
    // AssignmentEntry API onto the rule store + evaluator.

    /// Resolve the AssignmentEntry for a context by evaluating a windowless
    /// WindowQuery through the RuleEvaluator and reading the engine-mode /
    /// layout / tiling action slots of the resolved action set. The winner of
    /// each slot is the highest-priority matching rule (priority wins, ties by
    /// list order). Returns nullopt when no rule of any shape fills any of the
    /// four assignment slots, so a genuine miss stays distinguishable and
    /// routes to the gated default. @p screenId is taken verbatim — connector / VS fallback is
    /// the caller's (layoutForScreen) retry loop.
    ///
    /// @p shape is the screen shape the query is stamped with, read ONCE by the
    /// public entry point for the screen it was asked about. A fallback retry
    /// passes the same shape for the physical id, so a shape condition always
    /// describes the screen being resolved (a virtual screen's own share), never
    /// the physical panel the retry borrows assignments from. @p tiledCount gets
    /// the same treatment (see @ref tiledWindowCount): the physical id of a
    /// split monitor has no tiling state of its own, so a count read per try
    /// would turn the virtual screen's count into "unknown" on the retry.
    ///
    /// Hot-path cache: the result is memoized in @c m_contextResolveCache keyed
    /// by (screenId, virtualDesktop, activity) plus a
    /// "twc:N|or:<token>|sz:WxH|cs:<token>" composite of the tiled-window
    /// count, the screen shape (orientation and device-pixel size) and the
    /// color scheme (each empty when unknown), so a count, rotation, mode or
    /// palette change yields a fresh entry rather than a stale hit while steady
    /// callers keep hitting the cache. The cache is invalidated
    /// lazily by comparing the bound rule set's monotonic
    /// @c RuleSet::revision() against the snapshot taken on the last
    /// insert — a mismatch clears the whole map before falling through to the
    /// linear walk. No explicit signal-time clear is required: a real edit
    /// bumps the revision (see @c RuleSet::setRules), so the next
    /// resolve sees the bump and re-populates. A soft cap (256 entries — the
    /// @c kMaxEntries constant in the shared @ref resolveCachedContext template,
    /// applied uniformly to every context cache) guards against pathological
    /// growth from clients probing unique
    /// non-existent tuples; on overflow the cache is cleared entirely (the
    /// next walk re-seeds it cleanly). 256 sits comfortably above any
    /// realistic live (screens × desktops × activities) footprint and far
    /// below any heap-pressure concern.
    ///
    /// Thread-affinity: like the rest of @c LayoutRegistry, this method
    /// (and the cache it mutates through @c mutable members) must only be
    /// called on the registry's owner thread (typically the main Qt thread).
    /// The cache itself takes no lock; concurrent calls are not supported.
    std::optional<AssignmentEntry> resolveAssignmentEntry(const QString& screenId, int virtualDesktop,
                                                          const QString& activity, const ScreenShape& shape,
                                                          const std::optional<int>& tiledCount) const;
    /// The entry that @p slots give: the engine-mode rule or else the default of the context, with the layouts.
    AssignmentEntry entryFromSlots(const RuleSlotResolution& slots, const QString& screenId, int virtualDesktop,
                                   const QString& activity, const ScreenShape& shape) const;
    /// The query with everything that the assignment cascade stamps.
    PhosphorRules::WindowQuery assignmentQuery(const QString& screenId, int virtualDesktop, const QString& activity,
                                               const ScreenShape& shape, const std::optional<int>& tiledCount) const;

    /// The tiled-window count @ref m_tiledWindowCountProvider reports for
    /// @p screenId in this context, or nullopt when the provider is unset or
    /// the screen is not actively tiling. A connector name the provider does
    /// not know is asked again under its stable identifier, so a caller that
    /// names the screen by connector still sees the count the engines keep
    /// under the stable id, including on the fallback chain's stable-id retry.
    /// A virtual-screen id is never a connector name and is asked only as
    /// given. Every public entry point that reaches @ref resolveAssignmentEntry
    /// takes this reading ONCE for the screen it was asked about, beside
    /// @ref screenShape, and hands it to every fallback try.
    std::optional<int> tiledWindowCount(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// @ref assignmentIdForScreen, @ref scrollingTemplateForContext and
    /// @ref rulesVisibleActiveLayoutId with the screen shape and the tiled-window
    /// count already read, so a resolver that folds the shape into its own key
    /// resolves the active layout against that same reading. The public forms
    /// read both and delegate.
    QString assignmentIdForScreen(const QString& screenId, int virtualDesktop, const QString& activity,
                                  const ScreenShape& shape, const std::optional<int>& tiledCount) const;
    ScrollingTemplate scrollingTemplateForContext(const QString& screenId, int virtualDesktop, const QString& activity,
                                                  const ScreenShape& shape, const std::optional<int>& tiledCount) const;
    QString rulesVisibleActiveLayoutId(const QString& screenId, int virtualDesktop, const QString& activity,
                                       const ScreenShape& shape, const std::optional<int>& tiledCount) const;

    /// True if a rule whose match is exactly the context shape
    /// (context-only All{ScreenId==,VirtualDesktop==,Activity==} for the
    /// pinned dims) exists in the rule set — carrying ANY assignment-family
    /// action (a layout-only rule counts; see the note on
    /// @ref findExactContextRule). A disabled rule still counts.
    bool hasExactContextRule(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// Find the exact-shape context rule for a (screen, desktop, activity)
    /// tuple, or nullptr if none exists. The returned pointer aliases into the
    /// borrowed rule set and is valid only until the next rule-set mutation.
    /// This is the single exact-shape scan — @ref exactContextRuleId and
    /// @ref hasExactContextRule are thin wrappers. The entry of a context can
    /// have slots of several rules, so @ref exactContextEntry and the writers do
    /// not read it from this rule alone.
    /// Of several such rules, the one in effect counts: the enabled one with
    /// the highest priority. A disabled rule counts when no enabled one matches
    /// (so an upsert updates it rather than appending a duplicate). The scan rejects
    /// any match carrying a window-property leaf — only a pure context-only
    /// match is an exact context rule. NOTE: the scan also claims
    /// a LAYOUT-ONLY rule (one with no SetEngineMode action); an explicit
    /// KCM assignment for that tuple then rebuilds it as a full
    /// assignment-slot rule — deliberate, since an explicit per-context assignment owns its
    /// tuple, but it does mean a hand-authored "set the layout without
    /// forcing the mode" rule loses that property on the next KCM write.
    const PhosphorRules::Rule* findExactContextRule(const QString& screenId, int virtualDesktop,
                                                    const QString& activity) const;

    /// True when @p entry is a payload-less Snapping resolution anchored by
    /// an ENABLED exact-context rule carrying a SetEngineMode action — the
    /// Monitors page's mode-only pin. Shared by assignmentIdForScreen and
    /// assignmentEntryForScreen so the two cascade visitors settle
    /// identically (see the definition for the full rationale).
    bool hasExplicitSnappingModePin(const QString& screenId, int virtualDesktop, const QString& activity,
                                    const AssignmentEntry& entry) const;
    /// The entry of the cascade without its default. @p matched, when given, gets
    /// the ID of the screen that has the assignment.
    std::optional<AssignmentEntry> assignedEntry(const QString& screenId, int virtualDesktop, const QString& activity,
                                                 const ScreenShape& shape, const std::optional<int>& tiledCount,
                                                 QString* matched = nullptr) const;

    /// The stored-cascade walk behind both storedAssignmentIdForScreen and
    /// assignmentIdForScreen. Returns a DISENGAGED optional for a genuine
    /// cascade miss and an ENGAGED one for a hit — including an engaged
    /// EMPTY string when the chain settles on an explicit mode-only Snapping
    /// pin (which has no layout identity to report). The two states must stay
    /// distinguishable: assignmentIdForScreen appends the level-1 default
    /// tail, and collapsing "settled empty" into "miss" would make an
    /// explicit Snapping pin report the default tier's autotile id.
    std::optional<QString> resolveStoredAssignmentId(const QString& screenId, int virtualDesktop,
                                                     const QString& activity, const ScreenShape& shape,
                                                     const std::optional<int>& tiledCount) const;

    /// Find the id of the exact-shape context rule for a (screen, desktop,
    /// activity) tuple, or a null QUuid if none exists.
    QUuid exactContextRuleId(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// Upsert a context assignment rule: replace the exact-shape rule if one
    /// exists, else add a new one. Persists through the store.
    ///
    /// @return true when a write was issued to the store. An assignment that is
    /// stored and in effect already returns FALSE without a write, because each
    /// write drops the context caches and rewrites rules.json.
    ///
    /// The return reports whether the STORE was written. Callers must NOT gate
    /// @c layoutAssigned on it: that signal is the sole trigger for
    /// updateEngineScreens() and updateLayoutFilter(), so an idempotent
    /// re-apply issued precisely to force a re-derive must still fan out.
    /// Gating it is what broke the scrolling-to-snapping restore once already.
    bool upsertAssignmentRule(const QString& screenId, int virtualDesktop, const QString& activity,
                              const AssignmentEntry& entry);

    // ─── Session layer (layoutregistry_session.cpp) ───────────────────────

    /// The entry an assignment write starts from, so that the fields it
    /// does not name survive: the session entry for exactly this tuple when
    /// the write goes to the session layer and one exists, else the saved
    /// exact-context rule, else an empty entry.
    AssignmentEntry seedEntryForWrite(const QString& screenId, int virtualDesktop, const QString& activity) const;
    /// What a clear of an assignment did.
    enum class Erased {
        Nothing, ///< There was nothing to remove.
        Removed,
        Refused, ///< The save was refused, and the scope undoes it (LayoutSwitchScope::RefusedSave::Undo).
    };
    /// Write @p entry to the session layer or to the rule store, as
    /// sessionLayoutSwitchActive() selects. False when the save was refused and
    /// the scope undoes it (LayoutSwitchScope::RefusedSave::Undo).
    bool writeAssignment(const QString& screenId, int virtualDesktop, const QString& activity,
                         const AssignmentEntry& entry);
    /// Remove the assignment of exactly this tuple from the layer that
    /// writeAssignment would write.
    Erased eraseAssignment(const QString& screenId, int virtualDesktop, const QString& activity);
    /// The most specific session entry that covers the context, or nullptr.
    const AssignmentEntry* sessionAssignmentFor(const QString& screenId, int virtualDesktop,
                                                const QString& activity) const;
    /// Apply the session entry that covers the context to @p rules, the
    /// result of the rule cascade. Returns @p rules unchanged when no session
    /// entry covers the context.
    std::optional<AssignmentEntry> applySessionAssignment(const QString& screenId, int virtualDesktop,
                                                          const QString& activity, const ScreenShape& shape,
                                                          std::optional<AssignmentEntry> rules) const;
    /// Drop each session entry on @p screenId whose key covers the tuple.
    /// Returns the (screen, desktop) pairs dropped. Desktop 0 is a pair for
    /// every desktop.
    QSet<QPair<QString, int>> dropSessionAssignmentsCovering(const QString& screenId, int virtualDesktop,
                                                             const QString& activity);
    /// Emit layoutAssigned for each pair of @p dropped, but not for the pair
    /// that the caller announces itself.
    void announceDroppedSessionAssignments(QSet<QPair<QString, int>> dropped, const QString& writtenScreenId,
                                           int writtenDesktop);
    /// Drop each session entry that names @p layoutId as its snapping layout
    /// or scrolling template. Returns the (screen, desktop) pairs dropped.
    QSet<QPair<QString, int>> dropSessionAssignmentsNaming(const QString& layoutId);
    /// The rules of the set that can change the mode or the layout of a
    /// context.
    QHash<QUuid, PhosphorRules::Rule> placementRulesById() const;
    /// The ids of the rules of @p rules whose order counts, in the order of
    /// the set. A rule that is off is not in it, and neither is one that only
    /// turns off a mode.
    QList<QUuid> ruleOrder(const QHash<QUuid, PhosphorRules::Rule>& rules) const;
    /// rulesChanged handler: update the snapshot, and when the change is not
    /// the registry's own, drop the session entries that each changed rule
    /// covers.
    void onRulesChangedForSession();
    /// Set the mode of each session entry that @p shouldFlip selects to
    /// @p target. Returns the (screen, desktop) pairs changed.
    QSet<QPair<QString, int>> flipSessionAssignmentModes(AssignmentEntry::Mode target,
                                                         const std::function<bool(const AssignmentEntry&)>& shouldFlip);

    /// Take the assignment from each enabled rule of exactly this tuple, or from
    /// the disabled one when none is enabled. A rule with other actions keeps
    /// them, and one without is removed.
    Erased removeAssignmentRule(const QString& screenId, int virtualDesktop, const QString& activity);

    /// Shared driver behind the @c setAll*Assignments setters: assign each
    /// changed entry of the list, clear the contexts of the family that are not
    /// in it, commit once and emit @c layoutAssigned per (screen, desktop).
    /// Only ever instantiated from layoutregistry_batch.cpp, where it is
    /// defined and its parameters are described.
    template<typename KeyT, typename DecodeFn, typename ValidFn, typename FamilyFn, typename EmitFn>
    void applyBatchAssignments(const QHash<KeyT, QString>& assignments, DecodeFn decode, ValidFn valid,
                               FamilyFn familyMatches, EmitFn emitDesktop, const char* label);

    /// Synthesize the level-1 global default into an AssignmentEntry,
    /// IGNORING the global suppress setting. Three-tier precedence:
    ///   1. snapping-preferred provider (true → return Snapping with
    ///      possibly-empty layout, suppressing the autotile fallthrough
    ///      so users in snapping mode don't see autotile OSD content);
    ///   2. snap-id provider (non-empty → return Snapping with that id);
    ///   3. autotile provider (non-empty → return AutoTile with that
    ///      algorithm).
    /// Returns a default-constructed (invalid) entry when no provider
    /// has a value. The "raw" sibling of @ref resolveDefaultAssignmentEntry —
    /// used directly only by the per-context "allow" override, which must
    /// force the default through even when the global suppress gate is on.
    AssignmentEntry resolveDefaultAssignmentEntryRaw() const;

    /// Resolve the level-1 global default into an AssignmentEntry on
    /// cascade-miss, HONORING the global suppress setting. When the
    /// default-assignment-suppressed provider (see
    /// @ref setDefaultAssignmentSuppressedProvider) returns true, yields a
    /// default-constructed (invalid) entry — no synthesized default. Otherwise
    /// delegates to @ref resolveDefaultAssignmentEntryRaw.
    AssignmentEntry resolveDefaultAssignmentEntry() const;

    /// Resolve the level-1 default for a specific context, applying the
    /// per-context @c DefaultLayoutAssignment override (if any) over the global
    /// suppress baseline. A `false` override returns an invalid entry (suppress
    /// this context), a `true` override returns @ref resolveDefaultAssignmentEntryRaw
    /// (force the default through), and no override defers to
    /// @ref resolveDefaultAssignmentEntry (follow the global setting). This is
    /// the single cascade-miss tail every per-context resolver routes through so
    /// the override and the global gate can never drift between call sites.
    /// @p shape is the caller's single reading (see @ref resolveAssignmentEntry).
    AssignmentEntry resolveDefaultAssignmentEntryForContext(const QString& screenId, int virtualDesktop,
                                                            const QString& activity, const ScreenShape& shape) const;

    /// @ref resolveContextDefaultAssignment with the screen shape already read,
    /// for the cascade-miss tail above. The public form reads the shape and
    /// delegates here.
    std::optional<bool> resolveContextDefaultAssignment(const QString& screenId, int virtualDesktop,
                                                        const QString& activity, const ScreenShape& shape) const;

    /// True iff ANY enabled assignment-family rule matches the (screen,
    /// desktop, activity) context — an engine-mode rule, a layout-only
    /// rule, or an algorithm-only rule all count (the implementation asks
    /// resolveAssignmentEntry, which resolves per slot). Any of them is an
    /// explicit authored intent for the context, so any of them overrides
    /// the global suppress setting (the context is managed, never
    /// suppressed). Mirrors the connector /
    /// virtual-screen fallback chain of @ref assignmentIdForScreen so a rule
    /// keyed by the physical/connector id still matches a virtual-screen query.
    bool hasMatchingAssignmentRule(const QString& screenId, int virtualDesktop, const QString& activity) const;

    /// Lookup key for the context-resolver caches below. Hoisted to
    /// PhosphorZones/ContextResolveKey.h (a self-contained value type with
    /// its own qHash); the alias keeps existing qualified uses compiling.
    using ContextResolveKey = PhosphorZones::ContextResolveKey;

    /// Shared revision-invalidated memoization for the cached context
    /// resolvers (@ref resolveAssignmentEntry, @ref resolveContextGaps,
    /// @ref resolveContextLocked, @ref resolveContextDefaultAssignment,
    /// @ref resolveContextOsdEnabled, @ref resolveContextDragSelectorEnabled,
    /// @ref resolveContextOverlay). The two
    /// per-engine param resolvers (@ref resolveContextTilingParams,
    /// @ref resolveContextScrollingParams) are deliberately uncached.
    /// Drops @p cache wholesale whenever the rule
    /// set's monotonic revision moves past @p cacheRevision, returns a cached
    /// hit, else runs @p compute, then soft-caps the cache at 256 entries —
    /// dropping the whole cache on overflow rather than evicting one key, which
    /// keeps the structure simple and lets the next walk re-seed cleanly — and
    /// stores the result (a @c nullopt / false value is cached too, so a genuine
    /// miss pays the walk once per revision, not on every cursor frame). Callers
    /// that must short-circuit on a null evaluator do so BEFORE calling this.
    template<typename V, typename ComputeFn>
    V resolveCachedContext(QHash<ContextResolveKey, V>& cache, quint64& cacheRevision, const QString& screenId,
                           int virtualDesktop, const QString& activity, const QString& mode, ComputeFn&& compute) const
    {
        const quint64 revision = m_ruleStore->ruleSet().revision();
        if (revision != cacheRevision) {
            cache.clear();
            cacheRevision = revision;
        }
        const ContextResolveKey key{screenId, virtualDesktop, activity, mode};
        const auto cached = cache.constFind(key);
        if (cached != cache.constEnd()) {
            return cached.value();
        }
        V value = compute();
        constexpr qsizetype kMaxEntries = 256;
        if (cache.size() >= kMaxEntries) {
            cache.clear();
        }
        cache.insert(key, value);
        return value;
    }

    /// Cache of @ref resolveAssignmentEntry's rule-derived resolution keyed by
    /// context tuple. A @c nullopt value caches a genuine cascade miss (no rule
    /// filled any slot) — so a missed lookup pays the linear walk exactly once
    /// per rule-set revision, not three times per cursor-move (the
    /// connector / virtual-screen fallback chain in
    /// @ref assignmentEntryForScreen drives the same miss into three lookups).
    mutable QHash<ContextResolveKey, std::optional<RuleSlotResolution>> m_contextResolveCache;
    /// The rule-set revision the cache contents are valid for. The cache is
    /// dropped wholesale whenever this no longer matches
    /// @c m_ruleStore->ruleSet().revision() — see @ref resolveAssignmentEntry.
    mutable quint64 m_contextResolveCacheRevision = 0;

    /// Hot-path cache for @ref resolveContextGaps, keyed and revision-invalidated
    /// exactly like @c m_contextResolveCache. Separate cache because gaps read a
    /// per-slot ResolvedActions walk (not the single-winner assignment walk),
    /// and the geometry path resolves the same (screen, desktop, activity) tuple
    /// twice per op (padding + outer gaps) — and N× inside a multi-zone snap —
    /// so memoizing collapses those repeats to one walk per rule-set revision.
    mutable QHash<ContextResolveKey, ContextGapOverride> m_contextGapCache;
    mutable quint64 m_contextGapCacheRevision = 0;

    /// Hot-path cache for @ref resolveContextLocked, keyed and
    /// revision-invalidated exactly like @c m_contextGapCache. The lock check
    /// runs on overlay/selector updates (per cursor-move while a selector is
    /// open) as well as every layout-switch attempt, so memoizing the per-slot
    /// walk collapses repeats to one walk per rule-set revision.
    mutable QHash<ContextResolveKey, bool> m_contextLockCache;
    mutable quint64 m_contextLockCacheRevision = 0;

    /// Hot-path cache for @ref resolveContextDefaultAssignment, keyed and
    /// revision-invalidated exactly like @c m_contextLockCache. The override is
    /// read on every cascade-miss in @ref assignmentEntryForScreen /
    /// @ref assignmentIdForScreen (and their connector / virtual-screen retries),
    /// so memoizing the per-slot walk collapses repeats to one walk per rule-set
    /// revision. A @c std::nullopt value (no override rule) is cached too.
    mutable QHash<ContextResolveKey, std::optional<bool>> m_contextDefaultAssignmentCache;
    mutable quint64 m_contextDefaultAssignmentCacheRevision = 0;

    /// Shared body of the single-slot boolean resolvers (OSD, drag selector):
    /// the highest-priority matching context rule carrying @p actionType fills
    /// the slot, with the lock resolver's structural exclusions and the
    /// activeLayout / screen-shape / color-scheme stamping.
    /// Impl in layoutregistry_contextresolve.cpp. Declared HERE, inside the
    /// member run, on purpose: it sits beside the two cache/revision pairs
    /// it is handed, which is the ownership the file-order convention
    /// encodes — do not "fix" it into the method block above.
    std::optional<bool> resolveContextBoolSlot(QHash<ContextResolveKey, std::optional<bool>>& cache,
                                               quint64& cacheRevision, QLatin1StringView actionType,
                                               const QString& screenId, int virtualDesktop,
                                               const QString& activity) const;

    /// Hot-path cache for @ref resolveContextOsdEnabled, keyed and
    /// revision-invalidated exactly like @c m_contextLockCache. Every OSD
    /// show gate consults the override (navigation feedback fires per verb),
    /// so memoizing the per-slot walk collapses repeats to one walk per
    /// rule-set revision. A @c std::nullopt value (no override rule) is
    /// cached too.
    mutable QHash<ContextResolveKey, std::optional<bool>> m_contextOsdCache;
    mutable quint64 m_contextOsdCacheRevision = 0;

    /// Hot-path cache for @ref resolveContextDragSelectorEnabled, keyed and
    /// revision-invalidated exactly like @c m_contextOsdCache. The drag
    /// adaptor consults the override on every cursor tick of a drag, which is
    /// the hottest of the context resolvers' call sites, so memoizing the
    /// per-slot walk collapses those repeats to one walk per rule-set
    /// revision. A @c std::nullopt value (no override rule) is cached too.
    mutable QHash<ContextResolveKey, std::optional<bool>> m_contextDragSelectorCache;
    mutable quint64 m_contextDragSelectorCacheRevision = 0;

    /// Hot-path cache for @ref resolveContextOverlay, keyed and
    /// revision-invalidated exactly like @c m_contextGapCache. The overlay
    /// build path resolves the same (screen, desktop, activity) tuple on every
    /// overlay show / screen-change, so memoizing the per-slot walk collapses
    /// repeats to one walk per rule-set revision.
    mutable QHash<ContextResolveKey, ContextOverlayOverride> m_contextOverlayCache;
    mutable quint64 m_contextOverlayCacheRevision = 0;

    std::function<QString()> m_defaultLayoutIdProvider; ///< Empty = provider disabled; falls back to first layout
    /// Empty = provider disabled. Returns the user's default autotile
    /// algorithm id when autotile is the active mode; returns empty
    /// when autotile is disabled (composition root's responsibility).
    /// Symmetric to @c m_defaultLayoutIdProvider; together they form
    /// the level-1 cascade tier.
    std::function<QString()> m_defaultAutotileAlgorithmProvider;
    /// Empty = provider unset. Returns the tiled-window count for a context
    /// (or nullopt when it is not actively tiling), fed into the windowless
    /// query during @ref resolveAssignmentEntry so a SetTilingAlgorithm rule
    /// can match @c PhosphorEngineRules::MatchField::TiledWindowCount. See @ref setTiledWindowCountProvider.
    std::function<std::optional<int>(const QString& screenId, int virtualDesktop, const QString& activity)>
        m_tiledWindowCountProvider;
    /// Empty = provider unset. Returns a screen's orientation token
    /// ("portrait" / "landscape"), or nullopt when geometry is unknown. Read
    /// through @ref screenShape, only while the pixel size is unknown. See
    /// @ref setScreenOrientationProvider.
    std::function<std::optional<QString>(const QString& screenId)> m_screenOrientationProvider;
    /// Session-wide "light" / "dark" provider — see @ref setColorSchemeProvider.
    std::function<std::optional<QString>()> m_colorSchemeProvider;
    /// Borrowed native scrolling-template store (see setScrollingTemplateStore);
    /// null in registries that never wire one (some tests) — every template
    /// resolve then answers "no template".
    ScrollingTemplateStore* m_scrollingTemplateStore = nullptr;
    /// Empty = provider unset. The DEFAULT scrolling template id consulted
    /// when a Scrolling cascade entry names no template (see
    /// setDefaultScrollingTemplateProvider).
    std::function<QString()> m_defaultScrollingTemplateProvider;
    /// Empty = provider unset (legacy behavior). Returns true when
    /// the user has snapping mode enabled in settings, regardless of
    /// whether a global default snap layout id is configured. See
    /// @ref setSnappingPreferredProvider for the rationale.
    std::function<bool()> m_snappingPreferredProvider;
    /// Empty = provider unset (never suppresses). Returns true when the user has
    /// globally opted to suppress the synthesized level-1 default assignment, so
    /// a context with no explicit assignment gets no active layout until the
    /// user assigns one. See @ref setDefaultAssignmentSuppressedProvider.
    std::function<bool()> m_defaultAssignmentSuppressedProvider;
    /// See setSessionOnlyLayoutSwitchProvider. Empty = every switch is saved.
    std::function<bool()> m_sessionOnlyLayoutSwitchProvider;
    /// The number of LayoutSwitchScope objects alive.
    int m_layoutSwitchDepth = 0;
    /// True inside a LayoutSwitchScope with RefusedSave::Undo.
    bool m_undoesRefusedSave = false;
    /// See LayoutSwitchScope::wasSaveRefused().
    bool m_wasSaveRefused = false;
    /// The session layer: the layout switches of this process that were not
    /// saved, keyed by their exact (screen, desktop, activity) tuple.
    QHash<CombinedAssignmentKey, AssignmentEntry> m_sessionAssignments;
    /// The rules of placementRulesById, by id, as the last rulesChanged left
    /// them. The diff against it finds the rules
    /// that an outside edit changed (see onRulesChangedForSession).
    QHash<QUuid, PhosphorRules::Rule> m_placementRuleSnapshot;
    /// The order of these rules in the set. The first of two rules with one
    /// priority wins.
    QList<QUuid> m_placementRuleOrder;
    /// The number of registry methods running that write the rule store.
    /// Their writes are not outside edits.
    int m_ownRuleWriteDepth = 0;
    /// Marks the rule-store writes of a registry method as its own.
    struct OwnRuleWrite
    {
        explicit OwnRuleWrite(LayoutRegistry* registry)
            : m_registry(registry)
        {
            ++m_registry->m_ownRuleWriteDepth;
        }
        ~OwnRuleWrite()
        {
            --m_registry->m_ownRuleWriteDepth;
        }
        OwnRuleWrite(const OwnRuleWrite&) = delete;
        OwnRuleWrite& operator=(const OwnRuleWrite&) = delete;
        LayoutRegistry* m_registry;
    };
    /// Borrowed unified rule store — the single assignment authority. The
    /// caller owns the store and must outlive the registry; always non-null
    /// (the ctor asserts it).
    PhosphorRules::RuleStore* m_ruleStore = nullptr;
    /// Evaluator bound to m_ruleStore->ruleSet(); the one resolution model.
    std::unique_ptr<PhosphorRules::RuleEvaluator> m_evaluator;
    QString m_layoutSubdirectory; ///< XDG-relative (e.g. "phosphor-works/layouts") - drives locateAll discovery
    QString m_layoutDirectory; ///< Absolute user-writable path derived from m_layoutSubdirectory
    QVector<Layout*> m_layouts;
    Layout* m_activeLayout = nullptr;
    Layout* m_previousLayout = nullptr; ///< Active layout before last setActiveLayout (for resnap)
    /// Quick-layout slots keyed by canonical ModeId ("snapping", "autotile",
    /// "scrolling", or any custom mode id). Each maps slot number (1..9) to
    /// layout / algorithm / template / mode-defined preset ID. Modes with no
    /// assigned slots are omitted.
    QHash<QString, QHash<int, QString>> m_quickLayoutSlots;
    /// Snapshot of quick-layout slots at the last load or save, for 3-way merge.
    QHash<QString, QHash<int, QString>> m_baseQuickLayouts;
    bool m_quickLayoutsLoadFailed = false;
    /// Whether the last writeQuickLayouts() did not get the lock in time.
    bool m_quickLayoutsLockTimedOut = false;
    bool m_quickLayoutsBlankFile = false;
    QJsonObject m_writtenQuickLayouts;
    /// Per-layout settings sidecar (layout-settings.json), keyed by layout UUID.
    /// Settings are split out of the structural layout file on save and merged
    /// back in on load — see layoutregistry_persistence.cpp.
    LayoutSettingsStore m_layoutSettings;
    /// The settings that the layouts of the memory still have, until the reload after absorbLayoutSettings().
    std::optional<LayoutSettingsStore> m_settingsBeforeAbsorb;
    bool m_liveReload = true;
    bool m_suppressWatcherScan = false;
    bool m_reloadHeld = false;
    bool m_reloadRequested = false;
    bool m_filesMoveApart = false; ///< finishLayoutMoves() writes the user files itself
    /// The files that finishLayoutMoves() could not write, with the moves that they miss.
    QHash<QString, QList<LayoutFileEdit>> m_unmovedLayoutFiles;
    /// See setRetryInterval().
    QTimer m_saveRetryTimer{this};
    QSet<QUuid> m_waitingSaves; ///< The layouts whose save waits for the lock of a file
    QSet<QString> m_movesInUse; ///< The files of m_unmovedLayoutFiles that another program holds
    bool m_lockTimedOut = false; ///< Whether a file was in use for too long since the start of savePending()
    bool m_layoutsLoaded = false;
    bool m_deferredSettingsReloadScheduled = false;
    int m_watchDebounceOverrideMs = -1;
    QStringList m_lastScannedLayoutFiles;
    std::unique_ptr<LayoutScanStrategy> m_layoutScanStrategy;
    std::unique_ptr<PhosphorFsLoader::WatchedDirectorySet> m_layoutDirWatcher;
    std::unique_ptr<PhosphorFsLoader::WatchedFileSet> m_sidecarWatcher;
    int m_currentVirtualDesktop = 1;
    /// Per-screen current-desktop resolver under Plasma 6.7 per-output
    /// virtual desktops (#648). The daemon wires it to the
    /// VirtualDesktopManager; unset (KCM/editor hosts) falls back to the
    /// global m_currentVirtualDesktop.
    std::function<std::optional<int>(const QString&)> m_currentVirtualDesktopProvider;
    QString m_currentActivity;
    /// Empty = provider unset. Returns a screen's size in device pixels, or
    /// nullopt when unknown. Read through @ref screenShape. See
    /// @ref setScreenPixelSizeProvider. Last, because this header is installed.
    std::function<std::optional<QSize>(const QString& screenId)> m_screenPixelSizeProvider;
};

} // namespace PhosphorZones
