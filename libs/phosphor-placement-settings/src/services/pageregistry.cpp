// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "pageregistry.h"

#include "pages/pagekeys.h"
#include "pages/pagetopology.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/Logging.h>

#include <QHash>

namespace PhosphorPlacementSettings {

PageRegistry::PageRegistry(QObject* parent)
    : QObject(parent)
{
}

void PageRegistry::setApplication(PhosphorControl::ApplicationController* app)
{
    m_app = app;
    // Every page declared its simple/advanced tier at registration. Seed the
    // registry's mode from m_advancedMode (default simple) so the very first
    // sidebar build is already filtered — the registry's own default is
    // show-everything. The QML QtCore.Settings block in Main.qml pushes the
    // user's remembered choice in over this at startup.
    m_app->registry()->setShowAdvanced(m_advancedMode);

    // Sync activePage ↔ ApplicationController.currentPageId. Both directions
    // are guarded against re-entrancy by comparing the incoming value to the
    // already-stored one before propagating.
    m_app->setCurrentPageId(m_activePage);
    // `m_app` is the first connection's context object and the second
    // connection's sender, so Qt drops both when it is destroyed — no manual
    // null-guard on `m_app` inside the lambdas is needed.
    connect(this, &PageRegistry::activePageChanged, m_app, [this]() {
        if (m_app->currentPageId() != m_activePage) {
            m_app->setCurrentPageId(m_activePage);
        }
    });
    connect(m_app, &PhosphorControl::ApplicationController::currentPageIdChanged, this, [this]() {
        const QString id = m_app->currentPageId();
        if (id.isEmpty() || id == m_activePage) {
            return;
        }
        const QString previousActive = m_activePage;
        setActivePage(id);
        // m_app only ever holds a REGISTERED id (its setter refuses unknown
        // ones), but setActivePage can still leave m_activePage at
        // previousActive for one it has already accepted:
        //   * a registered id missing from validPageNames() is rejected with
        //     a DEBUG-level trace (the reject site explains why not a
        //     warning). Its only symptom is the sidebar row doing nothing;
        //     the registration/validPageNames parity test guards it;
        //   * the mode gate redirects a page the current mode hides (reached
        //     by a back/forward history step, for one) onto its counterpart or
        //     nearest visible ancestor leaf, and that can be the page already
        //     shown;
        //   * a re-entrant call is refused outright.
        // In each case m_activePage does not change, activePageChanged never
        // fires, and the first connection above never pulls m_app back, so
        // without this snap-back the two would diverge silently. Restore the
        // authoritative id.
        if (m_activePage == previousActive) {
            m_app->setCurrentPageId(m_activePage);
        }
    });
}

void PageRegistry::announceDirtyPages()
{
    // A fully-clean dirty set means no unsaved edit is TRACKED any more —
    // including a value-blind (per-screen) one, which stops being tracked at
    // the same moment its page leaves the set (a kebab Discard on that page
    // reaches here without ever passing through setNeedsSave(false)). Drop
    // the reconcile latch with it, or a stranded latch would disable the
    // value-based reconcile for the rest of the session.
    if (m_dirtyPages.isEmpty()) {
        m_valueBlindDirty = false;
    }
    if (m_emitDepth > 0) {
        m_emitPending = true;
        return;
    }
    Q_EMIT dirtyPagesChanged();
}

void PageRegistry::navigateTo(const QString& address)
{
    // Split the optional "#anchor" fragment. The page part flows through the
    // normal setActivePage path (parent→leaf redirect + dirty handling +
    // currentPageId sync); the fragment is keyed to the RESOLVED leaf so a
    // parent-id address still reveals on the leaf it redirects to. A
    // fragment-free address behaves byte-for-byte like setActivePage.
    const int hash = address.indexOf(QLatin1Char('#'));
    const QString page = (hash < 0) ? address : address.left(hash);
    const QString anchor = (hash < 0) ? QString() : address.mid(hash + 1);

    setActivePage(page);

    // Key the anchor to the resolved leaf, and only when that leaf is what
    // setActivePage actually landed on — the mode gate may have redirected a
    // hidden target to its counterpart (or Overview), where this anchor's
    // content does not exist; stashing it there would leave a stale pending
    // reveal for the next visit. A bogus address is rejected the same way.
    if (!anchor.isEmpty() && m_app != nullptr) {
        // Resolved lazily, inside the guard: resolveToLeaf walks the page tree
        // recursively for a category address, and an anchor-free navigateTo
        // (every sidebar click, every --page, every D-Bus call) has no use for
        // the result. setActivePage does its own resolve internally.
        const QString resolved = resolveToLeaf(page);
        if (validPageNames().contains(resolved) && m_activePage == resolved) {
            m_app->setPendingAnchor(resolved, anchor);
        }
    }
}

namespace {

// First navigable leaf below `parentId` in registration order, IGNORING the
// simple/advanced tier. Fallback for resolveToLeaf when a category's whole
// subtree is hidden by the current mode — the resolved leaf then trips the
// mode gate, which redirects to its counterpart or Overview.
QString firstLeafAnyMode(const PhosphorControl::PageRegistry* registry, const QString& parentId)
{
    const auto children = registry->childPages(parentId);
    for (const auto& child : children) {
        if (!child.qmlSource.isEmpty()) {
            return child.id;
        }
        const QString leaf = firstLeafAnyMode(registry, child.id);
        if (!leaf.isEmpty()) {
            return leaf;
        }
    }
    return {};
}

} // namespace

QString PageRegistry::resolveToLeaf(const QString& page) const
{
    // Valid leaf names (and unknown ids — the caller's validPageNames check
    // owns that rejection) pass through untouched; only registered virtual
    // nodes need resolving. Before the registry exists there is nothing to
    // resolve against.
    if (validPageNames().contains(page) || !m_app || !m_app->registry() || !m_app->registry()->hasPage(page)) {
        return page;
    }
    const auto* registry = m_app->registry();
    // Mode-aware first: land on the first leaf the CURRENT rail can show,
    // so e.g. --page=animations reaches animations-simple in simple mode
    // and animations-general in advanced mode.
    const QString visible = registry->firstVisibleLeafId(page);
    if (!visible.isEmpty()) {
        return visible;
    }
    const QString any = firstLeafAnyMode(registry, page);
    return any.isEmpty() ? page : any;
}

void PageRegistry::setActivePage(const QString& page)
{
    // Resolve parent category names to their first visible leaf for the
    // current mode (e.g. "snapping" → "snapping-simple" in simple mode and
    // "snapping-layouts" — the section's first rail row — in advanced mode)
    // against the live registry topology.
    const QString resolved = resolveToLeaf(page);

    if (!validPageNames().contains(resolved)) {
        // The page name arrives over D-Bus (SettingsAppAdaptor::setActivePage), so it is
        // caller-supplied and unbounded. A typo still deserves a trace, so keep one — at
        // debug rather than warning, which is what kept the log-flooding concern honest.
        // The NAME is echoed: a trace that cannot say which page was wrong carries none of
        // the information a typo trace exists for, and debug is off in production anyway.
        // Same treatment as the adaptor's unknown-key trace (settingsservice.cpp).
        qCDebug(PhosphorPlacementSettings::lcCore) << "Unknown settings page requested:" << page;
        return;
    }
    // Mode gate: a deep link / CLI --page / D-Bus request, a stale history
    // entry, or a mode flip (setAdvancedMode re-runs this on the current page)
    // may target a page the active mode hides. Redirect onto a page the rail
    // can actually show rather than stranding the user on a hidden one.
    // Internal rail clicks always name a visible page, so this only fires for
    // out-of-band navigation and mode changes. Driven entirely by the
    // registry's per-page tier + counterpart declarations: a hidden page goes
    // to its declared other-mode counterpart when that is itself showable,
    // else to Overview (which is Always-visible, so there is no recursion).
    QString target = resolved;
    if (m_app && m_app->registry() && !m_app->registry()->pageAllowedInCurrentMode(target)) {
        const QString counterpart = m_app->registry()->entry(target).counterpartId;
        if (!counterpart.isEmpty() && validPageNames().contains(counterpart)
            && m_app->registry()->pageAllowedInCurrentMode(counterpart)) {
            qCDebug(PhosphorPlacementSettings::lcCore)
                << "Page" << target << "is hidden in the current mode; redirecting to its"
                << "counterpart" << counterpart;
            target = counterpart;
        } else {
            // No counterpart. Before falling all the way back to Overview, walk
            // up the ancestry and take the nearest ancestor that still has a
            // visible leaf: a user on Animations → Windows who flips to simple
            // mode wants the simple Animations surface, not the dashboard.
            // Most AdvancedOnly pages declare no counterpart (only the three
            // condensed surfaces do), so without this the mode toggle throws
            // away the user's location for the majority of the catalog.
            // Nearest-first: parentChainFor returns the chain root-first.
            QString fallback;
            const QStringList chain = m_app->parentChainFor(target);
            for (auto it = chain.crbegin(); it != chain.crend(); ++it) {
                const QString leaf = m_app->registry()->firstVisibleLeafId(*it);
                // Re-test the gate's own predicate on the candidate.
                // firstVisibleLeafId filters DESCENDANTS but never asks whether
                // the ancestor it was handed is itself reachable, so for an
                // AdvancedOnly/SimpleOnly category it can hand back a leaf whose
                // ancestry is filtered — including the very target we are
                // redirecting away from. Every virtual parent is Always today,
                // so this cannot fire yet; checking here means it never can.
                if (!leaf.isEmpty() && validPageNames().contains(leaf)
                    && m_app->registry()->pageAllowedInCurrentMode(leaf)) {
                    fallback = leaf;
                    break;
                }
            }
            if (fallback.isEmpty()) {
                fallback = QStringLiteral("overview");
            }
            qCDebug(PhosphorPlacementSettings::lcCore)
                << "Page" << target << "is hidden in the current mode; redirecting to" << fallback;
            target = fallback;
        }
    }
    // Reentrancy guard: a slot connected to activePageChanged that
    // calls setActivePage again (e.g. a CLI --page handler that
    // redirects to a fallback page) would otherwise re-trigger
    // m_navigating toggling, leaving the toggle in an unspecified state
    // if the inner call set m_navigating = false before the outer call's
    // restore ran. Returning early on re-entry keeps m_navigating's
    // false→true→false window symmetric per public-entry call.
    if (m_settingActivePage) {
        qCWarning(PhosphorPlacementSettings::lcCore)
            << "setActivePage: reentrant call refused (already setting active page to" << m_activePage << ")";
        return;
    }
    if (m_activePage != target) {
        // m_navigating suppresses the dirty marks of the settings NOTIFYs —
        // the QML Loader reacts synchronously to activePageChanged and new
        // page creation may trigger NOTIFY signals that would otherwise mark
        // pages dirty. Both flags are raised through the RAII scope rather
        // than hand-restored: the emit below synchronously runs arbitrary QML
        // page construction, and an exception escaping it would otherwise
        // strand m_navigating raised (dirty tracking suppressed for the rest
        // of the session) and m_settingActivePage raised (every later
        // navigation refused as reentrant).
        const ScopedFlag activePageScope(m_settingActivePage);
        const ScopedFlag navigatingScope(m_navigating);
        m_activePage = target;
        Q_EMIT activePageChanged();
        Q_EMIT activeDirtyScopeChanged();
    }
}

void PageRegistry::setAdvancedMode(bool advanced)
{
    if (m_advancedMode == advanced) {
        return;
    }
    m_advancedMode = advanced;
    // Pages bind card/row `visible:` to advancedMode — let them re-evaluate
    // first, then re-filter the rail.
    Q_EMIT advancedModeChanged();
    if (m_app && m_app->registry()) {
        m_app->registry()->setShowAdvanced(advanced);
    }
    // A mode flip can hide the page we're on (an advanced-only page when
    // entering simple, or the SimpleOnly animations page when entering
    // advanced). Re-run setActivePage against the current page: its gate
    // redirects to a visible page when hidden and no-ops when still visible.
    setActivePage(m_activePage);
    // Unconditionally, AFTER that call. A page visible in both modes does not
    // move, so setActivePage's own guard suppresses activePageChanged and with
    // it the scope signal — yet the flip is exactly when the scope can change,
    // because it changes which siblings are visible. Leaving this to
    // setActivePage stranded every QML binding on the pre-flip scope, which is
    // how the page kebab came to offer a Discard narrower than the badge next
    // to it reported. Cheap to over-emit: the property is a bounded walk and
    // its consumers are a handful of bindings.
    Q_EMIT activeDirtyScopeChanged();
}

void PageRegistry::markEdited()
{
    // The target is the top of the external-edit stack when set (sidebar /
    // global widgets that mutate settings owned by a different page than the
    // one the user is viewing), otherwise m_activePage. Parent categories
    // ("snapping", "tiling") are never the active page — setActivePage
    // redirects them to their first child — so the target always resolves to
    // a concrete leaf page.
    {
        // Walk down to the topmost entry that names a page. beginExternalEdit
        // pushes an empty sentinel when its id does not resolve, so the stack
        // stays balanced against endExternalEdit's unconditional pop; such a
        // scope contributes no target of its own and must fall through to the
        // enclosing one (or m_activePage) rather than steal or erase it.
        QString target = m_activePage;
        for (auto it = m_externalEditStack.crbegin(); it != m_externalEditStack.crend(); ++it) {
            if (!it->isEmpty()) {
                target = *it;
                break;
            }
        }
        // The target must resolve to a concrete leaf page; a parent-category id
        // (registered in the page tree but not a navigable leaf) would poison
        // m_dirtyPages with a page the user never directly edits. Assert in
        // debug, and in release skip the insert rather than dirtying a
        // redirect target.
        const bool isVirtualNode =
            m_app && m_app->registry() && m_app->registry()->hasPage(target) && !validPageNames().contains(target);
        Q_ASSERT(!isVirtualNode);
        if (isVirtualNode) {
            return;
        }
        if (syncDirtyMembership(target, true)) {
            announceDirtyPages();
        }
    }
}

void PageRegistry::clearDirty()
{
    if (!m_dirtyPages.isEmpty()) {
        m_dirtyPages.clear();
        m_valueBlindDirty = false;
        announceDirtyPages();
    } else {
        m_valueBlindDirty = false;
    }
}

void PageRegistry::setValueBlindDirty()
{
    // Latched only when something is actually tracked, so markEdited's
    // virtual-node early return cannot strand the latch with an empty dirty
    // set.
    if (!m_dirtyPages.isEmpty()) {
        m_valueBlindDirty = true;
    }
}

void PageRegistry::recomputeDirtyPages(const std::function<bool(const QString&)>& isDirty)
{
    // Start the recompute from an EMPTY set, not from the existing membership:
    // isPageDirty falls back to the membership for any page with no
    // value-based rule of its own, so an entry left over from before would
    // keep re-electing itself forever.
    const QSet<QString> before = m_dirtyPages;
    m_dirtyPages.clear();
    for (const QString& page : validPageNames()) {
        if (isDirty(page))
            m_dirtyPages.insert(page);
    }
    // A recompute is a clean transition unconditionally: any value-blind
    // (per-screen) edit was reset with everything else, so drop the reconcile
    // latch even when the recomputed membership happens to match.
    m_valueBlindDirty = false;
    if (m_dirtyPages != before) {
        // Through the wrapper (not a bare emit) so this path honors the
        // BatchScope coalescing like every other membership change.
        announceDirtyPages();
    }
}

QStringList PageRegistry::dirtyPages() const
{
    // Order is unspecified — QML uses this only as a binding dependency
    // and calls isPageDirty() for the actual lookup.
    return QStringList(m_dirtyPages.begin(), m_dirtyPages.end());
}

bool PageRegistry::syncDirtyMembership(const QString& page, bool dirty)
{
    if (dirty) {
        if (m_dirtyPages.contains(page)) {
            return false;
        }
        m_dirtyPages.insert(page);
        return true;
    }
    return m_dirtyPages.remove(page);
}

void PageRegistry::beginExternalEdit(const QString& page)
{
    // The ids of the sections with a sidebar enable toggle (the three
    // placement modes, and workspaces) resolve to the page that OWNS the
    // feature's enable key, not to the section's first visible leaf. The only
    // callers that pass a bare section id are the sidebar's enable toggle and
    // its section-disable confirm (Main.qml / ConfirmDialogs.qml), and the
    // edit inside their envelope is precisely that enable flip — value-based
    // dirtiness for the key lives on its manifest owner. resolveToLeaf would
    // land on the section's first visible leaf instead, which since the
    // library pages lead each mode section is a never-dirty page
    // (isLibraryPage) that would swallow the attribution. Workspaces' first
    // leaf happens to be its owner today; listing it keeps the attribution
    // from depending on registration order.
    static const QHash<QString, QString> kModeEnableOwners = [] {
        QHash<QString, QString> owners{
            {QStringLiteral("snapping"), QStringLiteral("snapping-overlay-behavior")},
            {QStringLiteral("tiling"), QStringLiteral("tiling-behavior")},
            {QStringLiteral("scrolling"), QStringLiteral("scrolling-columns")},
        };
        if (placementSettingsHost().supportsDynamicWorkspaces) {
            owners.insert(QStringLiteral("workspaces"), QStringLiteral("workspaces-behavior"));
        }
        return owners;
    }();
    const QString ownerMapped = kModeEnableOwners.value(page, page);
    // Resolve any OTHER parent category to its canonical leaf — same rules as
    // setActivePage.
    const QString resolved = resolveToLeaf(ownerMapped);
    if (!validPageNames().contains(resolved)) {
        qCWarning(PhosphorPlacementSettings::lcCore) << "beginExternalEdit: unknown page" << page;
        // Push an empty sentinel anyway. ExternalEditScope's destructor calls
        // endExternalEdit unconditionally, so returning without pushing would
        // pop an entry this scope never owned: with an enclosing envelope open
        // it would steal that envelope's target and misattribute every later
        // edit, and with none it would trip endExternalEdit's unbalanced-pop
        // assert. An empty entry names no page, so setNeedsSave skips past it
        // to the enclosing target.
        m_externalEditStack.push(QString());
        return;
    }
    // Push onto the stack so nested begin/end pairs restore the outer
    // target on pop instead of clearing the wrap entirely. This is
    // genuinely reachable: an animations-page pendingChangesChanged
    // handler can fire synchronously while the controller is inside a
    // rules-driven external-edit envelope, and the inner pair
    // must not erase the outer target.
    m_externalEditStack.push(resolved);
}

void PageRegistry::endExternalEdit()
{
    if (m_externalEditStack.isEmpty()) {
        // Defense-in-depth: an unmatched end means a begin was lost or
        // a caller is double-popping. Warn so the failure is visible
        // instead of silently no-oping (the previous QString-clear
        // form was equally silent, but a stack pop on empty would
        // crash in debug builds without this guard).
        qCWarning(PhosphorPlacementSettings::lcCore) << "endExternalEdit: stack is empty — unmatched end?";
        Q_ASSERT_X(false, "PageRegistry::endExternalEdit",
                   "endExternalEdit called with no matching beginExternalEdit on the stack.");
        return;
    }
    // Drops empty sentinels the same way as real targets: the sentinel exists
    // only to keep this pop paired with a begin that could not resolve its id,
    // and it already carries "no target" for setNeedsSave.
    m_externalEditStack.pop();
}

namespace {

// Visible pages under `parentId` that the rail can render as a row of their
// own (a non-empty qmlSource), counted only up to `limit` so the caller can ask
// "more than one?" without walking a whole subtree. Library pages are skipped:
// they are never dirty and own no resettable state (isLibraryPage), so they
// neither need dirtyScopeFor's hoist nor block it — counting them would stop
// the condensed pages' hoist the moment a library leaf sits beside them, which
// is exactly the topology the per-mode page split created. Every OTHER
// navigable leaf still counts, which is what keeps the hoist from crossing a
// surface that speaks for its own config (e.g. window-appearance under
// appearance).
int visibleNavigableCount(const PhosphorControl::PageRegistry& registry, const QString& parentId, int limit,
                          int depth = 0)
{
    // The real tree is four levels deep at most; 8 is deliberate slack (2x) so
    // the bound never trips on a valid registry and only makes a malformed or
    // cyclic one terminate instead of spinning.
    if (depth > 8) {
        return limit;
    }
    int n = 0;
    const auto children = registry.visibleChildPages(parentId);
    for (const PhosphorControl::PageRegistry::Entry& child : children) {
        if (!child.qmlSource.isEmpty() && !isLibraryPage(child.id)) {
            ++n;
        }
        if (n >= limit) {
            return n;
        }
        n += visibleNavigableCount(registry, child.id, limit - n, depth + 1);
        if (n >= limit) {
            return n;
        }
    }
    return n;
}

} // namespace

QString PageRegistry::activeDirtyScope() const
{
    return dirtyScopeFor(m_activePage);
}

QString PageRegistry::dirtyScopeFor(const QString& pageId) const
{
    if (m_app == nullptr || m_app->registry() == nullptr || !m_app->registry()->hasPage(pageId)) {
        return pageId;
    }
    const PhosphorControl::PageRegistry& registry = *m_app->registry();
    // Only a CONDENSED surface hoists. A page that exists in both modes speaks
    // for itself in both, so widening its scope would badge it for edits it
    // cannot show and its own Reset/Discard cannot reach — which is the defect
    // this function exists to remove, not to relocate. `snapping-layouts` is
    // the case that proves it: it is visible in simple mode alongside the
    // condensed snapping page, and an ungated walk up to `snapping` would
    // badge the library for staged snapping edits it has no control over.
    if (registry.entry(pageId).visibility != PhosphorControl::PageRegistry::PageVisibility::SimpleOnly) {
        return pageId;
    }
    QString scope = pageId;
    for (int hop = 0; hop < 8; ++hop) {
        const QString parent = registry.parentIdOf(scope);
        // Only ids pageGroupChildren knows aggregate a subtree. isPageDirty and
        // discardPage both dispatch on that map, so stopping here keeps the
        // scope to something they can actually act on.
        if (parent.isEmpty() || !pageGroupChildren().contains(parent)) {
            break;
        }
        if (visibleNavigableCount(registry, parent, 2) != 1) {
            break;
        }
        scope = parent;
    }
    return scope;
}

} // namespace PhosphorPlacementSettings
