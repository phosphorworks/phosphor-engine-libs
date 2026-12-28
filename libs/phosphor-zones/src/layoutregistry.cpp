// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include "zoneslogging.h"

#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorFsLoader/FileLock.h>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <algorithm>

namespace PhosphorZones {

void LayoutRegistry::initCommon()
{
    // The subdirectory is appended to XDG data roots, so it must be a
    // relative path without traversal segments. An absolute path would
    // ignore the XDG root entirely; ".." would escape the user-writable
    // area. Reject both — this is a developer error (composition-root
    // configuration), not user input, so a fatal is the right signal:
    // Q_ASSERT compiles out in release, but a bad subdirectory would silently
    // proceed to QStandardPaths concatenation and produce a non-existent
    // (absolute) or escaping (..) directory in EVERY build that ships.
    if (m_layoutSubdirectory.startsWith(QLatin1Char('/'))) {
        qFatal("LayoutRegistry: layoutSubdirectory must be a relative XDG path, not absolute: %s",
               qPrintable(m_layoutSubdirectory));
    }
    if (m_layoutSubdirectory.contains(QLatin1String(".."))) {
        qFatal("LayoutRegistry: layoutSubdirectory must not contain '..' traversal: %s",
               qPrintable(m_layoutSubdirectory));
    }

    m_layoutDirectory =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1Char('/') + m_layoutSubdirectory;
    ensureLayoutDirectory();

    // One evaluation model — bound to the store's live rule set. The store
    // owns the set's lifetime; the evaluator holds a reference to it.
    //
    // A rule store is a HARD construction precondition, not an optional
    // dependency: the evaluator is built here and never reset, so every
    // resolver derefs m_evaluator unguarded. The sole constructor is the only
    // caller of this function and it already qFatals on a null store, so the
    // dereference below is guarded there rather than re-checked here.
    m_evaluator = std::make_unique<PhosphorRules::RuleEvaluator>(m_ruleStore->ruleSet());
    // Context resolution honors only the blanket Exclude as a walk-stopper.
    // The scoped exclusions (ExcludePlacement / ExcludeDecorations /
    // ExcludeAnimations) are per-window concerns resolved by their dedicated
    // sliced evaluators; letting one of them terminate a context cascade
    // (gaps, overlay, tiling params, engine mode) via a hand-edited mixed
    // rule would contradict their documented scope. The context resolvers'
    // carries-the-slot admit predicates already reject rules without a
    // relevant action, so this scope only matters for a mixed rule carrying
    // both a context action and a scoped exclusion — the shape the rule
    // validator warns about but a hand-edited rules.json can still load.
    m_evaluator->useEvaluatorScope(PhosphorEngineRules::evaluatorScope(PhosphorEngineRules::Scope::Context));

    // Forward the detailed layoutsChanged signal into the unified
    // ILayoutSourceRegistry::contentsChanged notifier so any subscribed
    // ILayoutSource (e.g. ZonesLayoutSource) refreshes automatically.
    connect(this, &LayoutRegistry::layoutsChanged, this, &PhosphorLayout::ILayoutSourceRegistry::contentsChanged);

    // An outside edit of an assignment rule replaces the session switches
    // that cover it, as a saved assignment write does.
    m_placementRuleSnapshot = placementRulesById();
    m_placementRuleOrder = ruleOrder(m_placementRuleSnapshot);
    connect(m_ruleStore, &PhosphorRules::RuleStore::rulesChanged, this, &LayoutRegistry::onRulesChangedForSession);
}

// ~LayoutRegistry() lives in layoutregistry_persistence.cpp so the private
// LayoutScanStrategy, WatchedDirectorySet and WatchedFileSet unique_ptr
// deleters see complete types under non-unity builds.

void LayoutRegistry::setDefaultLayoutIdProvider(std::function<QString()> provider)
{
    m_defaultLayoutIdProvider = std::move(provider);
}

void LayoutRegistry::setDefaultAutotileAlgorithmProvider(std::function<QString()> provider)
{
    m_defaultAutotileAlgorithmProvider = std::move(provider);
}

void LayoutRegistry::setTiledWindowCountProvider(
    std::function<std::optional<int>(const QString& screenId, int virtualDesktop, const QString& activity)> provider)
{
    m_tiledWindowCountProvider = std::move(provider);
}

void LayoutRegistry::setColorSchemeProvider(std::function<std::optional<QString>()> provider)
{
    m_colorSchemeProvider = std::move(provider);
}

void LayoutRegistry::setScreenOrientationProvider(
    std::function<std::optional<QString>(const QString& screenId)> provider)
{
    m_screenOrientationProvider = std::move(provider);
}

void LayoutRegistry::setScreenPixelSizeProvider(std::function<std::optional<QSize>(const QString& screenId)> provider)
{
    m_screenPixelSizeProvider = std::move(provider);
}

void LayoutRegistry::setSnappingPreferredProvider(std::function<bool()> provider)
{
    m_snappingPreferredProvider = std::move(provider);
}

void LayoutRegistry::setDefaultAssignmentSuppressedProvider(std::function<bool()> provider)
{
    m_defaultAssignmentSuppressedProvider = std::move(provider);
}

bool LayoutRegistry::snappingPreferred() const
{
    return m_snappingPreferredProvider && m_snappingPreferredProvider();
}

AssignmentEntry LayoutRegistry::resolveDefaultAssignmentEntry() const
{
    // Global suppress gate. When the user has opted to suppress the synthesized
    // default assignment, no unassigned context gets a level-1 default — the
    // result is a default-constructed (invalid) entry whose activeLayoutId() is
    // empty, the SAME effective state as a system with no default providers
    // configured. The daemon's existing "empty entry ⇒ no default, no active
    // engine" handling therefore covers it with no further change. The
    // per-context "allow" override bypasses this by calling the raw sibling
    // directly (see resolveDefaultAssignmentEntryForContext).
    if (m_defaultAssignmentSuppressedProvider && m_defaultAssignmentSuppressedProvider()) {
        return AssignmentEntry{};
    }
    return resolveDefaultAssignmentEntryRaw();
}

AssignmentEntry LayoutRegistry::resolveDefaultAssignmentEntryRaw() const
{
    // Level-1 global default. Resolution order:
    //
    //   (a) If the explicit "snapping is preferred" provider says yes,
    //       return Snapping with whatever the snap default-id provider
    //       has (possibly empty). This stops the cascade from silently
    //       falling through to autotile when the user has snapping
    //       enabled but no global default snap layout configured —
    //       a common state where the user expects per-screen snap
    //       assignments to drive everything.
    //
    //   (b) Else if the snap-id provider has a non-empty default,
    //       return Snapping with that id. Legacy behavior for
    //       composition roots that haven't wired the snapping-
    //       preferred provider.
    //
    //   (c) Else if the autotile-algorithm provider has a non-empty
    //       value, return Autotile with that algorithm.
    //
    //   (d) Else return a default-constructed (invalid) entry.
    //
    // Provider returns are surfaced raw — neither the snap UUID nor
    // the autotile algorithm id is validated against the registry /
    // algorithm registry here. A stale UUID (settings still references
    // a deleted layout) or an unknown algorithm id (settings predates
    // a renamed/removed algorithm) falls through to the caller, where
    // the KCM/UI is expected to surface "stale default" UX. Adding
    // membership validation here would silently swallow that signal —
    // see testLevel1Default_snapWithUnknownUuid_layoutForScreenFallsThrough.
    if (snappingPreferred()) {
        AssignmentEntry e;
        e.mode = AssignmentEntry::Snapping;
        if (m_defaultLayoutIdProvider) {
            e.snappingLayout = m_defaultLayoutIdProvider();
        }
        qCDebug(lcZonesLib) << "resolveDefaultAssignmentEntry: snapping-preferred branch — snap id ="
                            << (e.snappingLayout.isEmpty() ? QStringLiteral("(empty)") : e.snappingLayout);
        return e;
    }
    if (m_defaultLayoutIdProvider) {
        const QString id = m_defaultLayoutIdProvider();
        if (!id.isEmpty()) {
            AssignmentEntry e;
            e.mode = AssignmentEntry::Snapping;
            e.snappingLayout = id;
            return e;
        }
    }
    if (m_defaultAutotileAlgorithmProvider) {
        const QString algo = m_defaultAutotileAlgorithmProvider();
        if (!algo.isEmpty()) {
            AssignmentEntry e;
            e.mode = AssignmentEntry::Autotile;
            e.tilingAlgorithm = algo;
            return e;
        }
    }
    return AssignmentEntry{};
}

void LayoutRegistry::setLayoutDirectory(const QString& directory)
{
    if (m_layoutDirectory != directory) {
        m_layoutDirectory = directory;
        ensureLayoutDirectory();
        if (m_layoutDirWatcher) {
            ensureLayoutDirWatcher();
        }
        Q_EMIT layoutDirectoryChanged();
    }
}

PhosphorZones::Layout* LayoutRegistry::layout(int index) const
{
    if (index >= 0 && index < m_layouts.size()) {
        return m_layouts.at(index);
    }
    return nullptr;
}

// Template helper for lookup methods
template<typename Predicate>
static PhosphorZones::Layout* findLayout(const QVector<PhosphorZones::Layout*>& layouts, Predicate pred)
{
    auto it = std::find_if(layouts.begin(), layouts.end(), pred);
    return it != layouts.end() ? *it : nullptr;
}

// Helper: emit layoutAssigned for a single screenId/layoutId pair
void LayoutRegistry::emitLayoutAssigned(const QString& screenId, int virtualDesktop, const QString& layoutId)
{
    // Only Snapping ids name a Layout*. The two engine-owned id shapes carry no
    // layout entity, so both emit a null pointer. Scrolling is spelled out
    // rather than left to fall through the UUID parse (which would also yield
    // null, by accident) so the third mode is visible at the emit site.
    const bool hasNoLayoutEntity =
        PhosphorLayout::LayoutId::isAutotile(layoutId) || PhosphorLayout::LayoutId::isScrolling(layoutId);
    PhosphorZones::Layout* layout = hasNoLayoutEntity ? nullptr : layoutById(QUuid::fromString(layoutId));
    Q_EMIT layoutAssigned(screenId, virtualDesktop, layout);
}

// Helper for validating layout assignment
// Returns true if layoutId should be skipped (null or non-existent)
bool LayoutRegistry::shouldSkipLayoutAssignment(const QString& layoutId, const QString& context) const
{
    if (layoutId.isEmpty()) {
        return true;
    }
    if (PhosphorLayout::LayoutId::isAutotile(layoutId) || PhosphorLayout::LayoutId::isScrolling(layoutId)
        || layoutId == PhosphorZones::NoSnappingLayout) {
        // Autotile ids, the bare scrolling sentinel, and the snapping opt-out
        // word are valid without a PhosphorZones::Layout* lookup. Skipping any
        // of them here would be DATA LOSS in the batch path:
        // applyBatchAssignments clears each context of the family whose entry
        // this validation refuses, so a rejected Scrolling context — or a
        // snapping context explicitly set to no layout — would lose its
        // assignment for good on a get->set round trip.
        return false;
    }
    if (!layoutById(QUuid::fromString(layoutId))) {
        qCWarning(lcZonesLib) << "Skipping non-existent layout for" << context << ":" << layoutId;
        return true;
    }
    return false;
}

PhosphorZones::Layout* LayoutRegistry::defaultLayout() const
{
    if (m_defaultLayoutIdProvider) {
        const QString configuredId = m_defaultLayoutIdProvider();
        // The explicit opt-out answers "no default at all", so it must NOT
        // fall through to the first-registered-layout net below — that
        // fallback exists to degrade a stale/unparseable UUID gracefully,
        // and degrading the sentinel to a real layout would hand every
        // defaultLayout() consumer (overlay seed, zone selector, D-Bus
        // getActiveLayout, the cascade-miss tail of layoutForScreen) zones
        // the user opted out of.
        if (configuredId == PhosphorZones::NoSnappingLayout) {
            return nullptr;
        }
        if (!configuredId.isEmpty()) {
            if (PhosphorZones::Layout* layout = layoutById(QUuid::fromString(configuredId))) {
                return layout;
            }
        }
    }
    return m_layouts.isEmpty() ? nullptr : m_layouts.first();
}

// Helper for layout cycling
// direction: -1 for previous, +1 for next
// Filters out hidden layouts and respects visibility allow-lists
//
// NOTE: reachable in production only through cycleToPrevious/NextLayout,
// which currently have no daemon-side callers — the daemon's cycle shortcut
// runs UnifiedLayoutController::cycle() instead (a richer list: autotile
// cards, custom order, template exemptions). This impl stays as the
// library-level fallback for embedders and is exercised by the registry
// tests; keep its scrolling routing in step with the controller's.
PhosphorZones::Layout* LayoutRegistry::cycleLayoutImpl(const QString& screenId, int direction)
{
    // A cycle is a layout switch: with the session-only provider on, its
    // writes stay in the session layer.
    const LayoutSwitchScope layoutSwitch(this);

    // No layout-list early-out here: the scrolling branch below cycles the
    // TEMPLATE store and must work with zero manual layouts loaded. The
    // layout walk guards itself (visible.isEmpty()).

    // Translate connector name to screen ID for allowedScreens matching
    QString resolvedScreenId;
    if (!screenId.isEmpty()) {
        resolvedScreenId = PhosphorScreens::ScreenIdentity::isConnectorName(screenId)
            ? PhosphorScreens::ScreenIdentity::idForName(screenId)
            : screenId;
    }

    // Per-output virtual desktops (#648): cycle relative to the target screen's
    // OWN desktop, not the global active one, so the visibility filter and the
    // reference-layout lookup below resolve against the same desktop the screen
    // is actually showing. Falls back to the global desktop when no screen is
    // known (empty screenId) or no per-output value is on record.
    const int desktop =
        resolvedScreenId.isEmpty() ? m_currentVirtualDesktop : currentVirtualDesktopForScreen(resolvedScreenId);

    // On a scrolling screen the cycle walks the native TEMPLATE store, not
    // the layout list — layouts are not templates since the native-template
    // pivot. Reports no Layout* by construction (there is none); the
    // assignment write is the observable effect, and the daemon's richer
    // controller cycle owns the OSD. No-current starts at the direction's
    // first entry.
    if (!resolvedScreenId.isEmpty()
        && modeForScreen(resolvedScreenId, desktop, m_currentActivity) == AssignmentEntry::Scrolling) {
        if (!m_scrollingTemplateStore) {
            return nullptr;
        }
        const QList<ScrollingTemplate> templates = m_scrollingTemplateStore->templates();
        if (templates.isEmpty()) {
            return nullptr;
        }
        const ScrollingTemplate current = scrollingTemplateForContext(resolvedScreenId, desktop, m_currentActivity);
        int currentIdx = -1;
        if (current.isValid()) {
            for (int i = 0; i < templates.size(); ++i) {
                if (templates.at(i).id == current.id) {
                    currentIdx = i;
                    break;
                }
            }
        }
        const int newIdx = currentIdx < 0 ? (direction > 0 ? 0 : templates.size() - 1)
                                          : (currentIdx + direction + templates.size()) % templates.size();
        // Commit through the same helper the quick-slot and picker presses
        // use, so all three write the context key the same way (the screen's
        // own desktop, empty activity, shadowing activity-keyed entry
        // cleared). Writing an activity-keyed rule here instead would leave a
        // cycled screen with an entry the picker paths then have to clear.
        // The bool is not surfaced: the cycle reports no Layout* either way.
        // The only refusal reachable from here is the unknown-template arm
        // (the id comes from the store's own list, so it resolves), and the
        // helper logs that one itself; the empty-argument arms cannot arise
        // with a resolved screen id and a non-null template id.
        applyScrollingTemplateToScreen(resolvedScreenId, templates.at(newIdx).id.toString());
        return nullptr;
    }

    // Build filtered list of visible layouts for current context
    QVector<PhosphorZones::Layout*> visible;
    for (PhosphorZones::Layout* l : m_layouts) {
        if (!l || l->hiddenFromSelector()) {
            continue;
        }
        if (!resolvedScreenId.isEmpty() && !l->allowedScreens().isEmpty()) {
            if (!l->allowedScreens().contains(resolvedScreenId)) {
                continue;
            }
        }
        if (desktop > 0 && !l->allowedDesktops().isEmpty()) {
            if (!l->allowedDesktops().contains(desktop)) {
                continue;
            }
        }
        if (!m_currentActivity.isEmpty() && !l->allowedActivities().isEmpty()) {
            if (!l->allowedActivities().contains(m_currentActivity)) {
                continue;
            }
        }
        visible.append(l);
    }

    if (visible.isEmpty()) {
        return nullptr;
    }

    // Use per-screen layout as reference for cycling so each screen cycles
    // independently. (Scrolling screens never reach here — the template
    // branch above returns.)
    PhosphorZones::Layout* currentLayout = nullptr;
    // An explicitly opted-out context has NO current layout, and that is a
    // resolved answer rather than a failure to resolve. Distinguishing the two
    // matters here: the fallbacks below exist for "could not work out what is
    // in force", and letting an opt-out reach them adopted the default (or the
    // first visible row) as if the screen were using it, so the first press
    // stepped from that layout's index and skipped the row it should have
    // landed on. Leaving currentLayout null takes the not-in-the-list arm,
    // which starts the walk from either end.
    const bool explicitlyNoLayout = !resolvedScreenId.isEmpty()
        && snappingLayoutForScreen(resolvedScreenId, desktop, m_currentActivity) == NoSnappingLayout;
    if (!resolvedScreenId.isEmpty()) {
        currentLayout = layoutForScreen(resolvedScreenId, desktop, m_currentActivity);
    }
    if (!currentLayout && !explicitlyNoLayout) {
        currentLayout = defaultLayout();
    }
    if (!currentLayout && !explicitlyNoLayout) {
        currentLayout = visible.first();
    }

    int currentIndex = currentLayout ? visible.indexOf(currentLayout) : -1;
    if (currentIndex < 0) {
        // Current layout is not in the visible list (e.g. hidden).
        // For forward cycling, start before the first so we land on visible[0].
        // For backward cycling, start after the last so we land on the last visible.
        currentIndex = (direction > 0) ? -1 : visible.size();
    }

    // Wrap around: +size ensures positive modulo for direction=-1
    int newIndex = (currentIndex + direction + visible.size()) % visible.size();
    PhosphorZones::Layout* newLayout = visible.at(newIndex);

    // Per-screen assignment + suppressed global-active-layout update —
    // shared with applyQuickLayout. Cycling with an empty screenId
    // (uncommon but not invalid — happens when no focused screen is
    // known) just updates the global active layout.
    // Report what was actually COMMITTED: applyLayoutToScreen refuses a
    // Scrolling-mode screen outright, and returning newLayout on a refusal
    // would claim a switch that never happened. The scrolling branch above
    // already returns for such a screen, so the refusal is defense in depth
    // against the two mode checks ever diverging.
    if (!applyLayoutToScreen(resolvedScreenId, newLayout)) {
        return nullptr;
    }
    return newLayout;
}

bool LayoutRegistry::applyScrollingTemplateToScreen(const QString& screenId, const QString& templateId)
{
    // The template twin of applyLayoutToScreen's per-screen commit: write
    // the screen's OWN desktop, clear a shadowing activity-keyed entry, and
    // leave the global active-layout pointer alone (it feeds snap overlay /
    // zone-detector queries a template choice must not repoint). Refuses an
    // id the store does not know so a mis-wired press reads as "nothing
    // happened" instead of clearing the context's template.
    //
    // CONVENTION SPLIT with UnifiedLayoutController::applyEntry's picker
    // branch, deliberate on both sides. This helper serves the template CYCLE,
    // the quick-slot press and the D-Bus applyQuickLayout, and writes the
    // EMPTY-activity entry while clearing the activity-keyed one, so a press
    // here applies across activities. The picker writes the current
    // (screen, desktop, activity) tuple through assignScrollingTemplate
    // directly, matching its own autotile and manual siblings: a card press
    // applies to the context the user is looking at, and an activity-scoped
    // context must not have its entry cleared out from under it. Do not
    // collapse the two without deciding which semantics the quick slots and
    // the cycle should have.
    if (screenId.isEmpty() || templateId.isEmpty()) {
        return false;
    }
    const QUuid parsed = QUuid::fromString(templateId);
    if (parsed.isNull() || (m_scrollingTemplateStore && !m_scrollingTemplateStore->contains(parsed))) {
        qCInfo(lcZonesLib) << "applyScrollingTemplateToScreen: unknown template" << templateId << "— refusing";
        return false;
    }
    const int desktop = currentVirtualDesktopForScreen(screenId);
    if (!m_currentActivity.isEmpty()) {
        clearAssignment(screenId, desktop, m_currentActivity);
    }
    assignScrollingTemplate(screenId, desktop, QString(), parsed.toString());
    return true;
}

bool LayoutRegistry::applyLayoutToScreen(const QString& screenId, PhosphorZones::Layout* layout)
{
    // Per-screen assignment: write per-desktop assignment first so the
    // layoutAssigned handler recalculates zone geometry for this screen.
    if (!screenId.isEmpty()) {
        // Per-output virtual desktops (#648): write to the screen's OWN desktop,
        // not the global active one. Both callers (cycleLayoutImpl and the D-Bus
        // applyQuickLayout via LayoutAdaptor) pass an already idForName-resolved
        // screenId, matching the per-output map's key.
        const int desktop = currentVirtualDesktopForScreen(screenId);
        // Scrolling refusal. A manual Layout* is not an input on a scrolling
        // screen at all: it is not a placement (assignLayout below would
        // classify its UUID as Snapping and flip the screen off the
        // scrolling engine), and since the native-template pivot it is not a
        // template either — templates are their own ScrollingTemplate
        // objects with their own id namespace, assigned through
        // assignScrollingTemplate / applyScrollingTemplateToScreen. Refuse
        // so a mis-routed layout press reads as "nothing happened" instead
        // of silently clearing the context's template.
        if (modeForScreen(screenId, desktop, m_currentActivity) == AssignmentEntry::Scrolling) {
            return false;
        }
        // Write per-desktop assignment with empty activity so it applies
        // regardless of which activity is active. Activity-specific
        // overrides are a separate KCM-only feature. Clear any stale
        // activity-keyed entry that would shadow this one in the cascade.
        if (!m_currentActivity.isEmpty()) {
            clearAssignment(screenId, desktop, m_currentActivity);
        }
        assignLayout(screenId, desktop, QString(), layout);
    }
    // Update the global active layout pointer (for overlay/zone detector
    // queries) but suppress activeLayoutChanged to prevent resnap buffer
    // population and zone recalculation on ALL screens. The per-screen
    // assignment above already handles the target screen via layoutAssigned.
    {
        const QSignalBlocker blocker(this);
        setActiveLayout(layout);
    }
    return true;
}

PhosphorZones::Layout* LayoutRegistry::layoutById(const QUuid& id) const
{
    return findLayout(m_layouts, [&id](const PhosphorZones::Layout* l) {
        return l->id() == id;
    });
}

PhosphorZones::Layout* LayoutRegistry::layoutByName(const QString& name) const
{
    return findLayout(m_layouts, [&name](const PhosphorZones::Layout* l) {
        return l->name() == name;
    });
}

void LayoutRegistry::adoptLayout(PhosphorZones::Layout* layout)
{
    layout->setParent(this);
    m_layouts.append(layout);

    // Connect to save on modification (per-layout copy-on-write)
    connect(layout, &PhosphorZones::Layout::layoutModified, this, [this, layout]() {
        saveLayout(layout);
    });
}

void LayoutRegistry::addLayout(PhosphorZones::Layout* layout)
{
    if (layout && !m_layouts.contains(layout)) {
        adoptLayout(layout);

        // New layouts need immediate persistence
        layout->markDirty();
        saveLayout(layout);

        Q_EMIT layoutAdded(layout);
        Q_EMIT layoutsChanged();
    }
}

PhosphorZones::Layout* LayoutRegistry::addSavedLayout(std::unique_ptr<PhosphorZones::Layout> layout)
{
    if (!layout) {
        return nullptr;
    }
    rereadLayoutSettingsAfterFailure();
    layout->markDirty();
    if (!saveLayout(layout.get())) {
        return nullptr;
    }
    PhosphorZones::Layout* const added = layout.release();
    adoptLayout(added);
    Q_EMIT layoutAdded(added);
    Q_EMIT layoutsChanged();
    return added;
}

bool LayoutRegistry::changeLayout(const QUuid& id, const std::function<void(PhosphorZones::Layout&)>& change)
{
    rereadLayoutSettingsAfterFailure();
    PhosphorZones::Layout* const layout = layoutById(id);
    if (!layout) {
        return false;
    }
    const std::unique_ptr<PhosphorZones::Layout> copy(PhosphorZones::Layout::fromJson(layout->toJson()));
    copy->setSourcePath(layout->sourcePath());
    copy->setSystemSourcePath(layout->systemSourcePath());
    // toJson() writes the relative geometry of a fixed zone for this screen.
    copy->setLastRecalcGeometry(layout->lastRecalcGeometry(), layout->lastRecalcScale());
    change(*copy);
    // No reader takes such a file, so saveLayout() writes none and has no error.
    if (copy->name().isEmpty() || copy->zoneCount() == 0) {
        qCWarning(lcZonesLib) << "changeLayout: refusing to leave" << id << "without a name or zones";
        return false;
    }
    copy->markDirty();
    if (!saveLayout(copy.get())) {
        return false;
    }
    layout->setSourcePath(copy->sourcePath());
    layout->setSystemSourcePath(copy->systemSourcePath());
    layout->beginBatchModify();
    change(*layout);
    // The files have it, so the slot of layoutModified has nothing to save.
    layout->clearDirty();
    layout->endBatchModify();
    return true;
}

bool LayoutRegistry::removeLayout(PhosphorZones::Layout* layout)
{
    if (!layout || layout->isSystemLayout() || !m_layouts.contains(layout)) {
        return false;
    }

    // Store state BEFORE any operations that might invalidate the pointer
    const QUuid layoutId = layout->id();
    const bool wasActive = (m_activeLayout == layout);
    const QString systemPath = layout->systemSourcePath();
    const QString layoutIdStr = layoutId.toString();

    // Drop the layout's settings sidecar entry. For a user override being
    // deleted to restore the system original, this is also what we want — the
    // restored system layout must not inherit the user's custom settings.
    //
    // This can fail, so it runs FIRST and takes the
    // whole removal down with it, mirroring saveLayout's leave-it-dirty-and-
    // retry discipline. Persisting it after the layout file was gone would let
    // a failed write drop the entry from memory while disk kept it: the
    // restored layout would look correct for the rest of the session, and the
    // next loadLayouts() would merge the deleted override's settings straight
    // back onto it — precisely what dropping the entry is here to prevent, and
    // nothing rewrites the sidecar in between. Putting the entry back and
    // returning leaves the layout, its file and the sidecar mutually
    // consistent, so the user can retry.
    //
    // A layout with no sidecar entry skips the write entirely: toJson() omits
    // empty entries, so removing one cannot change the file's bytes. That keeps
    // an unwritable sidecar from blocking the deletion of layouts that never
    // had settings in the first place. A wrong value is in the file only.
    const QJsonObject removedSettings = m_layoutSettings.settingsFor(layoutIdStr);
    bool absorbedExternalSettings = false;
    const bool hasEntry = !removedSettings.isEmpty() || m_layoutSettings.hasWrongSettings(layoutIdStr);
    if (hasEntry) {
        m_layoutSettings.removeLayout(layoutIdStr);
        const LayoutSettingsStore intendedSettings = m_layoutSettings;
        if (!writeLayoutSettings(m_layoutSettings)) {
            m_layoutSettings.setSettingsFor(layoutIdStr, removedSettings);
            qCWarning(lcZonesLib) << "Failed to persist the layout settings sidecar — keeping layout" << layoutIdStr
                                  << "rather than leaving its settings orphaned on disk";
            return false;
        }
        absorbedExternalSettings = (m_layoutSettings != intendedSettings);
        if (absorbedExternalSettings && !m_settingsBeforeAbsorb) {
            m_settingsBeforeAbsorb = intendedSettings;
        }
    }

    // For each later step that fails. The two locks are never held together.
    const auto putSettingsBack = [&] {
        if (hasEntry) {
            // Half a removal is worse than a wait.
            const PhosphorFsLoader::FileLock::ScopedTimeout longWait{
                std::chrono::milliseconds(PhosphorFsLoader::FileLock::DefaultTimeoutMs)};
            m_layoutSettings.restoreLayout(layoutIdStr, removedSettings);
            const LayoutSettingsStore restoredSettings = m_layoutSettings;
            if (!writeLayoutSettings(m_layoutSettings)) {
                qCWarning(lcZonesLib) << "Failed to restore the layout settings sidecar for" << layoutIdStr;
            }
            if (m_layoutSettings != restoredSettings) {
                absorbedExternalSettings = true;
                if (!m_settingsBeforeAbsorb) {
                    m_settingsBeforeAbsorb = restoredSettings;
                }
            }
        }
        // Each of the two writes can have taken the settings of another program for the layouts that stay.
        if (absorbedExternalSettings) {
            scheduleDeferredSettingsReload();
        }
    };

    // Delete the layout files BEFORE the layout leaves m_layouts, and take the
    // whole removal down when it fails — the same leave-it-consistent-and-retry
    // discipline the sidecar write above follows. With the settings entry
    // already dropped and the layout already out of memory, a file that survived
    // on disk would be re-read by the next loadLayouts() and the layout would
    // come back wearing default settings. A layout that was never saved has no
    // file, and that case removes cleanly.
    const std::optional<QList<RemovedFile>> removedFiles = removeUserFiles(*layout);
    if (!removedFiles) {
        putSettingsBack();
        return false;
    }

    // Remove from layouts list
    const qsizetype index = m_layouts.indexOf(layout);
    const bool wasPrevious = m_previousLayout == layout;
    m_layouts.removeAt(index);

    // Clear every pointer that could capture the about-to-deleteLater
    // layout. m_previousLayout is obvious. m_activeLayout is the subtle
    // one: the wasActive branches below call setActiveLayout(newLayout),
    // whose prologue does `m_previousLayout = m_activeLayout ? m_activeLayout
    // : layout` — so if we leave m_activeLayout pointing at `layout`, the
    // dying pointer slides straight back into m_previousLayout and
    // previousLayout() returns a freed object the next event-loop tick.
    // Zeroing both here makes the subsequent setActiveLayout start from a
    // clean slate (previous == new on first-run, same contract as ctor).
    if (m_previousLayout == layout) {
        m_previousLayout = nullptr;
    }
    if (wasActive) {
        m_activeLayout = nullptr;
    }

    // Truly deleted, when no good file of the system has the layout too — clean up
    // rules and shortcuts referencing this layout.
    // A context rule references the layout iff its SetSnappingLayout or
    // SetScrollingTemplate action carries this layout's UUID string. The
    // rule is NOT blanket-deleted: an Autotile-mode context rule can carry
    // a stale SetSnappingLayout (the mode-toggle losslessness invariant),
    // so dropping the whole rule would lose its SetEngineMode +
    // SetTilingAlgorithm autotile intent. purgeLayoutIdFromAssignments
    // rebuilds each affected rule with only the referencing layout slots
    // cleared. A rule pinned to an exact context is never dropped; only a
    // rule with no context shape — a window-property or catch-all rule —
    // whose sole action was the dead reference is. It
    // also sweeps the quick-slot arrays for the same id, so a stale
    // binding can never resurrect the deleted layout on a shortcut press.
    if (!readSystemLayout(layoutId, systemPath)) {
        bool isPurged = false;
        purgeLayoutIdFromAssignments(layoutIdStr, &isPurged);
        if (!isPurged) {
            qCWarning(lcZonesLib) << "Failed to remove the layout" << layoutIdStr
                                  << "from the assignments - keeping the layout";
            restoreUserFiles(*removedFiles);
            m_layouts.insert(index, layout);
            if (wasPrevious) {
                m_previousLayout = layout;
            }
            if (wasActive) {
                m_activeLayout = layout;
            }
            putSettingsBack();
            return false;
        }
    }

    disconnect(layout, &PhosphorZones::Layout::layoutModified, this, nullptr);
    layout->deleteLater();
    Q_EMIT layoutRemoved(layout);

    // If this was a user override of a system layout, restore the system original.
    // Uses the stored system path — no filesystem scanning needed.
    // NOTE: restoreSystemLayout() emits layoutAdded but not layoutsChanged;
    // the caller (this method) emits layoutsChanged below.
    PhosphorZones::Layout* restored = restoreSystemLayout(layoutId, systemPath);

    // The assignments and the shortcuts of a restored one stay valid (same UUID).
    if (wasActive) {
        setActiveLayout(restored ? restored : defaultLayout());
    }

    Q_EMIT layoutsChanged();
    if (absorbedExternalSettings) {
        scheduleDeferredSettingsReload();
    }
    return true;
}

bool LayoutRegistry::removeLayoutById(const QUuid& id)
{
    rereadLayoutSettingsAfterFailure();
    return removeLayout(layoutById(id));
}

PhosphorZones::Layout* LayoutRegistry::duplicateLayout(PhosphorZones::Layout* source)
{
    return source ? duplicateLayout(source, source->name() + duplicateNameSuffix()) : nullptr;
}

PhosphorZones::Layout* LayoutRegistry::duplicateLayout(PhosphorZones::Layout* source, const QString& name)
{
    if (!source) {
        return nullptr;
    }

    // clone() already leaves sourcePath and systemSourcePath empty, making the
    // duplicate a user layout.
    std::unique_ptr<PhosphorZones::Layout> copy(source->clone());
    copy->setName(name);

    // Reset visibility restrictions so duplicated layout starts fresh
    copy->setHiddenFromSelector(false);
    copy->setAllowedScreens({});
    copy->setAllowedDesktops({});
    copy->setAllowedActivities({});

    return addSavedLayout(std::move(copy));
}

void LayoutRegistry::setActiveLayout(PhosphorZones::Layout* layout)
{
    if (m_activeLayout != layout && (layout == nullptr || m_layouts.contains(layout))) {
        // Capture current as previous before changing (on first run, use layout as both)
        m_previousLayout = m_activeLayout ? m_activeLayout : layout;
        qCInfo(lcZonesLib) << "setActiveLayout:"
                           << (m_previousLayout ? m_previousLayout->name() : QStringLiteral("null")) << "->"
                           << (layout ? layout->name() : QStringLiteral("null"));
        m_activeLayout = layout;
        Q_EMIT activeLayoutChanged(m_activeLayout);
    } else if (m_activeLayout == layout) {
        qCInfo(lcZonesLib) << "setActiveLayout: SKIPPED (already active):"
                           << (layout ? layout->name() : QStringLiteral("null"));
    } else {
        // Non-null but absent from m_layouts. Every other rejection path here
        // logs; this one returned in silence, so a caller passing a retired or
        // foreign Layout* saw no signal and no explanation.
        qCWarning(lcZonesLib) << "setActiveLayout: REFUSED (layout not owned by this registry):" << layout->name();
    }
}

void LayoutRegistry::setActiveLayoutById(const QUuid& id)
{
    setActiveLayout(layoutById(id));
}

PhosphorZones::Layout* LayoutRegistry::layoutForShortcut(AssignmentEntry::Mode mode, int number) const
{
    // Scrolling slots hold ScrollingTemplate ids — a distinct namespace
    // with no Layout* behind it; applyQuickLayout's scrolling arm reads the
    // slot id directly.
    if (mode == AssignmentEntry::Scrolling) {
        return nullptr;
    }
    const auto& slots = m_quickLayoutSlots[slotIndexFor(mode)];
    if (slots.contains(number)) {
        const QString& id = slots[number];
        if (PhosphorLayout::LayoutId::isAutotile(id))
            return nullptr;
        return layoutById(QUuid::fromString(id));
    }
    return nullptr;
}

void LayoutRegistry::applyQuickLayout(AssignmentEntry::Mode mode, int number, const QString& screenId)
{
    // A quick slot is a layout switch, like the cycle.
    const LayoutSwitchScope layoutSwitch(this);

    qCInfo(lcZonesLib) << "applyQuickLayout: mode=" << mode << "number=" << number << "screen=" << screenId;

    // Quick-slot shortcuts are explicit bindings. If the user cleared the
    // slot (setQuickLayoutSlot(mode, n, "")), pressing the shortcut must be a
    // no-op — falling back to m_layouts.at(number-1) silently resurrects
    // a layout the user deliberately unbound.

    // Scrolling slots hold native TEMPLATE ids: the press swaps the
    // context's template, never the engine. Same desktop/activity handling
    // as applyLayoutToScreen (write the screen's own desktop, clear a
    // shadowing activity-keyed entry). An unset slot is a no-op like the
    // other modes'.
    if (mode == AssignmentEntry::Scrolling) {
        const QString templateId = m_quickLayoutSlots[slotIndexFor(mode)].value(number);
        if (templateId.isEmpty()) {
            qCInfo(lcZonesLib) << "Quick slot" << number << "is unset for scrolling — no-op";
            return;
        }
        applyScrollingTemplateToScreen(screenId, templateId);
        return;
    }

    // Only manual-layout slots can be applied here: an autotile slot
    // resolves to an algorithm ID with no Layout*, and switching algorithms
    // needs the autotile engine, which lives in the daemon. The daemon's
    // shortcut handler applies autotile slots directly; see
    // daemon/shortcuts_wiring.cpp.
    auto layout = layoutForShortcut(mode, number);
    if (!layout) {
        qCInfo(lcZonesLib) << "Quick slot" << number << "is unset or not directly applicable — no-op";
        return;
    }

    qCDebug(lcZonesLib) << "Found layout for shortcut" << number << ":" << layout->name();
    applyLayoutToScreen(screenId, layout);
}

void LayoutRegistry::setQuickLayoutSlot(AssignmentEntry::Mode mode, int number, const QString& layoutId)
{
    if (number < 1 || number > QuickSlotCount) {
        qCWarning(lcZonesLib) << "Invalid quick layout slot number:" << number
                              << qUtf8Printable(QStringLiteral("(must be 1-%1)").arg(QuickSlotCount));
        return;
    }

    auto& slots = m_quickLayoutSlots[slotIndexFor(mode)];
    QString normalized;

    if (layoutId.isEmpty()) {
        normalized.clear();
    } else if (mode == AssignmentEntry::Scrolling) {
        // Scrolling slots hold native TEMPLATE ids, validated against the
        // template store (parity with the layoutById check below). Without a
        // wired store the id is neither validated nor refused (a test-only
        // configuration): it is stored as-is here, and
        // applyScrollingTemplateToScreen likewise accepts it at press time,
        // since its existence check is store-gated too.
        const QUuid parsed = QUuid::fromString(layoutId);
        if (parsed.isNull()) {
            qCWarning(lcZonesLib) << "Rejecting malformed template id for quick slot:" << layoutId;
            return;
        }
        if (m_scrollingTemplateStore && !m_scrollingTemplateStore->contains(parsed)) {
            qCWarning(lcZonesLib) << "Cannot assign non-existent template to quick slot:" << layoutId;
            return;
        }
        normalized = parsed.toString();
    } else if (PhosphorLayout::LayoutId::isAutotile(layoutId)) {
        // The explicit opt-out is not a bindable slot value: a quick slot is
        // an "apply this layout" binding, the opt-out has its own picker
        // card, and a press on such a slot was a silent dead press (the
        // controller's list keys the opt-out by the bare word, so
        // applyLayoutById("autotile:none") resolves nothing). The snapping
        // arm below already rejects the bare word through its UUID parse —
        // this keeps the two families symmetric.
        if (PhosphorLayout::LayoutId::extractAlgorithmId(layoutId) == NoTilingAlgorithm) {
            qCWarning(lcZonesLib) << "Rejecting the reserved opt-out id for quick slot:" << layoutId;
            return;
        }
        // Autotile IDs have no corresponding Layout* — accept as-is.
        normalized = layoutId;
    } else {
        // Reject non-UUID garbage up front so a bogus string doesn't
        // silently slip past layoutById (which would just return null
        // for a null-parsed UUID and surface as "non-existent layout"
        // — technically correct but misleading about the real cause).
        const QUuid parsed = QUuid::fromString(layoutId);
        if (parsed.isNull()) {
            qCWarning(lcZonesLib) << "Rejecting malformed layout id for quick slot:" << layoutId;
            return;
        }
        if (!layoutById(parsed)) {
            qCWarning(lcZonesLib) << "Cannot assign non-existent layout to quick slot:" << layoutId;
            return;
        }
        // Canonical braced spelling, matching the scrolling arm: the
        // id-keyed slot sweep in purgeLayoutIdFromAssignments compares exact
        // strings, so a caller's unbraced or upper-case spelling would
        // survive the delete of the layout it names.
        normalized = parsed.toString();
    }

    const bool hadPrevious = slots.contains(number);
    const QString previousValue = hadPrevious ? slots.value(number) : QString();
    if (normalized.isEmpty() ? !hadPrevious : (hadPrevious && previousValue == normalized)) {
        return;
    }

    if (normalized.isEmpty()) {
        slots.remove(number);
    } else {
        slots[number] = normalized;
    }

    if (!writeQuickLayouts()) {
        if (hadPrevious) {
            slots[number] = previousValue;
        } else {
            slots.remove(number);
        }
        return;
    }

    if (normalized.isEmpty()) {
        qCInfo(lcZonesLib) << "Cleared quick layout slot" << number << "mode=" << mode;
    } else if (mode == AssignmentEntry::Scrolling) {
        qCInfo(lcZonesLib) << "Assigned template" << normalized << "to quick slot" << number;
    } else if (PhosphorLayout::LayoutId::isAutotile(normalized)) {
        qCInfo(lcZonesLib) << "Assigned autotile layout" << normalized << "to quick slot" << number;
    } else {
        qCInfo(lcZonesLib) << "Assigned layout" << normalized << "to quick slot" << number;
    }
    Q_EMIT quickLayoutSlotsChanged();
}

void LayoutRegistry::setAllQuickLayoutSlots(AssignmentEntry::Mode mode, const QHash<int, QString>& slots)
{
    auto& target = m_quickLayoutSlots[slotIndexFor(mode)];
    const QHash<int, QString> previous = target;
    QHash<int, QString> next;

    // Set new slots (validate each one)
    for (auto it = slots.begin(); it != slots.end(); ++it) {
        int number = it.key();
        const QString& layoutId = it.value();

        if (number < 1 || number > QuickSlotCount) {
            qCWarning(lcZonesLib) << "Skipping invalid quick layout slot number:" << number;
            continue;
        }

        if (layoutId.isEmpty()) {
            // Empty means clear this slot
            continue;
        }

        // Anything that parses as a UUID is stored in its canonical braced
        // spelling, matching setQuickLayoutSlot: the id-keyed slot sweep in
        // purgeLayoutIdFromAssignments compares exact strings, so a caller's
        // unbraced or upper-case spelling would survive the delete of the
        // layout or template it names. Autotile ids are opaque tokens with no
        // canonical form and are stored verbatim.
        QString stored = layoutId;

        if (mode == AssignmentEntry::Scrolling) {
            // Template-id validation, mirroring setQuickLayoutSlot's
            // scrolling arm.
            const QUuid parsed = QUuid::fromString(layoutId);
            if (parsed.isNull()) {
                qCWarning(lcZonesLib) << "Skipping malformed template id for quick slot" << number << ":" << layoutId;
                continue;
            }
            if (m_scrollingTemplateStore && !m_scrollingTemplateStore->contains(parsed)) {
                qCWarning(lcZonesLib) << "Skipping non-existent template for quick slot" << number << ":" << layoutId;
                continue;
            }
            stored = parsed.toString();
        } else if (PhosphorLayout::LayoutId::isAutotile(layoutId)) {
            // Mirror setQuickLayoutSlot's refusal of the reserved opt-out id.
            // A quick slot is an "apply this layout" binding; the opt-out has
            // its own picker card, and a press on such a slot resolves nothing
            // (a silent dead press). Accepting it here while the single setter
            // refuses it let a bus batch write land the exact value the single
            // setter exists to keep out.
            if (PhosphorLayout::LayoutId::extractAlgorithmId(layoutId) == NoTilingAlgorithm) {
                qCWarning(lcZonesLib) << "Batch: skipping the reserved opt-out id for quick slot" << number << ":"
                                      << layoutId;
                continue;
            }
            // Autotile IDs have no corresponding Layout* — accept as-is.
        } else {
            // See setQuickLayoutSlot for the two-step parse/lookup
            // rationale — catches malformed UUID strings separately
            // from lookup-miss for clearer diagnostics.
            const QUuid parsed = QUuid::fromString(layoutId);
            if (parsed.isNull()) {
                qCWarning(lcZonesLib) << "Skipping malformed layout id for quick slot" << number << ":" << layoutId;
                continue;
            }
            if (!layoutById(parsed)) {
                qCWarning(lcZonesLib) << "Skipping non-existent layout for quick slot" << number << ":" << layoutId;
                continue;
            }
            stored = parsed.toString();
        }

        next[number] = stored;
        qCDebug(lcZonesLib) << "Batch: assigned layout" << layoutId << "to quick slot" << number << "mode=" << mode;
    }

    if (next == previous) {
        return;
    }

    target = std::move(next);
    if (!writeQuickLayouts()) {
        target = previous;
        return;
    }
    Q_EMIT quickLayoutSlotsChanged();
    qCInfo(lcZonesLib) << "Batch set" << target.size() << "quick layout slots for mode=" << mode;
}

bool LayoutRegistry::applyQuickLayoutSlotEdits(const QList<QuickSlotEdit>& edits)
{
    if (edits.isEmpty()) {
        return true;
    }

    QHash<int, QString> previous[3] = {m_quickLayoutSlots[0], m_quickLayoutSlots[1], m_quickLayoutSlots[2]};

    for (const QuickSlotEdit& edit : edits) {
        if (edit.slot < 1 || edit.slot > QuickSlotCount) {
            qCWarning(lcZonesLib) << "applyQuickLayoutSlotEdits: invalid slot" << edit.slot;
            continue;
        }
        auto& slots = m_quickLayoutSlots[slotIndexFor(edit.mode)];
        if (edit.layoutId.isEmpty()) {
            slots.remove(edit.slot);
            continue;
        }
        if (edit.mode == AssignmentEntry::Scrolling) {
            const QUuid parsed = QUuid::fromString(edit.layoutId);
            if (parsed.isNull()) {
                qCWarning(lcZonesLib) << "applyQuickLayoutSlotEdits: malformed template id:" << edit.layoutId;
                continue;
            }
            if (m_scrollingTemplateStore && !m_scrollingTemplateStore->contains(parsed)) {
                qCWarning(lcZonesLib) << "applyQuickLayoutSlotEdits: unknown template:" << edit.layoutId;
                continue;
            }
            slots[edit.slot] = parsed.toString();
        } else if (PhosphorLayout::LayoutId::isAutotile(edit.layoutId)) {
            if (PhosphorLayout::LayoutId::extractAlgorithmId(edit.layoutId) == NoTilingAlgorithm) {
                qCWarning(lcZonesLib) << "applyQuickLayoutSlotEdits: rejecting opt-out id:" << edit.layoutId;
                continue;
            }
            slots[edit.slot] = edit.layoutId;
        } else {
            const QUuid parsed = QUuid::fromString(edit.layoutId);
            if (parsed.isNull()) {
                qCWarning(lcZonesLib) << "applyQuickLayoutSlotEdits: malformed layout id:" << edit.layoutId;
                continue;
            }
            if (!m_layouts.isEmpty() && !layoutById(parsed)) {
                qCWarning(lcZonesLib) << "applyQuickLayoutSlotEdits: unknown layout:" << edit.layoutId;
                continue;
            }
            slots[edit.slot] = parsed.toString();
        }
    }

    if (!writeQuickLayouts()) {
        m_quickLayoutSlots[0] = std::move(previous[0]);
        m_quickLayoutSlots[1] = std::move(previous[1]);
        m_quickLayoutSlots[2] = std::move(previous[2]);
        return false;
    }

    const bool changed = m_quickLayoutSlots[0] != previous[0] || m_quickLayoutSlots[1] != previous[1]
        || m_quickLayoutSlots[2] != previous[2];
    if (changed) {
        Q_EMIT quickLayoutSlotsChanged();
    }
    return true;
}

void LayoutRegistry::cycleToPreviousLayout(const QString& screenId)
{
    cycleLayoutImpl(screenId, -1);
}

void LayoutRegistry::cycleToNextLayout(const QString& screenId)
{
    cycleLayoutImpl(screenId, +1);
}

void LayoutRegistry::createBuiltInLayouts()
{
    // Don't duplicate if already created (check for system layouts)
    for (auto* layout : m_layouts) {
        if (layout->isSystemLayout()) {
            return;
        }
    }

    // Create standard templates
    addLayout(PhosphorZones::Layout::createColumnsLayout(2, this));
    addLayout(PhosphorZones::Layout::createColumnsLayout(3, this));
    addLayout(PhosphorZones::Layout::createRowsLayout(2, this));
    addLayout(PhosphorZones::Layout::createGridLayout(2, 2, this));
    addLayout(PhosphorZones::Layout::createGridLayout(3, 2, this));
    addLayout(PhosphorZones::Layout::createPriorityGridLayout(this));
    addLayout(PhosphorZones::Layout::createFocusLayout(this));
}

QVector<PhosphorZones::Layout*> LayoutRegistry::builtInLayouts() const
{
    QVector<PhosphorZones::Layout*> result;
    for (auto* layout : m_layouts) {
        if (layout->isSystemLayout()) {
            result.append(layout);
        }
    }
    return result;
}

} // namespace PhosphorZones
