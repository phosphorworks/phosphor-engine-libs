// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_settings_session.cpp
 * @brief SettingsSession owns the load, the save and the dirty tracking.
 *
 * The session runs over real services: Settings in an isolated config home,
 * a PageRegistry with no ApplicationController, and the staging of the
 * virtual screens and the orders. ctest gives each test a private session
 * bus where no daemon answers, so every daemon call fails at once. The cases
 * pin what an edit marks, what a load, a save and a factory reset do to the
 * marks, and how an external change keeps the edits.
 */

#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/TestHost.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pages/namedworkspaces.h"
#include "pages/placementorder.h"
#include "pages/settingscatalog.h"
#include "pages/virtualscreenstaging.h"
#include "services/externaleditscope.h"
#include "services/layoutstore.h"
#include "services/pageregistry.h"
#include "services/settingssession.h"
#include "services/settingsstagingdomain.h"
#include "services/stagingservice.h"
#include "utils/screenhelper.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <memory>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// The session and the services that it holds, in an isolated config home.
struct Fixture
{
    IsolatedConfigGuard guard;
    PhosphorTiles::AlgorithmRegistry algorithms{nullptr};
    PhosphorZones::ScrollingTemplateStore templates{ConfigDefaults::scrollingTemplatesSubdir()};
    PhosphorRules::RuleStore rules{ConfigDefaults::rulesFilePath()};
    PhosphorZones::LayoutRegistry layouts{&rules, ConfigDefaults::layoutsSubdir()};
    PhosphorLayout::LayoutSourceBundle sources;
    LayoutStore store{layouts, sources, templates};
    Settings settings{&rules, nullptr};
    PageRegistry pages;
    StagingService staging;
    ScreenHelper screens{&settings, nullptr};
    SettingsCatalog catalog{store};
    NamedWorkspaces workspaces{settings,
                               [] {
                                   return false;
                               },
                               20};
    VirtualScreenStaging virtualScreens;
    PlacementOrder snappingOrder{settings, PlacementOrder::Mode::Snapping, noCandidates()};
    PlacementOrder tilingOrder{settings, PlacementOrder::Mode::Tiling, noCandidates()};
    PlacementOrder scrollingOrder{settings, PlacementOrder::Mode::Scrolling, noCandidates()};
    SettingsSession::Services services;
    std::unique_ptr<SettingsSession> session;

    /// @p showPage false leaves the registry with no active page, as while
    /// the host shows a page of another module.
    explicit Fixture(bool showPage = true)
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &layouts, &algorithms, &templates);
        services.settings = &settings;
        services.pages = &pages;
        services.staging = &staging;
        services.screens = &screens;
        services.localRuleStore = &rules;
        services.layoutStore = &store;
        services.catalog = &catalog;
        services.workspaces = &workspaces;
        services.virtualScreens = &virtualScreens;
        services.snappingOrder = &snappingOrder;
        services.tilingOrder = &tilingOrder;
        services.scrollingOrder = &scrollingOrder;
        session = std::make_unique<SettingsSession>(services);
        session->connectSettingsEdits();
        if (showPage) {
            pages.setActivePage(QStringLiteral("general"));
        }
    }

    static PlacementOrder::Candidates noCandidates()
    {
        return [](bool) {
            return QVariantList();
        };
    }

    /// A frame rate that differs from the committed one.
    int editedFrameRate() const
    {
        return settings.shaderFrameRate() == 30 ? 45 : 30;
    }
};

/// Runs the queued work of the current event-loop turn.
void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
}

} // namespace

class TestSettingsSession : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A Settings edit marks the active page, and the reconcile of the next
    /// turn keeps the mark while the value differs from the saved one.
    void edit_marksTheActivePage()
    {
        Fixture f;
        QVERIFY(!f.session->needsSave());
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("general")});
        QVERIFY(f.session->isPageDirty(QStringLiteral("general")));
        settle();
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("general")});
    }

    /// While the host shows no page of the module, an edit has no page to
    /// mark. It is not lost: the page whose value moved is marked, the staging
    /// domain is dirty, and Apply saves the edit.
    void edit_withNoActivePageSurvivesToApply()
    {
        Fixture f(false);
        QCOMPARE(f.pages.activePage(), QString());
        SettingsStagingDomain domain(f.session.get(), &f.pages);
        QSignalSpy domainDirty(&domain, &PhosphorControl::StagingDomain::dirtyChanged);
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        QVERIFY(f.session->needsSave());
        QVERIFY(f.pages.isMarked(QStringLiteral("general")));
        QVERIFY(domain.isDirty());
        QCOMPARE(domainDirty.count(), 1);
        settle();
        QVERIFY(domain.isDirty());

        QSignalSpy applied(&domain, &PhosphorControl::StagingDomain::applyResult);
        domain.apply();
        settle();
        QCOMPARE(applied.count(), 1);
        QVERIFY(!domain.isDirty());
        Settings again;
        QCOMPARE(again.shaderFrameRate(), edited);
    }

    /// A per-screen edit with no active page keeps the session dirty after
    /// another page was marked and unmarked, and a later plain edit ran the
    /// reconcile.
    void perScreenEdit_withNoActivePageSurvivesAnotherPagesRoundTrip()
    {
        Fixture f(false);
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        QVERIFY(f.session->needsSave());
        {
            ExternalEditScope scope(f.pages, QStringLiteral("general"));
            f.pages.markEdited();
        }
        QVERIFY(f.pages.isMarked(QStringLiteral("general")));
        f.session->reconcilePageDirty(QStringLiteral("general"));
        QVERIFY(!f.pages.isMarked(QStringLiteral("general")));

        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.setShaderFrameRate(saved);
        settle();
        QVERIFY(f.session->needsSave());
    }

    /// An edit set back to its saved value with no active page leaves the
    /// session clean once the reconcile ran, with no unsaved state left.
    void edit_setBackWithNoActivePageLeavesNothingUnsaved()
    {
        Fixture f(false);
        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.setShaderFrameRate(saved);
        settle();
        QVERIFY(f.pages.markedPages().isEmpty());
        QVERIFY(!f.session->needsSave());
    }

    /// A Discard of the page that an edit with no active page marked leaves
    /// the session clean at once, with nothing unsaved left.
    void edit_withNoActivePageIsCleanAfterADiscardOfItsPage()
    {
        Fixture f(false);
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.pages.isMarked(QStringLiteral("general")));
        QVERIFY(f.session->needsSave());
        f.session->discardPage(QStringLiteral("general"));
        QVERIFY(!f.pages.isMarked(QStringLiteral("general")));
        QVERIFY(!f.session->needsSave());
    }

    /// A per-screen edit with no active page stays unsaved when a page that
    /// another edit marked is discarded.
    void perScreenEdit_withNoActivePageSurvivesADiscardOfAnotherPage()
    {
        Fixture f(false);
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.pages.isMarked(QStringLiteral("general")));
        f.session->discardPage(QStringLiteral("general"));
        settle();
        QVERIFY(f.session->needsSave());
    }

    /// An edit that no page can see, with no active page, still keeps the
    /// session dirty until a save.
    void perScreenEdit_withNoActivePageKeepsNeedsSave()
    {
        Fixture f(false);
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        QVERIFY(f.pages.markedPages().isEmpty());
        QVERIFY(f.session->needsSave());
        settle();
        QVERIFY(f.session->needsSave());
        f.session->save();
        settle();
        QVERIFY(!f.session->needsSave());
    }

    /// A write of a key of the host marks no page of the module and asks for
    /// no save: the host's extension stages it in its own domain. This holds
    /// on a page that has page data and on one that has none.
    void hostEdit_marksNoPage_data()
    {
        QTest::addColumn<QString>("page");
        QTest::newRow("page with data") << QStringLiteral("general");
        QTest::newRow("page without data") << QStringLiteral("overview");
    }
    void hostEdit_marksNoPage()
    {
        QFETCH(QString, page);
        Fixture f;
        f.pages.setActivePage(page);
        QVERIFY(f.settings.setHostValue(TestHost::renderingGroup(), TestHost::gpuKey(), QStringLiteral("1002:73bf")));
        QVERIFY(f.pages.dirtyPages().isEmpty());
        QVERIFY(!f.session->needsSave());
        settle();
        QVERIFY(f.pages.dirtyPages().isEmpty());
        QVERIFY(!f.session->needsSave());
    }

    /// An unsaved edit of a key of the host stays across an external reload,
    /// and still reads as unsaved, when no page of the module is dirty.
    void externalChange_keepsAHostEdit()
    {
        Fixture f;
        const QString gpu = QStringLiteral("1002:73bf");
        QVERIFY(f.settings.setHostValue(TestHost::renderingGroup(), TestHost::gpuKey(), gpu));
        QVERIFY(!f.session->needsSave());
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        QCOMPARE(f.settings.hostValue(TestHost::renderingGroup(), TestHost::gpuKey()).toString(), gpu);
        QVERIFY(f.settings.isKeyModified(TestHost::renderingGroup(), TestHost::gpuKey()));
        QVERIFY(f.pages.dirtyPages().isEmpty());
    }

    /// A save of the module writes an unsaved edit of a key of the host too:
    /// Save writes the whole config file.
    void save_writesAHostEdit()
    {
        Fixture f;
        const QString gpu = QStringLiteral("1002:73bf");
        f.settings.setShaderFrameRate(f.editedFrameRate());
        QVERIFY(f.settings.setHostValue(TestHost::renderingGroup(), TestHost::gpuKey(), gpu));
        f.session->save();
        settle();
        QVERIFY(!f.settings.isKeyModified(TestHost::renderingGroup(), TestHost::gpuKey()));
        Settings again;
        QCOMPARE(again.hostValue(TestHost::renderingGroup(), TestHost::gpuKey()).toString(), gpu);
    }

    /// A value edited back to the saved one drops the mark on the next turn.
    void editBackToSaved_dropsTheMark()
    {
        Fixture f;
        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.settings.setShaderFrameRate(saved);
        QVERIFY(f.session->needsSave());
        settle();
        QVERIFY(!f.session->needsSave());
    }

    /// A load adopts the file: the edit is gone, and the NOTIFYs of the load
    /// are not edits.
    void load_dropsTheEditsAndMarksNothing()
    {
        Fixture f;
        const int saved = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.session->load();
        QCOMPARE(f.settings.shaderFrameRate(), saved);
        QVERIFY(!f.session->needsSave());
        QVERIFY(!f.session->loading());
    }

    /// A save writes the file and clears the marks. The saving flag holds for
    /// one more turn, and savingFinished comes after it, once.
    void save_writesClearsAndFinishesOnTheNextTurn()
    {
        Fixture f;
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        QSignalSpy finished(f.session.get(), &SettingsSession::savingFinished);
        QSignalSpy writeFailed(f.session.get(), &SettingsSession::configWriteFailed);
        f.session->save();
        QVERIFY(!f.session->needsSave());
        QVERIFY(f.session->saving());
        QCOMPARE(finished.count(), 0);
        settle();
        QVERIFY(!f.session->saving());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(writeFailed.count(), 0);
        f.session->load();
        QCOMPARE(f.settings.shaderFrameRate(), edited);
    }

    /// An edit while the save runs is the save's own echo, not an edit.
    void editWhileSaving_marksNothing()
    {
        Fixture f;
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.session->save();
        QVERIFY(f.session->saving());
        f.session->onSettingsPropertyChanged();
        QVERIFY(!f.session->needsSave());
        settle();
    }

    /// A per-screen override edit has no manifest key, so it latches the
    /// reconcile off, and the mark stays.
    void perScreenEdit_latchesTheReconcile()
    {
        Fixture f;
        f.settings.setPerScreenAutotileSetting(QStringLiteral("DP-1"), QStringLiteral("MasterCount"), 3);
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("general")});
        QVERIFY(f.pages.valueBlindDirty());
        settle();
        QCOMPARE(f.pages.dirtyPages(), QStringList{QStringLiteral("general")});
    }

    /// An external change with no edits is a load. With edits, the untouched
    /// keys are adopted and the edit and its mark stay.
    void externalChange_keepsTheEdits()
    {
        Fixture f;
        const int edited = f.editedFrameRate();
        f.settings.setShaderFrameRate(edited);
        QVERIFY(QMetaObject::invokeMethod(f.session.get(), "onExternalSettingsChanged"));
        QCOMPARE(f.settings.shaderFrameRate(), edited);
        QVERIFY(f.session->needsSave());

        Fixture clean;
        QVERIFY(QMetaObject::invokeMethod(clean.session.get(), "onExternalSettingsChanged"));
        QVERIFY(!clean.session->needsSave());
    }

    /// A factory reset writes the defaults and leaves the config pages
    /// clean. With no daemon, the quick layout slots of each mode cannot be
    /// read, so each Quick Shortcuts page reports the reset as refused.
    void defaults_resetsAndReportsTheUnreadableSlots()
    {
        Fixture f;
        const int defaultRate = f.settings.shaderFrameRate();
        f.settings.setShaderFrameRate(f.editedFrameRate());
        f.session->save();
        settle();
        QVERIFY(f.settings.shaderFrameRate() != defaultRate);
        QSignalSpy refused(f.session.get(), &SettingsSession::pageResetFailed);
        f.session->defaults();
        QCOMPARE(f.settings.shaderFrameRate(), defaultRate);
        QVERIFY(!f.session->isPageDirty(QStringLiteral("general")));
        QCOMPARE(refused.count(), 3);
        for (const QList<QVariant>& args : refused) {
            QCOMPARE(args.at(1).toString(), QString(SettingsSession::ReasonDaemonUnreachable));
        }
    }
};

QTEST_MAIN(TestSettingsSession)
#include "test_settings_session.moc"
