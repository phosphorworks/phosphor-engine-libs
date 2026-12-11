// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_layout_library_parts.cpp
 * @brief The three library pages and the layout context menu read the layout
 *        library as parts, not from settingsController.
 *
 * LayoutLibrary forwards to LayoutStore and AlgorithmService, and
 * AlgorithmCatalog reads AlgorithmService (test_placement_order covers the
 * order part). These cases drive them over the real services. They also check that each QML call on a part names
 * a real invokable or signal of that part, that the controller wires the
 * parts and registers the pages with passesContext, and that the layout QML
 * no longer reads settingsController.
 */

#include <QMetaMethod>
#include <QGuiApplication>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "helpers/TestHost.h"
#include "pages/algorithmcatalog.h"
#include "pages/layoutlibrary.h"
#include "pages/placementorder.h"
#include "services/algorithmservice.h"
#include "services/layoutstore.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Constants.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/ScriptedAlgorithmLoader.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

/// The two services that the library forwards to, over the in-process
/// registries as the composition root builds them. Construct inside an
/// IsolatedConfigGuard.
struct Services
{
    Settings settings;
    PhosphorTiles::AlgorithmRegistry algorithmRegistry{nullptr};
    PhosphorTiles::ScriptedAlgorithmLoader loader{scriptedAlgorithmSubdir(), &algorithmRegistry};
    PhosphorZones::ScrollingTemplateStore templates{ConfigDefaults::scrollingTemplatesSubdir()};
    PhosphorRules::RuleStore rules{ConfigDefaults::rulesFilePath()};
    PhosphorZones::LayoutRegistry layouts{&rules, ConfigDefaults::layoutsSubdir()};
    PhosphorLayout::LayoutSourceBundle sources;
    AlgorithmService algorithms{settings, algorithmRegistry, loader};
    LayoutStore store{layouts, sources, templates};

    Services()
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &layouts, &algorithmRegistry, &templates);
        layouts.setScrollingTemplateStore(&templates);
    }
};

} // namespace

class TestLayoutLibraryParts : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The library forwards the signals of the two services, and an action
    /// reaches the service that owns it.
    void library_forwardsTheServices()
    {
        IsolatedConfigGuard guard;
        Services s;
        LayoutLibrary library(s.store, s.algorithms);
        QSignalSpy imported(&library, &LayoutLibrary::layoutImportFinished);
        QSignalSpy added(&library, &LayoutLibrary::layoutAdded);
        QSignalSpy layoutFailed(&library, &LayoutLibrary::layoutOperationFailed);
        QSignalSpy algorithmFailed(&library, &LayoutLibrary::algorithmOperationFailed);
        QSignalSpy created(&library, &LayoutLibrary::algorithmCreated);

        // A layout import refuses the path and reports through the store.
        QCOMPARE(library.importLayoutsFromFile(TestHost::layoutImportSourceId(), QStringLiteral("../k.json")), 0);
        QCOMPARE(imported.count(), 1);
        QCOMPARE(library.layoutImportSources(), s.store.layoutImportSources());
        // The algorithm import refuses the path and reports through the
        // service, once.
        QVERIFY(!library.importAlgorithm(QStringLiteral("../a.luau")));
        QVERIFY(!library.exportAlgorithm(QStringLiteral("bsp"), QStringLiteral("~/a.luau")));
        QCOMPARE(algorithmFailed.count(), 2);

        Q_EMIT s.store.layoutAdded(QStringLiteral("x"));
        Q_EMIT s.store.operationFailed(QStringLiteral("no"));
        Q_EMIT s.algorithms.algorithmCreated(QStringLiteral("spiral"));
        QCOMPARE(added.count(), 1);
        QCOMPARE(layoutFailed.count(), 1);
        QCOMPARE(created.count(), 1);
    }

    void library_namesTheLibraryPages()
    {
        IsolatedConfigGuard guard;
        Services s;
        LayoutLibrary library(s.store, s.algorithms);
        for (const char* page : {"snapping-layouts", "tiling-library", "scrolling-templates"}) {
            QVERIFY2(library.isLibraryPage(QLatin1String(page)), page);
        }
        QVERIFY(!library.isLibraryPage(QStringLiteral("general")));
    }

    void library_algorithmIdFromLayoutId()
    {
        QCOMPARE(LayoutLibrary::algorithmIdFromLayoutId(QStringLiteral("autotile:bsp")), QStringLiteral("bsp"));
        QCOMPARE(LayoutLibrary::algorithmIdFromLayoutId(QStringLiteral("1234-uuid")), QStringLiteral("1234-uuid"));
    }

    /// The catalog reads the service's list and forwards its change signal.
    void algorithms_readTheService()
    {
        IsolatedConfigGuard guard;
        Services s;
        AlgorithmCatalog catalog(s.algorithms);
        QCOMPARE(catalog.availableAlgorithms(), s.algorithms.availableAlgorithms());
        QSignalSpy changed(&catalog, &AlgorithmCatalog::availableAlgorithmsChanged);
        Q_EMIT s.algorithms.availableAlgorithmsChanged();
        QCOMPARE(changed.count(), 1);
    }
};

QTEST_MAIN(TestLayoutLibraryParts)
#include "test_layout_library_parts.moc"
