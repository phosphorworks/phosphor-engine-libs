// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_page_registry.cpp
 * @brief PageRegistry owns the active page, the mode and the dirty marks.
 *
 * The first cases pin the dirty marks with no page tree: the page that an
 * edit marks, the external-edit stack, the batching of the change signal,
 * the recompute and the value-blind latch. The last cases give the registry a
 * real ApplicationController with a small tree of the scoped ids of real
 * pages, and pin the navigation: the leaf of a category, the mode gate and its
 * counterpart, the scope of a condensed page, and that the active page and
 * the mode follow the host, which owns both.
 */

#include <QGuiApplication>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

#include "pageadapter.h"
#include "pageids.h"
#include "services/externaleditscope.h"
#include "services/pageregistry.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/PageRegistry.h>

using namespace PhosphorPlacementSettings;
using PV = PhosphorControl::PageRegistry::PageVisibility;

namespace {

/// A page of the tree, by the scoped ids of the host. Every page needs a
/// controller of its own, owned by @p owner.
PhosphorControl::PageRegistry::Entry entry(QObject* owner, const QString& id, const QString& parent, bool leaf,
                                           PV visibility, const QString& counterpart = QString())
{
    PhosphorControl::PageRegistry::Entry e;
    e.id = scopedPageId(id);
    e.parentId = scopedPageId(parent);
    e.title = id;
    e.controller = new PageAdapter(e.id, owner);
    if (leaf) {
        e.qmlSource = QUrl(QStringLiteral("qrc:/test/%1.qml").arg(id));
    }
    e.visibility = visibility;
    e.counterpartId = scopedPageId(counterpart);
    return e;
}

/// Overview, and the snapping category with its condensed simple page, the
/// library page and the advanced page that the simple page condenses.
void registerTree(PhosphorControl::ApplicationController& app)
{
    auto* tree = app.registry();
    QVERIFY(tree->registerPage(entry(&app, QStringLiteral("overview"), QString(), true, PV::Always)));
    QVERIFY(tree->registerPage(entry(&app, QStringLiteral("snapping"), QString(), false, PV::Always)));
    QVERIFY(tree->registerPage(entry(&app, QStringLiteral("snapping-simple"), QStringLiteral("snapping"), true,
                                     PV::SimpleOnly, QStringLiteral("snapping-overlay-behavior"))));
    QVERIFY(tree->registerPage(
        entry(&app, QStringLiteral("snapping-layouts"), QStringLiteral("snapping"), true, PV::Always)));
    QVERIFY(tree->registerPage(entry(&app, QStringLiteral("snapping-overlay-behavior"), QStringLiteral("snapping"),
                                     true, PV::AdvancedOnly, QStringLiteral("snapping-simple"))));
    // A page of another module.
    PhosphorControl::PageRegistry::Entry other;
    other.id = QStringLiteral("other:page");
    other.title = other.id;
    other.controller = new PageAdapter(other.id, &app);
    other.qmlSource = QUrl(QStringLiteral("qrc:/test/other.qml"));
    other.visibility = PV::Always;
    QVERIFY(tree->registerPage(other));
}

} // namespace

class TestPageRegistry : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// An edit marks the active page, or the top page of the external-edit
    /// stack. An unknown page pushes an empty entry that marks nothing of its
    /// own, and a pop restores the page below.
    void markEdited_targetsTheActiveOrTheExternalPage()
    {
        PageRegistry pages;
        QSignalSpy changed(&pages, &PageRegistry::dirtyPagesChanged);
        pages.setActivePage(QStringLiteral("overview"));
        pages.markEdited();
        QVERIFY(pages.isMarked(QStringLiteral("overview")));
        QCOMPARE(changed.count(), 1);
        pages.markEdited();
        QCOMPARE(changed.count(), 1);

        {
            ExternalEditScope outer(pages, QStringLiteral("general"));
            {
                ExternalEditScope inner(pages, QStringLiteral("no-such-page"));
                pages.markEdited();
            }
            QVERIFY(pages.isMarked(QStringLiteral("general")));
            pages.markEdited();
        }
        QCOMPARE(pages.markedPages(), (QSet<QString>{QStringLiteral("overview"), QStringLiteral("general")}));
        QCOMPARE(changed.count(), 2);

        pages.clearDirty();
        QVERIFY(!pages.hasDirtyPages());
        QCOMPARE(changed.count(), 3);
        pages.clearDirty();
        QCOMPARE(changed.count(), 3);
    }

    /// With no active page and no envelope, an edit has no target. It is not
    /// dropped: each page that the value truth finds dirty is marked, and an
    /// edit that no page can see keeps the registry dirty until a clean
    /// transition, so that Apply still saves it.
    void markEdited_withNoTargetKeepsTheEdit()
    {
        PageRegistry pages;
        QSignalSpy changed(&pages, &PageRegistry::dirtyPagesChanged);
        QCOMPARE(pages.activePage(), QString());

        pages.markEdited([](const QString& page) {
            return page == QLatin1String("general");
        });
        QCOMPARE(pages.markedPages(), QSet<QString>{QStringLiteral("general")});
        QVERIFY(pages.hasDirtyPages());
        QCOMPARE(changed.count(), 1);
        pages.clearDirty();
        QVERIFY(!pages.hasDirtyPages());
        QCOMPARE(changed.count(), 2);

        // No page is dirty: the edit is kept with no page.
        pages.markEdited([](const QString&) {
            return false;
        });
        QVERIFY(pages.markedPages().isEmpty());
        QVERIFY(pages.hasDirtyPages());
        QCOMPARE(changed.count(), 3);
        pages.markEdited();
        QCOMPARE(changed.count(), 3);
        // A recompute is a clean transition, and so is a clear.
        pages.recomputeDirtyPages([](const QString&) {
            return false;
        });
        QVERIFY(!pages.hasDirtyPages());
        QCOMPARE(changed.count(), 4);
        pages.markEdited();
        QVERIFY(pages.hasDirtyPages());
        pages.clearDirty();
        QVERIFY(!pages.hasDirtyPages());
        QCOMPARE(changed.count(), 6);
    }

    /// Inside a batch the change is announced once, when the outermost
    /// batch closes, and only when a mark flipped.
    void batch_announcesOnce()
    {
        PageRegistry pages;
        QSignalSpy changed(&pages, &PageRegistry::dirtyPagesChanged);
        {
            const PageRegistry::BatchScope outer(pages);
            {
                const PageRegistry::BatchScope inner(pages);
                QVERIFY(pages.syncDirtyMembership(QStringLiteral("general"), true));
                pages.announceDirtyPages();
            }
            QVERIFY(!pages.syncDirtyMembership(QStringLiteral("general"), true));
            QVERIFY(pages.syncDirtyMembership(QStringLiteral("tiling-behavior"), true));
            pages.announceDirtyPages();
            QCOMPARE(changed.count(), 0);
        }
        QCOMPARE(changed.count(), 1);
        {
            const PageRegistry::BatchScope batch(pages);
        }
        QCOMPARE(changed.count(), 1);
    }

    /// The value-blind latch holds only while a page is marked, and every
    /// clean transition drops it.
    void valueBlind_latchesOnlyWhileMarked()
    {
        PageRegistry pages;
        pages.setActivePage(QStringLiteral("overview"));
        pages.setValueBlindDirty();
        QVERIFY(!pages.valueBlindDirty());
        pages.markEdited();
        pages.setValueBlindDirty();
        QVERIFY(pages.valueBlindDirty());
        pages.clearDirty();
        QVERIFY(!pages.valueBlindDirty());

        // A Discard that empties the set drops it too.
        pages.markEdited();
        pages.setValueBlindDirty();
        pages.syncDirtyMembership(QStringLiteral("overview"), false);
        pages.announceDirtyPages();
        QVERIFY(!pages.valueBlindDirty());
    }

    /// A recompute starts from an empty set, so an old mark does not elect
    /// itself, drops the latch, and announces only a change.
    void recompute_startsEmpty()
    {
        PageRegistry pages;
        pages.setActivePage(QStringLiteral("overview"));
        pages.markEdited();
        pages.setValueBlindDirty();
        QSignalSpy changed(&pages, &PageRegistry::dirtyPagesChanged);
        pages.recomputeDirtyPages([&pages](const QString& page) {
            return page == QLatin1String("general") || pages.isMarked(page);
        });
        QCOMPARE(pages.markedPages(), QSet<QString>{QStringLiteral("general")});
        QVERIFY(!pages.valueBlindDirty());
        QCOMPARE(changed.count(), 1);
        pages.recomputeDirtyPages([](const QString& page) {
            return page == QLatin1String("general");
        });
        QCOMPARE(changed.count(), 1);
    }

    /// With no page tree, a valid page is shown, the change is announced with
    /// the navigating flag up, and an unknown page is refused.
    void setActivePage_withNoTree()
    {
        PageRegistry pages;
        QStringList order;
        bool navigatingDuringEmit = false;
        connect(&pages, &PageRegistry::activePageChanged, this, [&] {
            order << QStringLiteral("page");
            navigatingDuringEmit = pages.navigating();
        });
        connect(&pages, &PageRegistry::activeDirtyScopeChanged, this, [&] {
            order << QStringLiteral("scope");
        });
        pages.setActivePage(QStringLiteral("general"));
        QCOMPARE(pages.activePage(), QStringLiteral("general"));
        QCOMPARE(order, (QStringList{QStringLiteral("page"), QStringLiteral("scope")}));
        QVERIFY(navigatingDuringEmit);
        QVERIFY(!pages.navigating());

        order.clear();
        pages.setActivePage(QStringLiteral("no-such-page"));
        pages.setActivePage(QStringLiteral("general"));
        QCOMPARE(pages.activePage(), QStringLiteral("general"));
        QVERIFY(order.isEmpty());
        QCOMPARE(pages.dirtyScopeFor(QStringLiteral("general")), QStringLiteral("general"));
    }

    /// A handler that navigates again while the page changes is refused.
    void setActivePage_refusesReentry()
    {
        PageRegistry pages;
        connect(&pages, &PageRegistry::activePageChanged, this, [&pages] {
            pages.setActivePage(QStringLiteral("tiling-behavior"));
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("reentrant call refused")));
        pages.setActivePage(QStringLiteral("general"));
        QCOMPARE(pages.activePage(), QStringLiteral("general"));
    }

    /// A null application is refused, and so is a second one: its
    /// connections would announce each change of the host twice.
    void setApplication_refusesNullAndASecondCall()
    {
        PageRegistry pages;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("no application given")));
        pages.setApplication(nullptr);
        QVERIFY(!pages.advancedMode());

        PhosphorControl::ApplicationController app;
        registerTree(app);
        PhosphorControl::ApplicationController other;
        registerTree(other);
        pages.setApplication(&app);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("already follows an application")));
        pages.setApplication(&app);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("already follows an application")));
        pages.setApplication(&other);

        QSignalSpy mode(&pages, &PageRegistry::advancedModeChanged);
        QSignalSpy active(&pages, &PageRegistry::activePageChanged);
        app.registry()->setShowAdvanced(!app.registry()->showAdvanced());
        QCOMPARE(mode.count(), 1);
        app.setCurrentPageId(QStringLiteral("placement:overview"));
        QCOMPARE(active.count(), 1);
        // The second application is not followed.
        other.registry()->setShowAdvanced(!other.registry()->showAdvanced());
        other.setCurrentPageId(QStringLiteral("other:page"));
        QCOMPARE(mode.count(), 1);
        QCOMPARE(pages.activePage(), QStringLiteral("overview"));
    }

    /// The registry takes the mode of the host and never sets it.
    void tree_keepsTheModeOfTheHost()
    {
        PhosphorControl::ApplicationController app;
        registerTree(app);
        app.registry()->setShowAdvanced(true);
        PageRegistry pages;
        pages.setApplication(&app);
        QVERIFY(app.registry()->showAdvanced());
        QVERIFY(pages.advancedMode());

        QSignalSpy mode(&pages, &PageRegistry::advancedModeChanged);
        QSignalSpy scope(&pages, &PageRegistry::activeDirtyScopeChanged);
        app.registry()->setShowAdvanced(false);
        QVERIFY(!pages.advancedMode());
        QCOMPARE(mode.count(), 1);
        QCOMPARE(scope.count(), 1);
        app.registry()->setShowAdvanced(false);
        QCOMPARE(mode.count(), 1);
    }

    /// A host that is already in the advanced mode changes advancedMode from
    /// false when the registry joins it, so the registry announces it. A host
    /// in the simple mode changes nothing, so nothing is announced.
    void tree_announcesTheModeOfTheHostItJoins()
    {
        PhosphorControl::ApplicationController app;
        registerTree(app);
        app.registry()->setShowAdvanced(true);
        PageRegistry pages;
        QVERIFY(!pages.advancedMode());
        QSignalSpy mode(&pages, &PageRegistry::advancedModeChanged);
        pages.setApplication(&app);
        QVERIFY(pages.advancedMode());
        QCOMPARE(mode.count(), 1);

        PhosphorControl::ApplicationController simpleApp;
        registerTree(simpleApp);
        simpleApp.registry()->setShowAdvanced(false);
        PageRegistry simplePages;
        QSignalSpy simpleMode(&simplePages, &PageRegistry::advancedModeChanged);
        simplePages.setApplication(&simpleApp);
        QCOMPARE(simpleMode.count(), 0);
    }

    /// The active page is the local id of the current page of the host, and
    /// empty while the host shows a page of another module or none.
    void tree_followsTheCurrentPageOfTheHost()
    {
        PhosphorControl::ApplicationController app;
        registerTree(app);
        PageRegistry pages;
        pages.setApplication(&app);
        QCOMPARE(app.currentPageId(), QString());
        QCOMPARE(pages.activePage(), QString());

        QSignalSpy active(&pages, &PageRegistry::activePageChanged);
        app.setCurrentPageId(QStringLiteral("placement:overview"));
        QCOMPARE(pages.activePage(), QStringLiteral("overview"));
        QCOMPARE(active.count(), 1);

        app.setCurrentPageId(QStringLiteral("other:page"));
        QCOMPARE(pages.activePage(), QString());
        QCOMPARE(active.count(), 2);
        // An edit then belongs to no page of the module. It is kept, so
        // that Apply saves it.
        pages.markEdited();
        QVERIFY(pages.markedPages().isEmpty());
        QVERIFY(pages.hasDirtyPages());
    }

    /// A category resolves to its first leaf that the mode shows, a page that
    /// the mode hides goes to its counterpart, and the module asks the host
    /// for the page by its scoped id.
    void tree_resolvesGatesAndAsksTheHost()
    {
        PhosphorControl::ApplicationController app;
        registerTree(app);
        app.registry()->setShowAdvanced(false);
        PageRegistry pages;
        pages.setApplication(&app);
        QVERIFY(!pages.advancedMode());

        pages.setActivePage(QStringLiteral("snapping"));
        QCOMPARE(app.currentPageId(), QStringLiteral("placement:snapping-simple"));
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-simple"));
        // The condensed page speaks for its category in simple mode: the
        // library page beside it does not count.
        QCOMPARE(pages.activeDirtyScope(), QStringLiteral("snapping"));
        QCOMPARE(pages.dirtyScopeFor(QStringLiteral("snapping-layouts")), QStringLiteral("snapping-layouts"));

        // A flip of the mode by the host moves the host to the counterpart,
        // and the registry follows it.
        app.registry()->setShowAdvanced(true);
        QCOMPARE(app.currentPageId(), QStringLiteral("placement:snapping-overlay-behavior"));
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-overlay-behavior"));
        // Back in the simple mode, the host returns to the condensed page.
        app.registry()->setShowAdvanced(false);
        QCOMPARE(app.currentPageId(), QStringLiteral("placement:snapping-simple"));
        app.registry()->setShowAdvanced(true);
        QCOMPARE(app.currentPageId(), QStringLiteral("placement:snapping-overlay-behavior"));

        // A page the mode hides, asked for directly, goes to its counterpart.
        pages.setActivePage(QStringLiteral("snapping-simple"));
        QCOMPARE(app.currentPageId(), QStringLiteral("placement:snapping-overlay-behavior"));
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-overlay-behavior"));

        // The anchor of an address is stashed for the scoped id of the
        // resolved page.
        QSignalSpy anchor(&app, &PhosphorControl::ApplicationController::pendingAnchorChanged);
        pages.navigateTo(QStringLiteral("snapping#zones"));
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-layouts"));
        QCOMPARE(anchor.count(), 1);
        QCOMPARE(app.takePendingAnchor(QStringLiteral("placement:snapping-layouts")), QStringLiteral("zones"));
        pages.navigateTo(QStringLiteral("no-such-page#zones"));
        QCOMPARE(anchor.count(), 1);
    }

    /// While a page is shown a mark goes to it, and an external edit of a
    /// category goes to the page that owns its enable key.
    void tree_externalEditOfACategoryMarksTheOwner()
    {
        PhosphorControl::ApplicationController app;
        registerTree(app);
        app.registry()->setShowAdvanced(false);
        PageRegistry pages;
        pages.setApplication(&app);
        {
            ExternalEditScope scope(pages, QStringLiteral("snapping"));
            pages.markEdited();
        }
        QCOMPARE(pages.markedPages(), QSet<QString>{QStringLiteral("snapping-overlay-behavior")});
    }
};

QTEST_MAIN(TestPageRegistry)
#include "test_page_registry.moc"
