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
#include <QStringList>
#include <QVariantMap>

#include <utility>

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

QVector<SearchEntry> FallbackModeSearchProvider::searchEntries() const
{
    QVector<SearchEntry> out;
    out.reserve(1 + (m_includeSnappingFallback ? 10 : 0) + (m_includeScrollingFallback ? 19 : 0));
    const auto addSection = [&out](const QString& localPage, const QString& anchor, const QString& title) {
        SearchEntry e;
        e.kind = SearchEntry::Kind::Section;
        e.pageId = scopedPageId(localPage);
        e.anchor = anchor;
        e.title = title;
        out.push_back(std::move(e));
    };
    const auto addSetting = [&out](const QString& localPage, const QString& anchor, const QString& title,
                                   const QStringList& keywords) {
        SearchEntry e;
        e.kind = SearchEntry::Kind::Setting;
        e.pageId = scopedPageId(localPage);
        e.anchor = anchor;
        e.title = title;
        e.keywords = keywords;
        out.push_back(std::move(e));
    };

    if (m_includeSnappingFallback) {
        const QString overlay = QStringLiteral("snapping-overlay-behavior");
        const QString window = QStringLiteral("snapping-window-behavior");
        addSection(overlay, QStringLiteral("zoneSpan"), PlacementI18n::tr("Zone span"));
        addSection(overlay, QStringLiteral("display"), PlacementI18n::tr("Display"));
        addSetting(overlay, QStringLiteral("spanModifier"), PlacementI18n::tr("Span modifier"),
                   {PlacementI18n::tr("zone span"), PlacementI18n::tr("paint")});
        addSetting(overlay, QStringLiteral("zoneSpanToggleMode"), PlacementI18n::tr("Zone span toggle mode"),
                   {PlacementI18n::tr("span"), PlacementI18n::tr("tap")});
        addSetting(overlay, QStringLiteral("edgeThreshold"), PlacementI18n::tr("Edge threshold"),
                   {PlacementI18n::tr("distance"), PlacementI18n::tr("multi-zone")});
        addSetting(overlay, QStringLiteral("showZonesOnAllMonitors"), PlacementI18n::tr("Show zones on all monitors"),
                   {PlacementI18n::tr("display"), PlacementI18n::tr("screens")});
        addSetting(overlay, QStringLiteral("filterByAspectRatio"), PlacementI18n::tr("Filter by aspect ratio"),
                   {PlacementI18n::tr("layouts"), PlacementI18n::tr("monitor")});

        addSection(window, QStringLiteral("snapAssist"), PlacementI18n::tr("Snap Assist"));
        addSetting(window, QStringLiteral("alwaysShowAfterSnapping"), PlacementI18n::tr("Always show after snapping"),
                   {PlacementI18n::tr("snap assist"), PlacementI18n::tr("picker")});
        addSetting(window, QStringLiteral("holdToEnable"), PlacementI18n::tr("Hold to enable"),
                   {PlacementI18n::tr("modifier"), PlacementI18n::tr("snap assist")});
    }

    const QString scrollingWindow = QStringLiteral("scrolling-window");
    addSection(scrollingWindow, QStringLiteral("scrollingFocus"),
               m_includeScrollingFallback ? PlacementI18n::tr("Focus and view") : PlacementI18n::tr("Focus"));

    if (m_includeScrollingFallback) {
        addSetting(scrollingWindow, QStringLiteral("scrollingDropSideLinks"),
                   PlacementI18n::tr("Link columns on side drop"),
                   {PlacementI18n::tr("linked"), PlacementI18n::tr("columns"), PlacementI18n::tr("group"),
                    PlacementI18n::tr("drop"), PlacementI18n::tr("side"), PlacementI18n::tr("band")});
        addSection(scrollingWindow, QStringLiteral("scrollingDragScroll"), PlacementI18n::tr("Edge auto-scroll"));
        addSetting(scrollingWindow, QStringLiteral("scrollingDragScrollTriggerWidth"),
                   PlacementI18n::tr("Trigger width"),
                   {PlacementI18n::tr("edge"), PlacementI18n::tr("scroll"), PlacementI18n::tr("auto scroll"),
                    PlacementI18n::tr("drag scroll"), PlacementI18n::tr("edge scroll"), PlacementI18n::tr("drag"),
                    PlacementI18n::tr("strip"), PlacementI18n::tr("pixels"), PlacementI18n::tr("niri")});
        addSetting(scrollingWindow, QStringLiteral("scrollingDragScrollDelayMs"), PlacementI18n::tr("Start delay"),
                   {PlacementI18n::tr("edge"), PlacementI18n::tr("scroll"), PlacementI18n::tr("auto scroll"),
                    PlacementI18n::tr("drag scroll"), PlacementI18n::tr("edge scroll"), PlacementI18n::tr("delay"),
                    PlacementI18n::tr("drag"), PlacementI18n::tr("milliseconds"), PlacementI18n::tr("niri")});
        addSetting(scrollingWindow, QStringLiteral("scrollingDragScrollMaxSpeed"), PlacementI18n::tr("Maximum speed"),
                   {PlacementI18n::tr("edge"), PlacementI18n::tr("scroll"), PlacementI18n::tr("auto scroll"),
                    PlacementI18n::tr("drag scroll"), PlacementI18n::tr("edge scroll"), PlacementI18n::tr("speed"),
                    PlacementI18n::tr("drag"), PlacementI18n::tr("fast"), PlacementI18n::tr("niri")});
        addSetting(scrollingWindow, QStringLiteral("scrollingGroupSameAppAsTabs"),
                   PlacementI18n::tr("Group windows of the same application as tabs"),
                   {PlacementI18n::tr("tabs"), PlacementI18n::tr("tabbed"), PlacementI18n::tr("group"),
                    PlacementI18n::tr("application"), PlacementI18n::tr("same app"), PlacementI18n::tr("open")});
        addSetting(scrollingWindow, QStringLiteral("scrollingCenterShortColumns"),
                   PlacementI18n::tr("Center short columns"),
                   {PlacementI18n::tr("center"), PlacementI18n::tr("short"), PlacementI18n::tr("column")});
        addSetting(scrollingWindow, QStringLiteral("scrollingColumnWidthStep"),
                   PlacementI18n::tr("Width adjustment step"),
                   {PlacementI18n::tr("step"), PlacementI18n::tr("width"), PlacementI18n::tr("shortcut")});
        addSetting(scrollingWindow, QStringLiteral("scrollingWindowHeightStep"),
                   PlacementI18n::tr("Height adjustment step"),
                   {PlacementI18n::tr("step"), PlacementI18n::tr("height"), PlacementI18n::tr("shortcut")});
        addSetting(scrollingWindow, QStringLiteral("scrollingViewScrollStep"), PlacementI18n::tr("View scroll step"),
                   {PlacementI18n::tr("step"), PlacementI18n::tr("scroll"), PlacementI18n::tr("view"),
                    PlacementI18n::tr("wheel")});
        addSection(scrollingWindow, QStringLiteral("stripDirection"), PlacementI18n::tr("Strip direction"));
        addSetting(scrollingWindow, QStringLiteral("stripAxis"), PlacementI18n::tr("Direction"),
                   {PlacementI18n::tr("strip"), PlacementI18n::tr("axis"), PlacementI18n::tr("vertical"),
                    PlacementI18n::tr("horizontal"), PlacementI18n::tr("portrait")});
        addSetting(scrollingWindow, QStringLiteral("centerFocusedColumn"),
                   PlacementI18n::tr("Center the focused column"),
                   {PlacementI18n::tr("center"), PlacementI18n::tr("focus"), PlacementI18n::tr("column"),
                    PlacementI18n::tr("scroll")});
        addSetting(scrollingWindow, QStringLiteral("alwaysCenterSingleColumn"),
                   PlacementI18n::tr("Center a lone column"),
                   {PlacementI18n::tr("center"), PlacementI18n::tr("single"), PlacementI18n::tr("column")});
        addSetting(scrollingWindow, QStringLiteral("cropStraddlers"),
                   PlacementI18n::tr("Crop columns at the screen edge"),
                   {PlacementI18n::tr("crop"), PlacementI18n::tr("clip"), PlacementI18n::tr("edge"),
                    PlacementI18n::tr("cut off")});
        addSetting(scrollingWindow, QStringLiteral("wheelFocusEnabled"),
                   PlacementI18n::tr("Scroll the strip with the mouse wheel"),
                   {PlacementI18n::tr("wheel"), PlacementI18n::tr("mouse"), PlacementI18n::tr("scroll")});
        addSetting(scrollingWindow, QStringLiteral("wheelFocusTriggers"),
                   PlacementI18n::tr("Scroll key for column focus"),
                   {PlacementI18n::tr("scroll key"), PlacementI18n::tr("wheel"), PlacementI18n::tr("trigger"),
                    PlacementI18n::tr("modifier"), PlacementI18n::tr("focus")});
        addSetting(scrollingWindow, QStringLiteral("wheelViewTriggers"), PlacementI18n::tr("Scroll key for the view"),
                   {PlacementI18n::tr("scroll key"), PlacementI18n::tr("wheel"), PlacementI18n::tr("trigger"),
                    PlacementI18n::tr("modifier"), PlacementI18n::tr("view"), PlacementI18n::tr("pan")});
        addSetting(scrollingWindow, QStringLiteral("wheelFocusInverted"), PlacementI18n::tr("Invert wheel direction"),
                   {PlacementI18n::tr("invert"), PlacementI18n::tr("wheel"), PlacementI18n::tr("direction")});
    }

    return out;
}

QVector<SearchEntry> WorkspaceShortcutsSearchProvider::searchEntries() const
{
    QVector<SearchEntry> out;
    if (!m_includeWorkspaceShortcuts) {
        return out;
    }

    out.reserve(2);
    const QString shortcuts = scopedPageId(QStringLiteral("shortcuts"));

    SearchEntry verbs;
    verbs.kind = SearchEntry::Kind::Section;
    verbs.pageId = shortcuts;
    verbs.anchor = QStringLiteral("workspaceVerbShortcuts");
    verbs.title = PlacementI18n::tr("Workspace shortcuts");
    out.push_back(std::move(verbs));

    SearchEntry quick;
    quick.kind = SearchEntry::Kind::Section;
    quick.pageId = shortcuts;
    quick.anchor = QStringLiteral("workspaceQuickShortcuts");
    quick.title = PlacementI18n::tr("Workspace quick shortcuts");
    out.push_back(std::move(quick));

    return out;
}

} // namespace PhosphorPlacementSettings
