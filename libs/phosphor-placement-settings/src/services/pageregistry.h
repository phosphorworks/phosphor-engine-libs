// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QObject>
#include <QSet>
#include <QStack>
#include <QString>
#include <QStringList>

#include <functional>

namespace PhosphorControl {
class ApplicationController;
}

namespace PhosphorPlacementSettings {

/// Which page the window shows and which pages have unsaved changes.
///
/// It owns the active page and the simple or advanced mode, and keeps the
/// active page in step with the current page of the ApplicationController.
/// It owns the set of dirty pages, the batching of its change signal, and the
/// external-edit stack that says which page an edit marks. The topology that
/// it resolves against is the static page tables (pages/pagetopology.h) and
/// the live page tree of the ApplicationController.
///
/// It does not decide whether a page differs from its saved state: that is
/// the value truth of the settings session, which the caller passes to the
/// reconcile functions.
class PageRegistry : public QObject
{
    Q_OBJECT

public:
    explicit PageRegistry(QObject* parent = nullptr);

    /// The application whose page tree resolves addresses and filters the
    /// rail. Seeds its mode and keeps its current page in step with the
    /// active page, both ways. Call once, after every page is registered.
    void setApplication(PhosphorControl::ApplicationController* app);

    // ── Navigation ─────────────────────────────────────────────────────────
    QString activePage() const
    {
        return m_activePage;
    }
    /// True while setActivePage announces a new page. The pages that the QML
    /// Loader builds then can fire settings NOTIFYs that are not edits.
    bool navigating() const
    {
        return m_navigating;
    }
    /// Switch the active page. A parent category resolves to its first visible
    /// leaf, an unknown id is refused, and a page that the current mode hides
    /// is replaced by its counterpart, its nearest visible ancestor leaf or
    /// Overview. A reentrant call is refused.
    void setActivePage(const QString& page);
    /// Navigate to an addressable target `pageId#anchor`. The page part goes
    /// through setActivePage. The optional anchor is stashed as a deep-link
    /// reveal request keyed to the RESOLVED leaf page, so PageHost reveals it
    /// once the page is built. A fragment-free address behaves byte-for-byte
    /// like setActivePage.
    void navigateTo(const QString& address);
    /// Resolve a page address to a navigable leaf id. Valid leaf names and
    /// unregistered ids pass through untouched. A registered virtual node
    /// resolves to its first leaf visible under the CURRENT mode, falling back
    /// to its first leaf regardless of mode when the whole subtree is hidden.
    QString resolveToLeaf(const QString& page) const;

    /// Simple/advanced UI mode. Runtime state only: Main.qml persists it and
    /// pushes the restored value in through the `view` slice at startup.
    /// THE single source of the default: false (simple), so a brand-new user
    /// lands in the pared-down rail.
    bool advancedMode() const
    {
        return m_advancedMode;
    }
    /// Mirrors the value into the page tree (which filters the sidebar) and
    /// redirects away from a page the new mode cannot show.
    void setAdvancedMode(bool advanced);

    /// The id whose dirty state @p pageId REPRESENTS, which for a condensed
    /// `SimpleOnly` page is the group it stands in for, so a badge covers the
    /// subtree's hidden leaves and its Discard can reach them. A page shown in
    /// both modes returns itself.
    QString dirtyScopeFor(const QString& pageId) const;
    /// `dirtyScopeFor(activePage)`, announced by activeDirtyScopeChanged.
    QString activeDirtyScope() const;

    // ── Dirty pages ────────────────────────────────────────────────────────
    bool hasDirtyPages() const
    {
        return !m_dirtyPages.isEmpty();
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
    void markEdited();
    /// Clears every mark and the value-blind latch: the clean transition of a
    /// Save, a Discard or a load.
    void clearDirty();
    /// Set @p page's membership to @p dirty, returning whether it actually
    /// flipped. The one place a SINGLE page's membership is written. Does not
    /// emit — the caller owns the batching (announceDirtyPages).
    bool syncDirtyMembership(const QString& page, bool dirty);
    /// Rebuild the set from @p isDirty over every valid page, starting from
    /// an empty set, and drop the value-blind latch. Announces a change.
    void recomputeDirtyPages(const std::function<bool(const QString&)>& isDirty);
    /// Emit dirtyPagesChanged, or record it as pending when a BatchScope is
    /// open.
    void announceDirtyPages();

    /// RAII batch window: defers dirtyPagesChanged for the enclosing scope so
    /// a delegated Reset/Discard that walks several backing pages emits one
    /// NOTIFY instead of one per page. Nestable — only the outermost scope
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
    /// Latch valueBlindDirty, when a page is marked.
    void setValueBlindDirty();

    // ── External edits ─────────────────────────────────────────────────────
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
    void activeDirtyScopeChanged();
    void dirtyPagesChanged();

private:
    PhosphorControl::ApplicationController* m_app = nullptr;
    bool m_advancedMode = false;
    QString m_activePage = QStringLiteral("overview");
    QSet<QString> m_dirtyPages;
    int m_emitDepth = 0;
    bool m_emitPending = false;
    QStack<QString> m_externalEditStack;
    bool m_valueBlindDirty = false;
    bool m_navigating = false;
    bool m_settingActivePage = false;
};

} // namespace PhosphorPlacementSettings
