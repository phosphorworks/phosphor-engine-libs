// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "searchproviders.h"
#include "pageids.h"
#include "services/layoutstore.h"
#include "rules/rulecontroller.h"
#include "pages/profilepagecontroller.h"
#include "stores/profilestore.h"
#include "rules/rulemodel.h"

#include "placementi18n.h"

#include <QModelIndex>
#include <QVariantMap>

using PhosphorControl::SearchEntry;

namespace PhosphorPlacementSettings {

QVector<SearchEntry> LayoutsSearchProvider::searchEntries() const
{
    QVector<SearchEntry> out;
    if (m_source == nullptr) {
        return out;
    }

    const QVariantList layouts = m_source->layouts();
    out.reserve(layouts.size());
    for (const QVariant& v : layouts) {
        const QVariantMap m = v.toMap();
        const QString name = m.value(QStringLiteral("displayName")).toString();
        if (name.isEmpty()) {
            continue;
        }

        SearchEntry e;
        e.kind = SearchEntry::Kind::Entity;
        // Route each entity to the library page that actually shows its card.
        // Under the old tabbed Layouts page every kind shared one pageId, so
        // an algorithm/template result opened the page on the snapping view
        // and its reveal anchor never registered; the per-mode pages make
        // every result land on a view where the card exists.
        if (m.value(QStringLiteral("isScrollingTemplate")).toBool()) {
            if (!m_includeScrollingTemplates) {
                continue;
            }
            e.pageId = scopedPageId(QStringLiteral("scrolling-templates"));
            e.icon = QStringLiteral("scrolling");
        } else if (m.value(QStringLiteral("isAutotile")).toBool()) {
            if (!m_includeTilingAlgorithms) {
                continue;
            }
            e.pageId = scopedPageId(QStringLiteral("tiling-library"));
            e.icon = QStringLiteral("tiling");
        } else {
            if (!m_includeSnappingLayouts) {
                continue;
            }
            e.pageId = scopedPageId(QStringLiteral("snapping-layouts"));
            e.icon = QStringLiteral("zones");
        }
        e.title = name;
        // Per-layout reveal anchor; LayoutGridDelegate registers "layout:<id>"
        // with the page (id matches the QML modelData.id), so selecting a
        // layouts search result scrolls to + pulses that exact card and expands
        // its group. Empty id → no anchor (page-level open only).
        const QString id = m.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) {
            e.anchor = QStringLiteral("layout:") + id;
        }
        // No subtitle: SearchController auto-derives the page breadcrumb, keeping
        // these consistent with section/setting results.
        out.push_back(e);
    }
    return out;
}

QVector<SearchEntry> RulesSearchProvider::searchEntries() const
{
    QVector<SearchEntry> out;
    if (m_source == nullptr) {
        return out;
    }
    RuleController* page = m_source;
    RuleModel* model = page->model();
    if (model == nullptr) {
        return out;
    }

    const int rows = model->rowCount();
    out.reserve(rows);
    for (int i = 0; i < rows; ++i) {
        const QModelIndex idx = model->index(i);
        // titleFor never returns empty: an unnamed (auto-stamped context) rule
        // falls back to its lookup-resolved match summary, the same title the
        // Rules page and the profile diff show. Searching must not skip those.
        const QString name = model->data(idx, RuleModel::NameRole).toString();
        const QString title = model->titleFor(model->rules().at(i));

        SearchEntry e;
        e.kind = SearchEntry::Kind::Entity;
        e.pageId = scopedPageId(QStringLiteral("rules"));
        // Per-rule reveal anchor; the rule rows register "rule:<id>" with the
        // page (id is the QUuid-with-braces from IdRole, matching the QML side).
        const QString id = model->data(idx, RuleModel::IdRole).toString();
        if (!id.isEmpty()) {
            e.anchor = QStringLiteral("rule:") + id;
        }
        e.title = title;
        // The match summary is the meaningful per-rule context; for an unnamed
        // rule it already IS the title, so leave the subtitle empty (the
        // SearchController then auto-derives the page breadcrumb).
        e.subtitle = name.isEmpty() ? QString() : model->data(idx, RuleModel::MatchSummaryRole).toString();
        e.icon = QStringLiteral("filter");
        out.push_back(e);
    }
    return out;
}

QVector<SearchEntry> ProfilesSearchProvider::searchEntries() const
{
    QVector<SearchEntry> out;
    if (m_source == nullptr) {
        return out;
    }
    const ProfilePageController* page = m_source;
    if (page->bridge() == nullptr) {
        return out;
    }

    const QVariantList profiles = page->bridge()->availableProfiles();
    out.reserve(profiles.size());
    for (const QVariant& v : profiles) {
        const QVariantMap m = v.toMap();
        const QString name = m.value(QStringLiteral("name")).toString();
        if (name.isEmpty()) {
            continue;
        }

        SearchEntry e;
        e.kind = SearchEntry::Kind::Entity;
        e.pageId = scopedPageId(QStringLiteral("profiles"));
        // Per-profile reveal anchor; ProfilesPage registers "profile:<id>" with
        // the page (id is the braced QUuid availableProfiles() reports), so a
        // result scrolls to and pulses that exact row.
        const QString id = m.value(QStringLiteral("id")).toString();
        if (!id.isEmpty()) {
            e.anchor = QStringLiteral("profile:") + id;
        }
        e.title = name;
        // What the profile inherits from is the per-profile context worth
        // showing, the way a rule shows its match summary. A description, when
        // the user wrote one, says more than the parent name, so it wins.
        const QString description = m.value(QStringLiteral("description")).toString();
        if (!description.isEmpty()) {
            e.subtitle = description;
        } else if (!m.value(QStringLiteral("isRoot")).toBool()) {
            e.subtitle = PlacementI18n::tr("Inherits from “%1”").arg(m.value(QStringLiteral("parentName")).toString());
        } else {
            e.subtitle = PlacementI18n::tr("Based on defaults");
        }
        e.icon = QStringLiteral("user");
        out.push_back(e);
    }
    return out;
}

} // namespace PhosphorPlacementSettings
