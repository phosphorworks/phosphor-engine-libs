// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_config_page_session.cpp
 * @brief A ConfigPage reports the dirty mark of its page in the session, and
 *        resets the page through the session.
 *
 * The page has the scoped id of the host and asks the session about its
 * dirty scope: its local id, or the group of a condensed simple page. These
 * cases give it a fake session and a real PageRegistry, and check what the
 * application reads: the `dirty` property and dirtyChanged, dirtyPageIds(),
 * the Reset of the current page and its refusal, and a session or a registry
 * that is destroyed before the page.
 */

#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>
#include <QUrl>

#include "appstate/isettingssession.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pageadapter.h"
#include "pageids.h"
#include "pages/configpage.h"
#include "pages/pagedata.h"
#include "pages/settingsvaluesource.h"
#include "placementsettingsnamespace.h"
#include "services/pageregistry.h"

#include <PhosphorConfig/Schema.h>
#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorEngineRuntime/Settings.h>

#include <functional>
#include <memory>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// A fake session: the dirty pages are plain data, or the answer of
/// @c truth when it is set, and each Reset and each refusal is logged.
struct FakeSession : QObject, ISettingsSession
{
    QStringList dirty;
    std::function<bool(const QString&)> truth;
    QStringList resettable{QStringLiteral("general")};
    QStringList discardable{QStringLiteral("general")};
    QStringList resets;
    QStringList discards;
    QStringList refusals;

    bool isPageDirty(const QString& page) const override
    {
        return truth ? truth(page) : dirty.contains(page);
    }
    bool pageSupportsReset(const QString& page) const override
    {
        return resettable.contains(page);
    }
    bool pageSupportsDiscard(const QString& page) const override
    {
        return discardable.contains(page);
    }
    void resetPage(const QString& page) override
    {
        resets << page;
    }
    void discardPage(const QString& page) override
    {
        discards << page;
    }
    void refuseReset(const QString& page) override
    {
        refusals << page;
    }
    void defaults() override
    {
    }
    QString configFilePath() const override
    {
        return QString();
    }
    bool configWaitsForConversion() const override
    {
        return false;
    }
    bool configUnreadable() const override
    {
        return false;
    }
    const QObject* lifetimeObject() const override
    {
        return this;
    }
};

/// The first entry of the General page whose key is a bool, so that a case
/// can flip it.
PhosphorControl::ConfigEntry boolEntry(const Settings& settings)
{
    for (const PhosphorControl::ConfigEntry& e : generalPageEntries()) {
        const PhosphorConfig::KeyDef* def = settings.schema().findKey(e.group, e.key);
        if (def != nullptr && def->expectedType == QMetaType::Bool) {
            return e;
        }
    }
    return {};
}

/// A page of the tree of the host, by its local id, with @p controller.
PhosphorControl::PageRegistry::Entry treeEntry(PhosphorControl::PageController* controller, const QString& id,
                                               const QString& parent, bool leaf,
                                               PhosphorControl::PageRegistry::PageVisibility visibility,
                                               const QString& counterpart = QString())
{
    PhosphorControl::PageRegistry::Entry e;
    e.id = scopedPageId(id);
    e.parentId = scopedPageId(parent);
    e.title = id;
    e.controller = controller;
    if (leaf) {
        e.qmlSource = QUrl(QStringLiteral("qrc:/test/%1.qml").arg(id));
    }
    e.visibility = visibility;
    e.counterpartId = scopedPageId(counterpart);
    return e;
}

/// Mark @p page in @p pages and announce it, as the session does after an
/// edit.
void mark(PageRegistry& pages, const QString& page, bool dirty)
{
    if (pages.syncDirtyMembership(page, dirty)) {
        pages.announceDirtyPages();
    }
}

/// The staging domain of a section that another module adds to a page.
struct SectionDomain : PhosphorControl::StagingDomain
{
    bool isDirty() const override
    {
        return dirty;
    }
    void apply() override
    {
    }
    void discard() override
    {
        setDirty(false);
    }
    void setDirty(bool value)
    {
        if (dirty != value) {
            dirty = value;
            Q_EMIT dirtyChanged();
        }
    }
    bool dirty = false;
};

} // namespace

class TestConfigPageSession : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The local id is the scoped id without the scope of the module.
    void localId_stripsTheScope()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        ConfigPage page(scopedPageId(QStringLiteral("general")), values, {});
        QCOMPARE(page.id(), QStringLiteral("placement:general"));
        QCOMPARE(page.localId(), QStringLiteral("general"));
    }

    /// Without a session the page is clean, and its Reset is refused with a
    /// warning.
    void noSession_isCleanAndItsResetIsRefused()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        ConfigPage page(scopedPageId(QStringLiteral("general")), values, {});
        QVERIFY(!page.isDirty());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("follows no settings session")));
        page.resetToDefaults();
    }

    /// The page reports the dirty mark of its local page and announces each
    /// change of it once.
    void session_drivesTheDirtyMark()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        PageRegistry pages;
        FakeSession session;
        ConfigPage page(scopedPageId(QStringLiteral("general")), values, {});
        page.setSession(&session, &pages);
        QSignalSpy dirtyChanged(&page, &PhosphorControl::StagingDomain::dirtyChanged);
        QVERIFY(!page.isDirty());

        session.dirty = {QStringLiteral("general")};
        mark(pages, QStringLiteral("general"), true);
        QVERIFY(page.isDirty());
        QVERIFY(page.property("dirty").toBool());
        QCOMPARE(dirtyChanged.count(), 1);

        // Another page changes: this one does not announce.
        mark(pages, QStringLiteral("tiling-behavior"), true);
        QCOMPARE(dirtyChanged.count(), 1);

        session.dirty.clear();
        mark(pages, QStringLiteral("general"), false);
        QVERIFY(!page.isDirty());
        QCOMPARE(dirtyChanged.count(), 2);
    }

    /// An edit of a page that is already marked changes no mark, so the
    /// registry announces nothing. The page still announces the edge of its
    /// own dirty state, from the change of the value.
    void edit_ofAMarkedPageAnnouncesTheEdge()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        const PhosphorControl::ConfigEntry entry = boolEntry(settings);
        QVERIFY(!entry.anchor.isEmpty());
        SettingsValueSource values{settings};
        PageRegistry pages;
        FakeSession session;
        session.truth = [&settings, &entry](const QString& page) {
            return page == QLatin1String("general") && settings.isKeyModified(entry.group, entry.key);
        };
        ConfigPage page(scopedPageId(QStringLiteral("general")), values, {entry});
        page.setSession(&session, &pages);
        QSignalSpy dirtyChanged(&page, &PhosphorControl::StagingDomain::dirtyChanged);

        // The page is marked before its value moves, so it is still clean.
        mark(pages, QStringLiteral("general"), true);
        QVERIFY(!page.isDirty());
        QCOMPARE(dirtyChanged.count(), 0);

        const bool saved = settings.value(entry.group, entry.key).toBool();
        QVERIFY(settings.setValue(entry.group, entry.key, !saved));
        QVERIFY(page.isDirty());
        QCOMPARE(dirtyChanged.count(), 1);

        // Edited back: clean again, with the mark unchanged.
        QVERIFY(settings.setValue(entry.group, entry.key, saved));
        QVERIFY(!page.isDirty());
        QCOMPARE(dirtyChanged.count(), 2);
        QVERIFY(pages.isMarked(QStringLiteral("general")));
    }

    /// Reset goes to the session with the local id. A page that the session
    /// cannot reset is refused through the session, so the user reads why
    /// nothing changed.
    void reset_goesThroughTheSession()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        PageRegistry pages;
        FakeSession session;
        ConfigPage general(scopedPageId(QStringLiteral("general")), values, {});
        ConfigPage snapping(scopedPageId(QStringLiteral("snapping-overlay-behavior")), values, {});
        general.setSession(&session, &pages);
        snapping.setSession(&session, &pages);
        general.resetToDefaults();
        snapping.resetToDefaults();
        QCOMPARE(session.resets, QStringList{QStringLiteral("general")});
        QCOMPARE(session.refusals, QStringList{QStringLiteral("snapping-overlay-behavior")});
    }

    /// The page supports a reset only when the session can reset its scope,
    /// and only while it follows a session.
    void supportsReset_followsTheSession()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        PageRegistry pages;
        FakeSession session;
        ConfigPage general(scopedPageId(QStringLiteral("general")), values, {});
        ConfigPage snapping(scopedPageId(QStringLiteral("snapping-overlay-behavior")), values, {});
        QVERIFY(!general.supportsReset());
        general.setSession(&session, &pages);
        snapping.setSession(&session, &pages);
        QVERIFY(general.supportsReset());
        QVERIFY(!snapping.supportsReset());
        QVERIFY(!general.coversItsGroup());
        QVERIFY(general.coveredPageIds().isEmpty());
    }

    /// The Discard of one page discards its scope through the session. The
    /// Discard of the application, discard(), leaves the work to the session
    /// domain and discards nothing itself.
    void discardPage_goesThroughTheSession()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        PageRegistry pages;
        FakeSession session;
        ConfigPage general(scopedPageId(QStringLiteral("general")), values, {});
        ConfigPage snapping(scopedPageId(QStringLiteral("snapping-overlay-behavior")), values, {});
        general.discardPage();
        QVERIFY(session.discards.isEmpty());
        general.setSession(&session, &pages);
        snapping.setSession(&session, &pages);
        general.discard();
        QVERIFY(session.discards.isEmpty());
        general.discardPage();
        snapping.discardPage();
        QCOMPARE(session.discards, QStringList{QStringLiteral("general")});
    }

    /// A condensed simple page stands in for its group: it reports the dirty
    /// mark of the group, and the Reset of the host resets the whole group,
    /// as the Reset of the module does.
    void condensedPage_usesTheScopeOfItsGroup()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        FakeSession session;
        session.resettable = {QStringLiteral("snapping")};
        QObject owner;
        auto* simple = new ConfigPage(scopedPageId(QStringLiteral("snapping-simple")), values, {}, &owner);

        using PV = PhosphorControl::PageRegistry::PageVisibility;
        PhosphorControl::ApplicationController app;
        auto* tree = app.registry();
        const auto adapter = [&owner](const QString& id) {
            return new PageAdapter(scopedPageId(id), &owner);
        };
        QVERIFY(tree->registerPage(
            treeEntry(adapter(QStringLiteral("snapping")), QStringLiteral("snapping"), QString(), false, PV::Always)));
        QVERIFY(tree->registerPage(treeEntry(simple, QStringLiteral("snapping-simple"), QStringLiteral("snapping"),
                                             true, PV::SimpleOnly, QStringLiteral("snapping-overlay-behavior"))));
        QVERIFY(tree->registerPage(treeEntry(adapter(QStringLiteral("snapping-layouts")),
                                             QStringLiteral("snapping-layouts"), QStringLiteral("snapping"), true,
                                             PV::Always)));
        QVERIFY(tree->registerPage(treeEntry(adapter(QStringLiteral("snapping-overlay-behavior")),
                                             QStringLiteral("snapping-overlay-behavior"), QStringLiteral("snapping"),
                                             true, PV::AdvancedOnly, QStringLiteral("snapping-simple"))));
        // A second advanced page, as the real group has: the advanced mode
        // then shows more than one page of the group.
        QVERIFY(tree->registerPage(treeEntry(adapter(QStringLiteral("snapping-zoneselector")),
                                             QStringLiteral("snapping-zoneselector"), QStringLiteral("snapping"), true,
                                             PV::AdvancedOnly)));
        tree->setShowAdvanced(false);
        PageRegistry pages;
        pages.setApplication(&app);
        simple->setSession(&session, &pages);
        QCOMPARE(simple->dirtyScope(), QStringLiteral("snapping"));
        QVERIFY(simple->coversItsGroup());
        QVERIFY(simple->coveredPageIds().contains(QStringLiteral("placement:snapping-overlay-behavior")));

        // A section that another module adds to a covered page marks the
        // condensed page, and its Discard reaches the section.
        SectionDomain section;
        QVERIFY(app.registerDomain(&section));
        app.attachDomainToPage(&section, QStringLiteral("placement:snapping-overlay-behavior"));
        section.setDirty(true);
        QTRY_VERIFY(app.isPageDirty(QStringLiteral("placement:snapping-simple")));
        app.setCurrentPageId(QStringLiteral("placement:snapping-simple"));
        app.discardCurrentPage();
        QVERIFY(!section.isDirty());

        // In the advanced mode the condensed page covers nothing.
        tree->setShowAdvanced(true);
        QVERIFY(simple->coveredPageIds().isEmpty());
        tree->setShowAdvanced(false);

        // An edit of the advanced page behind it makes the group dirty.
        QSignalSpy dirtyChanged(simple, &PhosphorControl::StagingDomain::dirtyChanged);
        session.dirty = {QStringLiteral("snapping")};
        mark(pages, QStringLiteral("snapping-overlay-behavior"), true);
        QVERIFY(simple->isDirty());
        QCOMPARE(dirtyChanged.count(), 1);

        app.setCurrentPageId(QStringLiteral("placement:snapping-simple"));
        app.resetCurrentPage();
        QCOMPARE(session.resets, QStringList{QStringLiteral("snapping")});
        QVERIFY(session.refusals.isEmpty());
        QVERIFY(app.canResetPage(QStringLiteral("placement:snapping-simple")));

        // The Discard of the host discards the whole group too.
        session.discardable = {QStringLiteral("snapping")};
        app.discardCurrentPage();
        QCOMPARE(session.discards, QStringList{QStringLiteral("snapping")});
    }

    /// A page that follows its session before the registry joins the host
    /// takes the scope of its group then, and announces the edge.
    void condensedPage_takesItsScopeWhenTheRegistryJoins()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        FakeSession session;
        session.dirty = {QStringLiteral("snapping")};
        QObject owner;
        auto* simple = new ConfigPage(scopedPageId(QStringLiteral("snapping-simple")), values, {}, &owner);

        using PV = PhosphorControl::PageRegistry::PageVisibility;
        PhosphorControl::ApplicationController app;
        auto* tree = app.registry();
        QVERIFY(tree->registerPage(treeEntry(new PageAdapter(scopedPageId(QStringLiteral("snapping")), &owner),
                                             QStringLiteral("snapping"), QString(), false, PV::Always)));
        QVERIFY(tree->registerPage(treeEntry(simple, QStringLiteral("snapping-simple"), QStringLiteral("snapping"),
                                             true, PV::SimpleOnly, QStringLiteral("snapping-overlay-behavior"))));
        QVERIFY(tree->registerPage(
            treeEntry(new PageAdapter(scopedPageId(QStringLiteral("snapping-overlay-behavior")), &owner),
                      QStringLiteral("snapping-overlay-behavior"), QStringLiteral("snapping"), true, PV::AdvancedOnly,
                      QStringLiteral("snapping-simple"))));
        tree->setShowAdvanced(false);
        PageRegistry pages;
        simple->setSession(&session, &pages);
        QVERIFY(!simple->isDirty());

        QSignalSpy dirtyChanged(simple, &PhosphorControl::StagingDomain::dirtyChanged);
        pages.setApplication(&app);
        QCOMPARE(simple->dirtyScope(), QStringLiteral("snapping"));
        QVERIFY(simple->isDirty());
        QCOMPARE(dirtyChanged.count(), 1);
    }

    /// A page built while its settings differ from the baseline reports
    /// clean until it follows a session, and a value change before that
    /// announces nothing.
    void unattachedPage_announcesNoEdgeOfTheBaseDiff()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        const PhosphorControl::ConfigEntry entry = boolEntry(settings);
        QVERIFY(!entry.anchor.isEmpty());
        SettingsValueSource values{settings};
        const bool saved = settings.value(entry.group, entry.key).toBool();
        QVERIFY(settings.setValue(entry.group, entry.key, !saved));
        ConfigPage page(scopedPageId(QStringLiteral("general")), values, {entry});
        QVERIFY(!page.isDirty());
        QSignalSpy dirtyChanged(&page, &PhosphorControl::StagingDomain::dirtyChanged);
        QVERIFY(settings.setValue(entry.group, entry.key, saved));
        QCOMPARE(dirtyChanged.count(), 0);
    }

    /// A session destroyed before the page leaves the page clean, with the
    /// edge announced, and its Reset refused with a warning. A registry
    /// destroyed before the page does the same.
    void teardown_ofTheSessionOrTheRegistryLeavesThePageClean()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        {
            PageRegistry pages;
            auto session = std::make_unique<FakeSession>();
            session->dirty = {QStringLiteral("general")};
            ConfigPage page(scopedPageId(QStringLiteral("general")), values, {});
            page.setSession(session.get(), &pages);
            QVERIFY(page.isDirty());
            QSignalSpy dirtyChanged(&page, &PhosphorControl::StagingDomain::dirtyChanged);

            session.reset();
            QVERIFY(!page.isDirty());
            QCOMPARE(dirtyChanged.count(), 1);
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("follows no settings session")));
            page.resetToDefaults();
            // A change of the marks now reads no session.
            mark(pages, QStringLiteral("general"), true);
            QVERIFY(!page.isDirty());
            QCOMPARE(dirtyChanged.count(), 1);
        }
        {
            auto pages = std::make_unique<PageRegistry>();
            FakeSession session;
            session.dirty = {QStringLiteral("general")};
            ConfigPage page(scopedPageId(QStringLiteral("general")), values, {});
            page.setSession(&session, pages.get());
            QVERIFY(page.isDirty());
            QSignalSpy dirtyChanged(&page, &PhosphorControl::StagingDomain::dirtyChanged);

            pages.reset();
            QVERIFY(!page.isDirty());
            QCOMPARE(dirtyChanged.count(), 1);
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("follows no settings session")));
            page.resetToDefaults();
            QVERIFY(session.resets.isEmpty());
        }
    }

    /// A page whose id is not a scoped id of the module stays clean.
    void unscopedId_staysClean()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        PageRegistry pages;
        FakeSession session;
        session.dirty = {QStringLiteral("general")};
        ConfigPage page(QStringLiteral("general"), values, {});
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("is not a page of the module")));
        page.setSession(&session, &pages);
        QVERIFY(!page.isDirty());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("follows no settings session")));
        page.resetToDefaults();
        QVERIFY(session.resets.isEmpty());
    }

    /// The application lists the dirty page by its scoped id, and its Reset
    /// of the current page resets the page through the session. Apply and
    /// Discard of the page answer at once: the staging domain of the session
    /// saves and reloads it.
    void application_readsThePage()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        PageRegistry pages;
        FakeSession session;
        QObject owner;
        auto* page = new ConfigPage(scopedPageId(QStringLiteral("general")), values, {}, &owner);
        page->setSession(&session, &pages);
        PhosphorControl::ApplicationController app;
        app.registerPage(page, QString(), QStringLiteral("General"), QUrl(QStringLiteral("qrc:/test/General.qml")));
        QVERIFY(!app.isDirty());

        session.dirty = {QStringLiteral("general")};
        mark(pages, QStringLiteral("general"), true);
        QVERIFY(app.isDirty());
        QCOMPARE(app.dirtyPageIds(), QStringList{QStringLiteral("placement:general")});

        app.setCurrentPageId(QStringLiteral("placement:general"));
        app.resetCurrentPage();
        QCOMPARE(session.resets, QStringList{QStringLiteral("general")});

        QSignalSpy applied(page, &PhosphorControl::StagingDomain::applyResult);
        QSignalSpy discarded(page, &PhosphorControl::StagingDomain::discardResult);
        page->apply();
        page->discard();
        QCOMPARE(applied.count(), 1);
        QVERIFY(applied.at(0).at(0).toBool());
        QCOMPARE(discarded.count(), 1);
        QVERIFY(discarded.at(0).at(0).toBool());
    }

    /// Standalone module presence flags default to false, emit once on change,
    /// and do not emit on no-op repeat calls.
    void standaloneModules_defaultsAndEmitsOnChangeOnly()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource values{settings};
        ConfigPage page(scopedPageId(QStringLiteral("snapping-overlay-behavior")), values, {});
        QSignalSpy spy(&page, &ConfigPage::standaloneModulesChanged);

        QCOMPARE(page.hasStandaloneSnappingModule(), false);
        QCOMPARE(page.hasStandaloneTilingModule(), false);
        QCOMPARE(page.hasStandaloneScrollingModule(), false);
        QCOMPARE(page.property("hasStandaloneSnappingModule").toBool(), false);
        QCOMPARE(page.property("hasStandaloneTilingModule").toBool(), false);
        QCOMPARE(page.property("hasStandaloneScrollingModule").toBool(), false);

        page.setStandaloneModules(false, false, false);
        QCOMPARE(spy.count(), 0);

        page.setStandaloneModules(true, false, false);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(page.hasStandaloneSnappingModule(), true);
        QCOMPARE(page.hasStandaloneTilingModule(), false);
        QCOMPARE(page.hasStandaloneScrollingModule(), false);

        page.setStandaloneModules(true, false, false);
        QCOMPARE(spy.count(), 1);

        page.setStandaloneModules(true, true, false);
        QCOMPARE(spy.count(), 2);
        QCOMPARE(page.hasStandaloneTilingModule(), true);

        page.setStandaloneModules(true, true, true);
        QCOMPARE(spy.count(), 3);
        QCOMPARE(page.hasStandaloneScrollingModule(), true);

        page.setStandaloneModules(true, true, true);
        QCOMPARE(spy.count(), 3);

        page.setStandaloneModules(false, false, false);
        QCOMPARE(spy.count(), 4);
        QCOMPARE(page.hasStandaloneSnappingModule(), false);
        QCOMPARE(page.hasStandaloneTilingModule(), false);
        QCOMPARE(page.hasStandaloneScrollingModule(), false);
    }
};

QTEST_MAIN(TestConfigPageSession)
#include "test_config_page_session.moc"
