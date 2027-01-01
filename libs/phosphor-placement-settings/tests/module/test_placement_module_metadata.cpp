// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The metadata source of the module plugin against the tables of the
// library. The tests that load the plugin read their page lists from the
// metadata (helpers/ModulePageLists.h), since they cannot link the library.
// This test links it, loads no plugin, and checks that those lists are the
// tables.

#include "helpers/ModulePageLists.h"
#include "pages/pagekeys.h"
#include "pages/pagetopology.h"

#include <QSet>
#include <QTest>

using namespace PhosphorPlacementSettings;
using namespace PhosphorPlacementSettings::TestHelpers;

class TestPlacementModuleMetadata : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The metadata reads at all, so the checks below do not pass on an
    /// empty list.
    void source_hasPages()
    {
        QVERIFY(modulePagesFromSource().size() >= 60);
    }

    /// The pages of the animations controller in the metadata are the pages
    /// of animationControllerPageIds().
    void animationControllerPages_matchTheLibrary()
    {
        const QStringList fromSource = moduleAnimationControllerPages();
        QCOMPARE(QSet<QString>(fromSource.cbegin(), fromSource.cend()),
                 QSet<QString>(animationControllerPageIds().cbegin(), animationControllerPageIds().cend()));
    }

    /// The children of the decoration surfaces group in the metadata are the
    /// children that pageGroupChildren() gives it.
    void decorationSurfacePages_matchTheLibrary()
    {
        const QStringList fromSource = moduleDecorationSurfacePages();
        QCOMPARE(QSet<QString>(fromSource.cbegin(), fromSource.cend()),
                 pageGroupChildren().value(QStringLiteral("decorations-surfaces")));
    }

    /// Each group of the metadata is a key of pageGroupChildren() and holds
    /// the same pages there. pageGroupChildren() maps a group to the leaves
    /// under it at any depth, which the dirty mark of the group follows. It
    /// leaves out the pages that are never dirty: the layout library pages
    /// (isLibraryPage()) and overlays-sets (see pagetopology.cpp).
    void groups_matchPageGroupChildren()
    {
        const QStringList groups = modulePagesWhereGroupIs(true);
        QVERIFY(!groups.isEmpty());
        int compared = 0;
        for (const QString& group : groups) {
            const auto children = pageGroupChildren().constFind(group);
            QVERIFY2(children != pageGroupChildren().constEnd(), qPrintable(group));
            QSet<QString> fromSource;
            for (const QString& leaf : moduleLeavesUnder(group)) {
                if (!isLibraryPage(leaf) && leaf != QLatin1String("overlays-sets")) {
                    fromSource.insert(leaf);
                }
            }
            if (fromSource != *children) {
                const QSet<QString> onlySource = fromSource - *children;
                const QSet<QString> onlyLibrary = *children - fromSource;
                QFAIL(qPrintable(
                    QStringLiteral("%1: only in the metadata [%2], only in pageGroupChildren() [%3]")
                        .arg(group, QStringList(onlySource.cbegin(), onlySource.cend()).join(QLatin1String(", ")),
                             QStringList(onlyLibrary.cbegin(), onlyLibrary.cend()).join(QLatin1String(", ")))));
            }
            ++compared;
        }
        QVERIFY(compared > 0);
    }

    /// Each page of the metadata that is not a group is a page that the
    /// library can navigate to.
    void pages_areValidPageNames()
    {
        const QStringList pages = modulePagesWhereGroupIs(false);
        QVERIFY(!pages.isEmpty());
        for (const QString& id : pages) {
            QVERIFY2(validPageNames().contains(id), qPrintable(id));
        }
    }
};

QTEST_MAIN(TestPlacementModuleMetadata)
#include "test_placement_module_metadata.moc"
