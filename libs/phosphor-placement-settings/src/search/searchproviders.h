// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorControl/ISearchProvider.h>
#include <PhosphorControl/SearchEntry.h>

#include <QObject>
#include <QVector>

namespace PhosphorPlacementSettings {

// Each provider gives the scoped id of its page (pageids.h) in
// SearchEntry::pageId, because the host keeps only the entries on the pages
// of the module. Each one is a QObject, so a host that outlives it no longer
// asks it once it is deleted (ModuleContext::registerSearchProvider).

class LayoutStore;
class ProfilePageController;
class RuleController;

/**
 * @brief ISearchProvider feeding user layouts into the global search index.
 *
 * Snapshots `LayoutStore::layouts()` on demand; results navigate to the
 * Layouts page. Re-snapshot is driven by the store's `layoutsChanged`
 * signal, through the SearchProviderNotifier that the module registers with
 * the provider (module/placementcomposition_register.cpp).
 */
class LayoutsSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit LayoutsSearchProvider(const LayoutStore* source, QObject* parent = nullptr,
                                   bool includeSnappingLayouts = true, bool includeTilingAlgorithms = true,
                                   bool includeScrollingTemplates = true)
        : QObject(parent)
        , m_source(source)
        , m_includeSnappingLayouts(includeSnappingLayouts)
        , m_includeTilingAlgorithms(includeTilingAlgorithms)
        , m_includeScrollingTemplates(includeScrollingTemplates)
    {
    }

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    const LayoutStore* m_source = nullptr;
    bool m_includeSnappingLayouts = true;
    bool m_includeTilingAlgorithms = true;
    bool m_includeScrollingTemplates = true;
};

/**
 * @brief ISearchProvider feeding rules into the global search index.
 *
 * Snapshots the RuleModel (name + match summary); results navigate to the
 * Rules page. Re-snapshot is driven by the model's `countChanged` (add /
 * remove) and `dataChanged` (in-place edits like a rename or summary change).
 */
class RulesSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit RulesSearchProvider(RuleController* source, QObject* parent = nullptr)
        : QObject(parent)
        , m_source(source)
    {
    }

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    RuleController* m_source = nullptr;
};

/**
 * @brief ISearchProvider feeding saved profiles into the global search index.
 *
 * Snapshots `ProfileStore::availableProfiles()` (name + what it inherits from);
 * results navigate to the Profiles page and reveal the individual row, which
 * registers a "profile:<id>" anchor. Re-snapshot is driven by the store's
 * `profilesChanged` signal, through the SearchProviderNotifier that the
 * module registers with the provider, so a rename, import, or delete is
 * reflected without a restart.
 */
class ProfilesSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit ProfilesSearchProvider(const ProfilePageController* source, QObject* parent = nullptr)
        : QObject(parent)
        , m_source(source)
    {
    }

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    const ProfilePageController* m_source = nullptr;
};

/**
 * @brief ISearchProvider feeding mode-dependent search entries for legacy
 *        snapping and scrolling cards.
 *
 * When `placement-snapping` or `placement-scrolling` is installed, those
 * standalone modules own the corresponding sections and rows, so legacy
 * `placement` pages hide their duplicate copies and this provider omits their
 * search entries (and emits `"Focus"` instead of `"Focus and view"` for
 * `scrolling-window#scrollingFocus`). When a standalone mode module is absent,
 * this provider emits the fallback entries so every visible row stays
 * searchable.
 */
class FallbackModeSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit FallbackModeSearchProvider(bool includeSnappingFallback, bool includeScrollingFallback,
                                        QObject* parent = nullptr)
        : QObject(parent)
        , m_includeSnappingFallback(includeSnappingFallback)
        , m_includeScrollingFallback(includeScrollingFallback)
    {
    }

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    bool m_includeSnappingFallback = true;
    bool m_includeScrollingFallback = true;
};

/**
 * @brief ISearchProvider feeding conditional workspace-shortcut section entries
 *        on the consolidated Shortcuts page.
 *
 * Emits `workspaceVerbShortcuts` and `workspaceQuickShortcuts` only when the
 * host supports dynamic workspaces, matching the conditional Loader in
 * `ShortcutsPage.qml`.
 */
class WorkspaceShortcutsSearchProvider : public QObject, public PhosphorControl::ISearchProvider
{
    Q_OBJECT

public:
    explicit WorkspaceShortcutsSearchProvider(bool includeWorkspaceShortcuts, QObject* parent = nullptr)
        : QObject(parent)
        , m_includeWorkspaceShortcuts(includeWorkspaceShortcuts)
    {
    }

    QVector<PhosphorControl::SearchEntry> searchEntries() const override;

private:
    bool m_includeWorkspaceShortcuts = false;
};

} // namespace PhosphorPlacementSettings
