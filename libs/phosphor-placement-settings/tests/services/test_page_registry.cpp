// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_page_registry.cpp
 * @brief PageRegistry owns the active page, the mode and the dirty marks.
 *
 * The first cases pin the dirty marks with no page tree: the page that an
 * edit marks, the external-edit stack, the batching of the change signal,
 * the recompute and the value-blind latch. The last cases give the registry a
 * real ApplicationController with a small tree of real page ids, and pin the
 * navigation: the leaf of a category, the mode gate and its counterpart, the
 * scope of a condensed page, and the sync with currentPageId both ways.
 */

#include <QGuiApplication>
#include <QSignalSpy>
#include <QTest>

#include "pageadapter.h"
#include "services/externaleditscope.h"
#include "services/pageregistry.h"

#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/PageRegistry.h>

using namespace PhosphorPlacementSettings;
using PV = PhosphorControl::PageRegistry::PageVisibility;

namespace {

/// A page of the tree. Every page needs a controller of its own, owned by
/// @p owner.
PhosphorControl::PageRegistry::Entry entry(QObject* owner, const QString& id, const QString& parent, bool leaf,
                                           PV visibility, const QString& counterpart = QString())
{
    PhosphorControl::PageRegistry::Entry e;
    e.id = id;
    e.parentId = parent;
    e.title = id;
    e.controller = new PageAdapter(id, owner);
    if (leaf) {
        e.qmlSource = QUrl(QStringLiteral("qrc:/test/%1.qml").arg(id));
    }
    e.visibility = visibility;
    e.counterpartId = counterpart;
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

    /// A category resolves to its first leaf that the mode shows, a mode flip
    /// moves a hidden page to its counterpart, and the current page of the
    /// application follows, both ways.
    void tree_resolvesGatesAndSyncs()
    {
        PhosphorControl::ApplicationController app;
        registerTree(app);
        PageRegistry pages;
        pages.setApplication(&app);
        QVERIFY(!app.registry()->showAdvanced());
        QCOMPARE(app.currentPageId(), QStringLiteral("overview"));

        pages.setActivePage(QStringLiteral("snapping"));
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-simple"));
        QCOMPARE(app.currentPageId(), QStringLiteral("snapping-simple"));
        // The condensed page speaks for its category in simple mode: the
        // library page beside it does not count.
        QCOMPARE(pages.activeDirtyScope(), QStringLiteral("snapping"));
        QCOMPARE(pages.dirtyScopeFor(QStringLiteral("snapping-layouts")), QStringLiteral("snapping-layouts"));

        QSignalSpy mode(&pages, &PageRegistry::advancedModeChanged);
        QSignalSpy scope(&pages, &PageRegistry::activeDirtyScopeChanged);
        pages.setAdvancedMode(true);
        QCOMPARE(mode.count(), 1);
        QVERIFY(app.registry()->showAdvanced());
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-overlay-behavior"));
        QCOMPARE(app.currentPageId(), QStringLiteral("snapping-overlay-behavior"));
        QVERIFY(scope.count() >= 1);
        pages.setAdvancedMode(true);
        QCOMPARE(mode.count(), 1);

        // A page the mode hides, asked for directly, goes to its counterpart.
        pages.setActivePage(QStringLiteral("snapping-simple"));
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-overlay-behavior"));

        // The application's own navigation moves the active page.
        app.setCurrentPageId(QStringLiteral("overview"));
        QCOMPARE(pages.activePage(), QStringLiteral("overview"));

        // The anchor of an address is stashed for the resolved page.
        QSignalSpy anchor(&app, &PhosphorControl::ApplicationController::pendingAnchorChanged);
        pages.navigateTo(QStringLiteral("snapping#zones"));
        QCOMPARE(pages.activePage(), QStringLiteral("snapping-layouts"));
        QCOMPARE(anchor.count(), 1);
        pages.navigateTo(QStringLiteral("no-such-page#zones"));
        QCOMPARE(anchor.count(), 1);
    }

    /// While a page is shown a mark goes to it, and an external edit of a
    /// category goes to the page that owns its enable key.
    void tree_externalEditOfACategoryMarksTheOwner()
    {
        PhosphorControl::ApplicationController app;
        registerTree(app);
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
