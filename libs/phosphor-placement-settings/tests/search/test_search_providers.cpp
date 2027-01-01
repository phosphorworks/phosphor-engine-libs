// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_search_providers.cpp
 * @brief The search providers of the module put each entry on the scoped id
 *        of its page.
 *
 * The host keeps only the entries on the pages of the module, which it knows
 * by their scoped ids ("placement:rules"). These cases give each provider one
 * item and check the page and the anchor of its entry.
 */

#include <QTest>

#include <type_traits>

#include "helpers/IsolatedConfigGuard.h"
#include "pageids.h"
#include "pages/profilepagecontroller.h"
#include "placementsettingsnamespace.h"
#include "rules/rulecontroller.h"
#include "search/searchproviders.h"
#include "services/layoutstore.h"
#include "stores/profilestore.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// The in-process registry, its source bundle and the template store, as the
/// composition of the module builds them.
struct Registries
{
    PhosphorTiles::AlgorithmRegistry algorithms{nullptr};
    PhosphorZones::ScrollingTemplateStore templates{ConfigDefaults::scrollingTemplatesSubdir()};
    PhosphorRules::RuleStore rules{ConfigDefaults::rulesFilePath()};
    PhosphorZones::LayoutRegistry layouts{&rules, ConfigDefaults::layoutsSubdir()};
    PhosphorLayout::LayoutSourceBundle sources;

    Registries()
    {
        templates.loadTemplates();
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &layouts, &algorithms, &templates);
        layouts.setScrollingTemplateStore(&templates);
    }
};

} // namespace

class TestSearchProviders : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Each provider is a QObject, so a host that outlives it stops asking it
    /// once it is deleted, and asks no freed object.
    void providers_areQObjects()
    {
        static_assert(std::is_base_of_v<QObject, LayoutsSearchProvider>);
        static_assert(std::is_base_of_v<QObject, RulesSearchProvider>);
        static_assert(std::is_base_of_v<QObject, ProfilesSearchProvider>);
        static_assert(std::is_base_of_v<QObject, FallbackModeSearchProvider>);
        static_assert(std::is_base_of_v<QObject, WorkspaceShortcutsSearchProvider>);
        // The host finds the QObject through the interface (ModuleContext).
        RuleController rules{scopedPageId(QStringLiteral("rules"))};
        const RulesSearchProvider provider(&rules);
        const PhosphorControl::ISearchProvider& asProvider = provider;
        QVERIFY(dynamic_cast<const QObject*>(&asProvider) != nullptr);
    }

    void scopedPageId_roundTrips()
    {
        QCOMPARE(scopedPageId(QStringLiteral("general")), QStringLiteral("placement:general"));
        QCOMPARE(localPageId(QStringLiteral("placement:general")), QStringLiteral("general"));
        QCOMPARE(localPageId(scopedPageId(QStringLiteral("snapping-layouts"))), QStringLiteral("snapping-layouts"));
        QCOMPARE(scopedPageId(QString()), QString());
        // An id of another module, or with no scope, is not a page of this
        // module.
        QCOMPARE(localPageId(QStringLiteral("other:general")), QString());
        QCOMPARE(localPageId(QStringLiteral("placementx:general")), QString());
        QCOMPARE(localPageId(QStringLiteral("general")), QString());
        QCOMPARE(localPageId(QStringLiteral("placement:")), QString());
    }

    /// A rule is on the Rules page, at the anchor of its row.
    void rules_areOnTheScopedRulesPage()
    {
        RuleController controller{scopedPageId(QStringLiteral("rules"))};
        QCOMPARE(controller.id(), QStringLiteral("placement:rules"));
        QVariantMap rule = controller.newEmptyRule(QStringLiteral("application"));
        rule[QStringLiteral("name")] = QStringLiteral("Editor");
        rule[QStringLiteral("actions")] = QVariantList{QVariantMap{{QStringLiteral("type"), QStringLiteral("float")}}};
        const QString id = controller.addRuleFromJson(rule);
        QVERIFY(!id.isEmpty());

        const RulesSearchProvider provider(&controller);
        const auto entries = provider.searchEntries();
        QCOMPARE(entries.size(), 1);
        QCOMPARE(entries.at(0).pageId, QStringLiteral("placement:rules"));
        QCOMPARE(entries.at(0).icon, QStringLiteral("filter"));
        QCOMPARE(entries.at(0).anchor, QStringLiteral("rule:") + id);
    }

    /// A profile is on the Profiles page, at the anchor of its row.
    void profiles_areOnTheScopedProfilesPage()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        RuleController rules{scopedPageId(QStringLiteral("rules"))};
        ProfilePageController profiles(settings, rules);
        QVERIFY(profiles.bridge());
        const QString id = profiles.bridge()->createProfile(QStringLiteral("Work"), QString(), QString());
        QVERIFY(!id.isEmpty());

        const ProfilesSearchProvider provider(&profiles);
        const auto entries = provider.searchEntries();
        QVERIFY(!entries.isEmpty());
        bool found = false;
        for (const auto& entry : entries) {
            QCOMPARE(entry.pageId, QStringLiteral("placement:profiles"));
            QCOMPARE(entry.icon, QStringLiteral("user"));
            found = found || entry.anchor == QStringLiteral("profile:") + id;
        }
        QVERIFY(found);
    }

    /// A snapping layout is on the scoped page of the snapping layouts.
    void layouts_areOnTheScopedLibraryPage()
    {
        IsolatedConfigGuard guard;
        Registries r;
        auto* layout = new PhosphorZones::Layout(QStringLiteral("Pinned"));
        // A layout with no zone is not saved.
        auto* zone = new PhosphorZones::Zone(layout);
        zone->setZoneNumber(1);
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        r.layouts.addLayout(layout);
        r.layouts.saveLayout(layout);
        const QString id = layout->id().toString();

        LayoutStore store(r.layouts, r.sources, r.templates);
        store.loadLocal();

        const LayoutsSearchProvider provider(&store);
        const auto entries = provider.searchEntries();
        bool found = false;
        for (const auto& entry : entries) {
            QVERIFY2(entry.pageId.startsWith(QStringLiteral("placement:")), qPrintable(entry.pageId));
            if (entry.anchor == QStringLiteral("layout:") + id) {
                QCOMPARE(entry.pageId, QStringLiteral("placement:snapping-layouts"));
                QCOMPARE(entry.icon, QStringLiteral("zones"));
                found = true;
            }
        }
        QVERIFY(found);
    }

    /// FallbackModeSearchProvider emits legacy snapping and scrolling search
    /// entries independently based on which standalone mode modules are absent,
    /// and adjusts scrolling-window#scrollingFocus between "Focus and view" and
    /// "Focus".
    void fallbackModeSearch_emitsEntriesIndependentlyPerMode()
    {
        const FallbackModeSearchProvider both(true, true);
        const FallbackModeSearchProvider scrollingOnly(false, true);
        const FallbackModeSearchProvider snappingOnly(true, false);
        const FallbackModeSearchProvider neither(false, false);

        const auto bothEntries = both.searchEntries();
        const auto scrollingEntries = scrollingOnly.searchEntries();
        const auto snappingEntries = snappingOnly.searchEntries();
        const auto noneEntries = neither.searchEntries();

        QCOMPARE(snappingEntries.size(), 11);
        QCOMPARE(scrollingEntries.size(), 20);
        QCOMPARE(bothEntries.size(), 30);
        QCOMPARE(noneEntries.size(), 1);

        QCOMPARE(noneEntries.at(0).kind, PhosphorControl::SearchEntry::Kind::Section);
        QCOMPARE(noneEntries.at(0).pageId, QStringLiteral("placement:scrolling-window"));
        QCOMPARE(noneEntries.at(0).anchor, QStringLiteral("scrollingFocus"));
        QCOMPARE(noneEntries.at(0).title, QStringLiteral("Focus"));
        QVERIFY(noneEntries.at(0).keywords.isEmpty());

        int snappingModeEntries = 0;
        int snappingFocusSections = 0;
        for (const auto& entry : snappingEntries) {
            QVERIFY(!entry.anchor.isEmpty());
            QVERIFY(!entry.title.isEmpty());
            if (entry.anchor == QLatin1String("scrollingFocus")) {
                QCOMPARE(entry.kind, PhosphorControl::SearchEntry::Kind::Section);
                QCOMPARE(entry.pageId, QStringLiteral("placement:scrolling-window"));
                QCOMPARE(entry.title, QStringLiteral("Focus"));
                QVERIFY(entry.keywords.isEmpty());
                ++snappingFocusSections;
            } else {
                QVERIFY2(entry.pageId == QLatin1String("placement:snapping-overlay-behavior")
                             || entry.pageId == QLatin1String("placement:snapping-window-behavior"),
                         qPrintable(entry.pageId));
                ++snappingModeEntries;
            }
        }
        QCOMPARE(snappingModeEntries, 10);
        QCOMPARE(snappingFocusSections, 1);

        int scrollingFocusSections = 0;
        for (const auto& entry : scrollingEntries) {
            QCOMPARE(entry.pageId, QStringLiteral("placement:scrolling-window"));
            QVERIFY(!entry.anchor.isEmpty());
            QVERIFY(!entry.title.isEmpty());
            if (entry.anchor == QLatin1String("scrollingFocus")) {
                QCOMPARE(entry.kind, PhosphorControl::SearchEntry::Kind::Section);
                QCOMPARE(entry.title, QStringLiteral("Focus and view"));
                QVERIFY(entry.keywords.isEmpty());
                ++scrollingFocusSections;
            }
        }
        QCOMPARE(scrollingFocusSections, 1);
    }

    /// WorkspaceShortcutsSearchProvider emits the two workspace-shortcut
    /// sections on `placement:shortcuts` only when dynamic workspaces are
    /// enabled.
    void workspaceShortcutsSearch_emitsEntriesOnlyWhenEnabled()
    {
        const WorkspaceShortcutsSearchProvider disabled(false);
        QVERIFY(disabled.searchEntries().isEmpty());

        const WorkspaceShortcutsSearchProvider enabled(true);
        const auto entries = enabled.searchEntries();
        QCOMPARE(entries.size(), 2);

        QCOMPARE(entries.at(0).kind, PhosphorControl::SearchEntry::Kind::Section);
        QCOMPARE(entries.at(0).pageId, QStringLiteral("placement:shortcuts"));
        QCOMPARE(entries.at(0).anchor, QStringLiteral("workspaceVerbShortcuts"));
        QCOMPARE(entries.at(0).title, QStringLiteral("Workspace shortcuts"));

        QCOMPARE(entries.at(1).kind, PhosphorControl::SearchEntry::Kind::Section);
        QCOMPARE(entries.at(1).pageId, QStringLiteral("placement:shortcuts"));
        QCOMPARE(entries.at(1).anchor, QStringLiteral("workspaceQuickShortcuts"));
        QCOMPARE(entries.at(1).title, QStringLiteral("Workspace quick shortcuts"));
    }
};

QTEST_MAIN(TestSearchProviders)
#include "test_search_providers.moc"
