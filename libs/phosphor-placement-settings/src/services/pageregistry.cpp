// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "pageregistry.h"

#include "pageids.h"
#include "pages/pagekeys.h"
#include "pages/pagetopology.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorEngineRuntime/Logging.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>

#include <QHash>

namespace PhosphorPlacementSettings {

PageRegistry::PageRegistry(QObject* parent)
    : QObject(parent)
{
}

void PageRegistry::setApplication(PhosphorControl::ApplicationController* app)
{
    if (app == nullptr) {
        qCWarning(PhosphorPlacementSettings::lcCore) << "setApplication: no application given, the registry keeps none";
        return;
    }
    // A second call would add every connection below again, so each change
    // of the host would be announced twice.
    if (m_appSet) {
        qCWarning(PhosphorPlacementSettings::lcCore) << "setApplication: the registry already follows an application";
        return;
    }
    m_appSet = true;
    m_app = app;
    // The host owns the mode. Each page declared its simple or advanced tier
    // at registration, and the host's page tree filters the rail by it. The
    // registry only announces a flip: the pages bind their rows to
    // advancedMode, and a flip changes which siblings are visible, so the
    // dirty scope of the active page can change too.
    connect(app->registry(), &PhosphorControl::PageRegistry::showAdvancedChanged, this,
            &PageRegistry::advancedModeChanged);
    // The scope of a condensed page reads the visibility of its siblings in
    // the host's tree. A mode flip, a restamp, a hidden page and a new page
    // all change that visibility, and the tree announces each of them.
    const auto scopesMoved = [this]() {
        Q_EMIT dirtyScopesChanged();
        Q_EMIT activeDirtyScopeChanged();
    };
    connect(app->registry(), &PhosphorControl::PageRegistry::visibleSetChanged, this, scopesMoved);
    connect(app->registry(), &PhosphorControl::PageRegistry::pageRegistered, this, scopesMoved);
    // The host owns the current page. The application is the sender, so Qt drops the
    // connection when it is destroyed.
    connect(app, &PhosphorControl::ApplicationController::currentPageIdChanged, this, &PageRegistry::followCurrentPage);
    // advancedMode() read false until now. A host that is already in the
    // advanced mode changes it, so announce it to the bindings made before.
    if (advancedMode()) {
        Q_EMIT advancedModeChanged();
    }
    // Without the host every page was its own scope. In the simple mode a
    // condensed page now speaks for its group.
    Q_EMIT dirtyScopesChanged();
    Q_EMIT activeDirtyScopeChanged();
    followCurrentPage();
}

void PageRegistry::followCurrentPage()
{
    if (!m_app) {
        return;
    }
    // The page of another module, or no page, leaves no active page of this
    // module. An edit then marks only the page of an external-edit envelope.
    QString local = localPageId(m_app->currentPageId());
    if (!validPageNames().contains(local)) {
        local.clear();
    }
    if (local == m_activePage) {
        return;
    }
    if (m_settingActivePage) {
        // A handler of activePageChanged navigated again. The application
        // moved, so follow it after the outer announcement, not inside it.
        QMetaObject::invokeMethod(this, &PageRegistry::followCurrentPage, Qt::QueuedConnection);
        return;
    }
    showPage(local);
}

void PageRegistry::showPage(const QString& target)
{
    // m_navigating suppresses the dirty marks of the settings NOTIFYs. The
    // QML Loader reacts synchronously to activePageChanged, and the new page
    // can fire NOTIFY signals that would otherwise mark pages dirty. Both
    // flags are raised through the RAII scope rather than restored by hand.
    // The emit below runs arbitrary QML page construction, and an exception
    // that escaped it would otherwise leave m_navigating raised (no dirty
    // tracking for the rest of the session) and m_settingActivePage raised
    // (every later navigation refused as reentrant).
    const ScopedFlag activePageScope(m_settingActivePage);
    const ScopedFlag navigatingScope(m_navigating);
    m_activePage = target;
    Q_EMIT activePageChanged();
    Q_EMIT activeDirtyScopeChanged();
}

bool PageRegistry::advancedMode() const
{
    return m_app && m_app->registry() != nullptr && m_app->registry()->showAdvanced();
}

void PageRegistry::announceDirtyPages()
{
    // A fully-clean dirty set means no unsaved edit is TRACKED any more,
    // including a value-blind (per-screen) one, which stops being tracked at
    // the same moment its page leaves the set (a kebab Discard on that page
    // reaches here without ever passing through setNeedsSave(false)). Drop
    // the reconcile latch with it, or a stranded latch would disable the
    // value-based reconcile for the rest of the session. An edit with no
    // page is still tracked, so the latch stays with it: a per-screen edit
    // made while the host shows another module must survive the reconcile.
    if (m_dirtyPages.isEmpty() && !m_unattributedEdit) {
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
    // Split the optional "#anchor" fragment. The page part goes through
    // setActivePage (the redirect of a parent to its leaf, the mode gate and
    // the request to the application). The fragment is keyed to the resolved
    // leaf, so an address of a parent still reveals on the leaf that it
    // redirects to.
    const int hash = address.indexOf(QLatin1Char('#'));
    const QString page = (hash < 0) ? address : address.left(hash);
    const QString anchor = (hash < 0) ? QString() : address.mid(hash + 1);

    setActivePage(page);

    // Key the anchor to the resolved leaf, and only when that leaf is the page
    // that the window shows now. The mode gate can redirect a hidden target
    // to its counterpart, where the content of this anchor does not exist,
    // and a reveal stashed there would wait for the next visit. An unknown
    // address is refused the same way.
    if (!anchor.isEmpty() && m_app) {
        // Resolved here, inside the guard: resolveToLeaf walks the page tree
        // for a category address, and a navigation with no anchor has no use
        // for the result.
        const QString resolved = resolveToLeaf(page);
        if (validPageNames().contains(resolved) && m_activePage == resolved) {
            m_app->setPendingAnchor(scopedPageId(resolved), anchor);
        }
    }
}

namespace {

// The first navigable leaf below the scoped id `parentId`, in the order of
// registration, in any mode. The fallback of resolveToLeaf when the current
// mode hides the whole subtree of a category. The mode gate then redirects
// the leaf to its counterpart. Returns a scoped id.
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
    // Valid leaf names pass through untouched, and so do unknown ids, which
    // the caller's validPageNames check refuses. Only registered virtual
    // nodes need resolving. Before the application is set there is nothing
    // to resolve against.
    if (validPageNames().contains(page) || !m_app || !m_app->registry()) {
        return page;
    }
    const auto* registry = m_app->registry();
    const QString scoped = scopedPageId(page);
    if (!registry->hasPage(scoped)) {
        return page;
    }
    // The current mode first: land on the first leaf that the rail shows now,
    // so that "animations" reaches animations-simple in simple mode and
    // animations-general in advanced mode.
    const QString visible = localPageId(registry->firstVisibleLeafId(scoped));
    if (!visible.isEmpty()) {
        return visible;
    }
    const QString any = localPageId(firstLeafAnyMode(registry, scoped));
    return any.isEmpty() ? page : any;
}

void PageRegistry::setActivePage(const QString& page)
{
    // A reentrant call is refused: a handler of activePageChanged that
    // navigates again would toggle the flags of the outer announcement.
    if (m_settingActivePage) {
        qCWarning(PhosphorPlacementSettings::lcCore)
            << "setActivePage: reentrant call refused (already setting active page to" << m_activePage << ")";
        return;
    }
    // Resolve parent category names to their first visible leaf for the
    // current mode (for example "snapping" to "snapping-simple" in simple
    // mode, and to "snapping-layouts", the first row of the section, in
    // advanced mode) against the live page tree.
    const QString resolved = resolveToLeaf(page);

    if (!validPageNames().contains(resolved)) {
        // The page name can come from a deep link, so it is caller-supplied.
        // A typo deserves a trace that names the page, at debug level so
        // that a stream of bad names cannot flood the log.
        qCDebug(PhosphorPlacementSettings::lcCore) << "Unknown settings page requested:" << page;
        return;
    }
    // The mode gate: a deep link or a stale address can name a page that the
    // current mode hides. Redirect it to a page that the rail shows. A hidden
    // page goes to its counterpart in the other mode when the rail shows that
    // one, else to its nearest ancestor that has a visible leaf. The host owns
    // the rest: with neither, the request is refused and the host stays where
    // it is.
    QString target = resolved;
    if (m_app && m_app->registry()) {
        const PhosphorControl::PageRegistry& registry = *m_app->registry();
        const QString scopedTarget = scopedPageId(target);
        if (registry.hasPage(scopedTarget) && !registry.pageAllowedInCurrentMode(scopedTarget)) {
            const QString counterpart = localPageId(registry.entry(scopedTarget).counterpartId);
            if (!counterpart.isEmpty() && validPageNames().contains(counterpart)
                && registry.pageAllowedInCurrentMode(scopedPageId(counterpart))) {
                qCDebug(PhosphorPlacementSettings::lcCore)
                    << "Page" << target << "is hidden in the current mode. It goes to its counterpart" << counterpart;
                target = counterpart;
            } else {
                // No counterpart. Walk up the ancestry and take the nearest
                // ancestor that still has a visible leaf: a user on
                // Animations, Windows who asks for it in simple mode wants
                // the simple Animations page. parentChainFor returns the
                // chain from the root, so walk it from the end.
                QString fallback;
                const QStringList chain = m_app->parentChainFor(scopedTarget);
                for (auto it = chain.crbegin(); it != chain.crend(); ++it) {
                    const QString scopedLeaf = registry.firstVisibleLeafId(*it);
                    const QString leaf = localPageId(scopedLeaf);
                    // Test the gate again on the candidate. firstVisibleLeafId
                    // filters the descendants but not the ancestor that it was
                    // given, so for a hidden category it can return a leaf
                    // whose ancestry is filtered.
                    if (!leaf.isEmpty() && validPageNames().contains(leaf)
                        && registry.pageAllowedInCurrentMode(scopedLeaf)) {
                        fallback = leaf;
                        break;
                    }
                }
                if (fallback.isEmpty()) {
                    qCDebug(PhosphorPlacementSettings::lcCore)
                        << "Page" << target << "is hidden in the current mode and has no visible page to go to";
                    return;
                }
                qCDebug(PhosphorPlacementSettings::lcCore)
                    << "Page" << target << "is hidden in the current mode. It goes to" << fallback;
                target = fallback;
            }
        }
    }
    if (m_activePage == target) {
        return;
    }
    if (m_app) {
        // Ask the application. Its currentPageIdChanged moves the active page
        // (followCurrentPage). A page that it does not know leaves both as
        // they are.
        m_app->setCurrentPageId(scopedPageId(target));
        return;
    }
    showPage(target);
}

void PageRegistry::markEdited(const std::function<bool(const QString&)>& isDirty,
                              const std::function<bool(const QString&)>& canHold)
{
    // The target is the top of the external-edit stack when it is set: a
    // control outside the page that the user views edits the settings of
    // another page. Otherwise it is the active page. A parent category is
    // never the active page, because setActivePage redirects it to its first
    // child, so the target is a leaf page.
    //
    // Walk down to the topmost entry that names a page. beginExternalEdit
    // pushes an empty entry when its id does not resolve, so that the stack
    // stays balanced against the pop of endExternalEdit. Such an entry has no
    // target of its own, and the enclosing one (or the active page) applies.
    QString target = m_activePage;
    for (auto it = m_externalEditStack.crbegin(); it != m_externalEditStack.crend(); ++it) {
        if (!it->isEmpty()) {
            target = *it;
            break;
        }
    }
    if (!target.isEmpty() && canHold && !canHold(target)) {
        target.clear();
    }
    // While the host shows a page of another module, or none, an edit
    // outside an envelope has no target. It is still a staged write of the
    // config, and Apply saves only while a page is dirty, so dropping it
    // would lose it. Mark every page that the value truth finds dirty, and
    // keep it as an edit with no page too: a page whose truth is its mark
    // cannot see it, and a later Discard of a marked page must not take it.
    // The reconcile of the session drops it once the store holds no edit.
    if (target.isEmpty()) {
        const BatchScope batch(*this);
        if (isDirty) {
            markDirtyPages(isDirty);
        }
        keepUnattributedEdit();
        return;
    }
    // A parent category (registered in the page tree but not a navigable
    // leaf) would put into m_dirtyPages a page that the user never edits.
    // Assert in a debug build, and skip the mark in a release build.
    const bool isVirtualNode = m_app && m_app->registry() && m_app->registry()->hasPage(scopedPageId(target))
        && !validPageNames().contains(target);
    Q_ASSERT(!isVirtualNode);
    if (isVirtualNode) {
        return;
    }
    if (syncDirtyMembership(target, true)) {
        announceDirtyPages();
    }
}

void PageRegistry::clearDirty()
{
    const bool wasDirty = hasDirtyPages();
    m_dirtyPages.clear();
    m_valueBlindDirty = false;
    m_unattributedEdit = false;
    if (wasDirty) {
        announceDirtyPages();
    }
}

void PageRegistry::setValueBlindDirty()
{
    // Latched only when something is actually tracked, so markEdited's
    // virtual-node early return cannot strand the latch with an empty dirty
    // set. An edit with no page counts, so a per-screen edit made while the
    // host shows another module keeps the reconcile off too.
    if (hasDirtyPages()) {
        m_valueBlindDirty = true;
    }
}

void PageRegistry::clearValueBlindDirty()
{
    m_valueBlindDirty = false;
}

void PageRegistry::dropUnattributedEdit(const std::function<bool()>& storeHasEdits)
{
    if (!m_unattributedEdit || m_valueBlindDirty || !storeHasEdits || storeHasEdits()) {
        return;
    }
    m_unattributedEdit = false;
    announceDirtyPages();
}

void PageRegistry::markDirtyPages(const std::function<bool(const QString&)>& isDirty)
{
    bool changed = false;
    for (const QString& page : validPageNames()) {
        if (!m_dirtyPages.contains(page) && isDirty(page)) {
            m_dirtyPages.insert(page);
            changed = true;
        }
    }
    if (changed) {
        announceDirtyPages();
    }
}

void PageRegistry::keepUnattributedEdit()
{
    if (!m_unattributedEdit) {
        m_unattributedEdit = true;
        announceDirtyPages();
    }
}

void PageRegistry::recomputeDirtyPages(const std::function<bool(const QString&)>& isDirty)
{
    // Start the recompute from an EMPTY set, not from the existing membership:
    // isPageDirty falls back to the membership for any page with no
    // value-based rule of its own, so an entry left over from before would
    // keep re-electing itself forever.
    const QSet<QString> before = m_dirtyPages;
    const bool hadUnattributedEdit = m_unattributedEdit;
    m_dirtyPages.clear();
    for (const QString& page : validPageNames()) {
        if (isDirty(page))
            m_dirtyPages.insert(page);
    }
    // No page can answer for a value-blind (per-screen) edit or an edit with
    // no page, so both go. The caller either reset these edits, or looks at
    // the store after this (keepUnattributedEdit).
    m_valueBlindDirty = false;
    m_unattributedEdit = false;
    if (m_dirtyPages != before || hadUnattributedEdit) {
        // Through the wrapper (not a bare emit) so this path honors the
        // BatchScope coalescing like every other membership change.
        announceDirtyPages();
    }
}

QStringList PageRegistry::dirtyPages() const
{
    // Order is unspecified. QML uses this only as a binding dependency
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
    // callers that pass a bare section id are the host's sidebar enable
    // toggle and the confirmation that turns a section off, and the edit
    // inside their envelope is precisely that enable flip. Value-based
    // dirtiness for the key lives on its manifest owner. resolveToLeaf would
    // land on the section's first visible leaf instead, which since the
    // library pages lead each mode section is a never-dirty page
    // (isLibraryPage) that would swallow the attribution. Workspaces' first
    // leaf happens to be its owner today; listing it keeps the attribution
    // from depending on registration order.
    static const QHash<QString, QString> kModeEnableOwners{
        {QStringLiteral("snapping"), QStringLiteral("snapping-overlay-behavior")},
        {QStringLiteral("tiling"), QStringLiteral("tiling-behavior")},
        {QStringLiteral("scrolling"), QStringLiteral("scrolling-columns")},
    };
    static const QHash<QString, QString> kModeEnableOwnersWithWorkspaces{
        {QStringLiteral("snapping"), QStringLiteral("snapping-overlay-behavior")},
        {QStringLiteral("tiling"), QStringLiteral("tiling-behavior")},
        {QStringLiteral("scrolling"), QStringLiteral("scrolling-columns")},
        {QStringLiteral("workspaces"), QStringLiteral("workspaces-behavior")},
    };
    const auto& owners = PhosphorPlacementControlCore::PlacementControlSession::activeSupportsDynamicWorkspaces()
        ? kModeEnableOwnersWithWorkspaces
        : kModeEnableOwners;
    const QString ownerMapped = owners.value(page, page);
    // Resolve any OTHER parent category to its canonical leaf (same rules as
    // setActivePage).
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

// Visible pages under the scoped id `parentId` that the rail can render as a row of their
// own (a non-empty qmlSource), counted only up to `limit` so the caller can ask
// "more than one?" without walking a whole subtree. Library pages are skipped:
// they are never dirty and own no resettable state (isLibraryPage), so they
// neither need dirtyScopeFor's hoist nor block it. Counting them would stop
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
        if (!child.qmlSource.isEmpty() && !isLibraryPage(localPageId(child.id))) {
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
    if (!m_app || m_app->registry() == nullptr || !m_app->registry()->hasPage(scopedPageId(pageId))) {
        return pageId;
    }
    const PhosphorControl::PageRegistry& registry = *m_app->registry();
    // Only a condensed page widens its scope. A page that exists in both
    // modes speaks for itself in both. A wider scope would mark it for edits
    // that it cannot show and that its own Reset and Discard cannot reach.
    // `snapping-layouts` shows why: simple mode shows it beside the condensed
    // snapping page, and a walk up to `snapping` would mark the library for
    // staged snapping edits that it has no control over.
    if (registry.entry(scopedPageId(pageId)).visibility != PhosphorControl::PageRegistry::PageVisibility::SimpleOnly) {
        return pageId;
    }
    QString scope = pageId;
    for (int hop = 0; hop < 8; ++hop) {
        const QString parent = localPageId(registry.parentIdOf(scopedPageId(scope)));
        // Only the ids that pageGroupChildren knows group a subtree.
        // isPageDirty and discardPage both look them up in that map, so the
        // scope stops at an id that they can act on.
        if (parent.isEmpty() || !pageGroupChildren().contains(parent)) {
            break;
        }
        if (visibleNavigableCount(registry, scopedPageId(parent), 2) != 1) {
            break;
        }
        scope = parent;
    }
    return scope;
}

} // namespace PhosphorPlacementSettings
