// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStack>
#include <QString>
#include <QStringList>

#include <functional>

namespace PhosphorControl {
class ApplicationController;
}

namespace PhosphorPlacementSettings {

/// Which page of the module the window shows and which pages have unsaved
/// changes.
///
/// The ApplicationController of the host owns the current page and the simple
/// or advanced mode. This registry follows both: the active page is the local
/// id of the current page when the host shows a page of this module, and
/// empty otherwise. The mode is the showAdvanced of the host's page tree. The
/// registry never sets the mode. It asks the application for a page when the
/// module navigates (setActivePage, navigateTo), and then follows the answer.
///
/// It keys every page on its local id (pageids.h). It passes the scoped id to
/// each call of the ApplicationController and of its page tree, and turns each
/// id that they give back into the local id.
///
/// It owns the set of dirty pages, the batching of its change signal, and the
/// external-edit stack that says which page an edit marks. The topology that
/// it resolves against is the static page tables (pages/pagetopology.h) and
/// the live page tree of the ApplicationController.
///
/// It does not decide whether a page differs from its saved state. That is
/// the value truth of the settings session, which the caller passes to the
/// reconcile functions.
class PageRegistry : public QObject
{
    Q_OBJECT

public:
    explicit PageRegistry(QObject* parent = nullptr);

    /// The application whose page tree resolves addresses and filters the
    /// rail. The active page and the mode follow it from now on. Call once,
    /// after every page is registered. A null application and a second call
    /// are refused with a warning.
    void setApplication(PhosphorControl::ApplicationController* app);

    // Navigation
    /// The local id of the page that the host shows. Empty while the host
    /// shows no page of this module.
    QString activePage() const
    {
        return m_activePage;
    }
    /// True while the active page changes. The pages that the QML Loader
    /// builds then can fire settings NOTIFYs that are not edits.
    bool navigating() const
    {
        return m_navigating;
    }
    /// Ask for the page @p page. A parent category resolves to its first
    /// visible leaf, and an unknown id is refused. A page that the current
    /// mode hides is replaced by its counterpart or its nearest visible
    /// ancestor leaf, and refused when it has neither. With an application,
    /// the application moves to the page and the active page follows it.
    /// Without one, the active page changes at once. A reentrant call is
    /// refused.
    void setActivePage(const QString& page);
    /// Navigate to an address `pageId#anchor`. The page part goes through
    /// setActivePage. The optional anchor is stashed in the application as a
    /// reveal request for the resolved leaf page, so that the page host
    /// reveals it once the page is built. An address with no anchor behaves
    /// as setActivePage.
    void navigateTo(const QString& address);
    /// Resolve a page address to a navigable leaf id. Valid leaf names and
    /// unregistered ids pass through untouched. A registered virtual node
    /// resolves to its first leaf visible under the current mode, or to its
    /// first leaf in any mode when the whole subtree is hidden.
    QString resolveToLeaf(const QString& page) const;

    /// The simple or advanced mode of the host: the showAdvanced of its page
    /// tree. False (simple) with no application. advancedModeChanged
    /// announces a change.
    bool advancedMode() const;

    /// The id whose dirty state @p pageId REPRESENTS, which for a condensed
    /// `SimpleOnly` page is the group it stands in for, so a badge covers the
    /// subtree's hidden leaves and its Discard can reach them. A page shown in
    /// both modes returns itself.
    QString dirtyScopeFor(const QString& pageId) const;
    /// `dirtyScopeFor(activePage)`, announced by activeDirtyScopeChanged.
    QString activeDirtyScope() const;

    // Dirty pages
    /// True while a page is marked, or while an edit that no page could take
    /// is unsaved (see markEdited).
    bool hasDirtyPages() const
    {
        return !m_dirtyPages.isEmpty() || m_unattributedEdit;
    }
    /// The ids of the dirty pages. The order is unspecified.
    QStringList dirtyPages() const;
    /// The membership of @p page, which is the dirty state of a page with no
    /// value truth of its own.
    bool isMarked(const QString& page) const
    {
        return m_dirtyPages.contains(page);
    }
    QSet<QString> markedPages() const
    {
        return m_dirtyPages;
    }
    /// Marks the page that an edit belongs to: the top of the external-edit
    /// stack, else the active page. A virtual node is never marked.
    ///
    /// While the host shows no page of this module and no envelope is open,
    /// the edit has no target. It is still an unsaved edit, so it is not
    /// dropped: each valid page for which @p isDirty is true is marked, and
    /// the edit is also kept as an edit with no page. hasDirtyPages() then
    /// stays true until a clean transition, or until the reconcile finds no
    /// edit in the store (dropUnattributedEdit), so Apply still saves it.
    ///
    /// A page for which @p canHold is false cannot have the edit. The edit
    /// then has no target too.
    void markEdited(const std::function<bool(const QString&)>& isDirty = {},
                    const std::function<bool(const QString&)>& canHold = {});
    /// Clears every mark, the value-blind latch and an edit with no page:
    /// the clean transition of a Save, a Discard or a load.
    void clearDirty();
    /// Set @p page's membership to @p dirty, returning whether it actually
    /// flipped. The one place a SINGLE page's membership is written. Does not
    /// emit, because the caller owns the batching (announceDirtyPages).
    bool syncDirtyMembership(const QString& page, bool dirty);
    /// Rebuild the set from @p isDirty over every valid page, starting from
    /// an empty set, and drop the value-blind latch and an edit with no page.
    /// Announces a change.
    void recomputeDirtyPages(const std::function<bool(const QString&)>& isDirty);
    /// Emit dirtyPagesChanged, or record it as pending when a BatchScope is
    /// open.
    void announceDirtyPages();

    /// RAII batch window: defers dirtyPagesChanged for the enclosing scope so
    /// a delegated Reset/Discard that walks several backing pages emits one
    /// NOTIFY instead of one per page. Nestable: only the outermost scope
    /// fires, and only if something actually flipped.
    class BatchScope
    {
    public:
        explicit BatchScope(PageRegistry& registry)
            : m_registry(registry)
        {
            ++m_registry.m_emitDepth;
        }
        ~BatchScope()
        {
            if (--m_registry.m_emitDepth == 0 && m_registry.m_emitPending) {
                m_registry.m_emitPending = false;
                Q_EMIT m_registry.dirtyPagesChanged();
            }
        }
        Q_DISABLE_COPY_MOVE(BatchScope)

    private:
        PageRegistry& m_registry;
    };

    /// True while an unsaved edit exists that value-based reconciliation
    /// cannot see (per-screen overrides live outside every page manifest).
    /// The reconcile is suspended then, so it cannot clear a page whose edit
    /// is real but manifest-invisible. Cleared with the dirty set.
    bool valueBlindDirty() const
    {
        return m_valueBlindDirty;
    }
    /// Latch valueBlindDirty, when a page is marked or an edit with no page
    /// is unsaved.
    void setValueBlindDirty();
    /// Turn the latch off, when no such edit is left.
    void clearValueBlindDirty();
    /// Drop an edit with no page when the value-blind latch is off and
    /// @p storeHasEdits answers false: the store then holds no unsaved edit.
    /// @p storeHasEdits runs only when there is such an edit. The reconciles
    /// of the session run it.
    void dropUnattributedEdit(const std::function<bool()>& storeHasEdits);
    /// True while an edit with no page is unsaved.
    bool hasUnattributedEdit() const
    {
        return m_unattributedEdit;
    }
    /// Mark each valid page for which @p isDirty is true. No mark goes.
    void markDirtyPages(const std::function<bool(const QString&)>& isDirty);
    /// Keep an unsaved edit that no page can take, as markEdited() does while
    /// no page is active.
    void keepUnattributedEdit();

    // External edits
    /// Override the page that the next markEdited() marks, instead of the
    /// active page. Use for changes made from sidebar / global widgets that
    /// mutate settings owned by a different page than the one the user is
    /// viewing. Pair each call with endExternalEdit(), or use
    /// ExternalEditScope.
    void beginExternalEdit(const QString& page);
    void endExternalEdit();

Q_SIGNALS:
    void activePageChanged();
    void advancedModeChanged();
    /// What dirtyScopeFor() answers can have changed: the registry joined
    /// the host, or the mode flipped.
    void dirtyScopesChanged();
    void activeDirtyScopeChanged();
    void dirtyPagesChanged();

private:
    /// Follow the current page of the application.
    void followCurrentPage();
    /// Make @p target the active page and announce it, with the navigating
    /// and reentrancy flags up.
    void showPage(const QString& target);

    QPointer<PhosphorControl::ApplicationController> m_app;
    /// Set by the first setApplication. m_app alone cannot tell, because it
    /// is null again once the application is destroyed.
    bool m_appSet = false;
    QString m_activePage;
    QSet<QString> m_dirtyPages;
    int m_emitDepth = 0;
    bool m_emitPending = false;
    QStack<QString> m_externalEditStack;
    bool m_valueBlindDirty = false;
    /// An edit that markEdited could give to no page. It keeps
    /// hasDirtyPages() true until a clean transition.
    bool m_unattributedEdit = false;
    bool m_navigating = false;
    bool m_settingActivePage = false;
};

} // namespace PhosphorPlacementSettings
