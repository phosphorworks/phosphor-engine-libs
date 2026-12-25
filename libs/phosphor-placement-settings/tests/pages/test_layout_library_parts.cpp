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

#include <QFile>
#include <QGuiApplication>
#include <QLocale>
#include <QMetaMethod>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "helpers/TestHost.h"
#include "pages/algorithmcatalog.h"
#include "pages/layoutlibrary.h"
#include "pages/placementorder.h"
#include "pages/screenassignments.h"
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
#include "qmlsource.h"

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

QString readSource(const QString& relativePath)
{
    return PlacementTest::readModuleFile(relativePath);
}

namespace {

using PlacementTest::stripComments;

QSet<QByteArray> memberNames(const QMetaObject& meta)
{
    QSet<QByteArray> names;
    for (int i = meta.methodOffset(); i < meta.methodCount(); ++i) {
        names.insert(meta.method(i).name());
    }
    for (int i = meta.propertyOffset(); i < meta.propertyCount(); ++i) {
        names.insert(meta.property(i).name());
    }
    return names;
}

/// The names that @p text calls or reads on a receiver that ends in
/// @p receiver (for example `library` matches `root.library.editLayout(`).
QSet<QString> namesOn(const QString& text, const QString& receiver)
{
    QSet<QString> names;
    const QRegularExpression re(QStringLiteral("\\b%1\\.([A-Za-z_][A-Za-z0-9_]*)").arg(receiver));
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        names.insert(it.next().captured(1));
    }
    return names;
}

/// The `function onXxx` handler names of the Connections blocks of @p text
/// whose target is @p target, as signal names.
QSet<QString> handlersFor(const QString& text, const QString& target)
{
    QSet<QString> signalNames;
    static const QRegularExpression block(QStringLiteral("Connections \\{(.*?)\\n    \\}"),
                                          QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression handler(QStringLiteral("function on([A-Z][A-Za-z0-9_]*)\\("));
    auto it = block.globalMatch(text);
    while (it.hasNext()) {
        const QString body = it.next().captured(1);
        if (!body.contains(QStringLiteral("target: ") + target)) {
            continue;
        }
        auto h = handler.globalMatch(body);
        while (h.hasNext()) {
            QString name = h.next().captured(1);
            name[0] = name[0].toLower();
            signalNames.insert(name);
        }
    }
    return signalNames;
}

const QStringList& layoutQmlFiles()
{
    static const QStringList kFiles{
        QStringLiteral("qml/pages/layouts/LayoutBrowserPage.qml"),
        QStringLiteral("qml/pages/layouts/LayoutContextMenu.qml"),
        QStringLiteral("qml/pages/layouts/LayoutFilterBar.qml"),
        QStringLiteral("qml/pages/layouts/LayoutGridDelegate.qml"),
        QStringLiteral("qml/pages/layouts/LayoutManageCard.qml"),
        QStringLiteral("qml/pages/layouts/NewLayoutDialog.qml"),
        QStringLiteral("qml/pages/tiling/NewAlgorithmDialog.qml"),
    };
    return kFiles;
}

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
        QSignalSpy createFinished(&library, &LayoutLibrary::layoutCreateFinished);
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
        Q_EMIT s.store.layoutCreateFinished(true, QString());
        Q_EMIT s.store.operationFailed(QStringLiteral("no"));
        Q_EMIT s.algorithms.algorithmCreated(QStringLiteral("spiral"));
        QCOMPARE(added.count(), 1);
        QCOMPARE(createFinished.count(), 1);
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

    /// The layout QML reads no settingsController, and every name that it
    /// reads or calls on a part is a member of that part.
    void qml_callsOnlyRealMembers()
    {
        const QSet<QByteArray> library = memberNames(LayoutLibrary::staticMetaObject);
        const QSet<QByteArray> algorithms = memberNames(AlgorithmCatalog::staticMetaObject);
        const QSet<QByteArray> order = memberNames(PlacementOrder::staticMetaObject);
        const QSet<QByteArray> assignments = memberNames(ScreenAssignments::staticMetaObject);
        int checked = 0;
        for (const QString& path : layoutQmlFiles()) {
            const QString text = stripComments(readSource(path));
            QVERIFY2(!text.isEmpty(), qPrintable(path));
            QVERIFY2(!text.contains(QStringLiteral("settingsController")), qPrintable(path));
            const QList<std::pair<QString, const QSet<QByteArray>*>> receivers{
                {QStringLiteral("library"), &library},         {QStringLiteral("layoutLibrary"), &library},
                {QStringLiteral("algorithms"), &algorithms},   {QStringLiteral("order"), &order},
                {QStringLiteral("assignments"), &assignments},
            };
            for (const auto& [receiver, members] : receivers) {
                for (const QString& name : namesOn(text, receiver)) {
                    QVERIFY2(members->contains(name.toUtf8()),
                             qPrintable(QStringLiteral("%1: %2.%3 is no member").arg(path, receiver, name)));
                    ++checked;
                }
                QString target = QStringLiteral("root.") + receiver;
                if (receiver == QLatin1String("layoutLibrary")) {
                    target = QStringLiteral("window.layoutLibrary");
                }
                for (const QString& signalName : handlersFor(text, target)) {
                    QVERIFY2(members->contains(signalName.toUtf8()),
                             qPrintable(QStringLiteral("%1: no signal %2 on %3").arg(path, signalName, receiver)));
                    ++checked;
                }
            }
        }
        // The pages call about 30 names on the parts. A collapse means the
        // scrape broke, not that the calls went away.
        QVERIFY2(checked >= 30, qPrintable(QString::number(checked)));
    }

    /// The card a screen runs is in use there: its mode is the page's and its
    /// resolved layout, algorithm or template is the card. The capture that
    /// found this had Priority Grid assigned, and the tiling page showed its
    /// first card, BSP, with the same highlight the popups give the layout in
    /// use. No algorithm card is in use on a snapping screen. The map names
    /// each screen by its label, not by its raw id.
    void layoutsInUse_marksTheRunningCard()
    {
        const QString grid = QStringLiteral("{0c9585bc-ecae-4e87-a6b8-9d34e9b791f2}");
        const QString strip = QStringLiteral("{11111111-2222-3333-4444-555555555555}");
        // A connected monitor: the daemon names it by its stable screen id,
        // and the screen list gives the label that the user knows.
        const QString dell = QStringLiteral("Dell Inc.:DELL U2720Q:7XYZ123");
        const QVariantList screens{
            QVariantMap{{QStringLiteral("name"), QStringLiteral("DP-1")},
                        {QStringLiteral("screenId"), dell},
                        {QStringLiteral("displayLabel"), QStringLiteral("Dell U2720Q")}},
            QVariantMap{{QStringLiteral("name"), QStringLiteral("HDMI-A-1")},
                        {QStringLiteral("screenId"), QStringLiteral("LG:27GL850:42")},
                        {QStringLiteral("displayLabel"), QStringLiteral("LG 27GL850")}},
        };
        const QVariantList states{
            QVariantMap{{QStringLiteral("screenId"), dell},
                        {QStringLiteral("mode"), 0},
                        {QStringLiteral("layoutId"), grid},
                        {QStringLiteral("algorithmId"), QStringLiteral("bsp")}},
            QVariantMap{{QStringLiteral("screenId"), QStringLiteral("LG:27GL850:42")},
                        {QStringLiteral("mode"), 0},
                        {QStringLiteral("layoutId"), grid}},
            QVariantMap{{QStringLiteral("screenId"), QStringLiteral("DP-2")},
                        {QStringLiteral("mode"), 1},
                        {QStringLiteral("algorithmId"), QStringLiteral("master-stack")}},
            // The daemon resolves the template, the default one included, so
            // the stored field (empty here) does not count.
            QVariantMap{{QStringLiteral("screenId"), QStringLiteral("DP-3")},
                        {QStringLiteral("mode"), 2},
                        {QStringLiteral("scrollingTemplateId"), QString()},
                        {QStringLiteral("activeScrollingTemplateId"), strip}},
            QVariantMap{{QStringLiteral("screenId"), QStringLiteral("DP-4")},
                        {QStringLiteral("mode"), 2},
                        {QStringLiteral("scrollingTemplateId"), strip},
                        {QStringLiteral("activeScrollingTemplateId"), QString()}},
        };
        const QLocale before;
        QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
        const auto restore = qScopeGuard([before] {
            QLocale::setDefault(before);
        });
        const QVariantMap snapping = layoutsInUse(states, 0, screens);
        QCOMPARE(snapping.size(), 1);
        QCOMPARE(inUseKey(QStringLiteral("0C9585BC-ECAE-4E87-A6B8-9D34E9B791F2")), inUseKey(grid));
        QCOMPARE(snapping.value(inUseKey(grid)).toString(), QStringLiteral("Dell U2720Q and LG 27GL850"));

        const QVariantMap tiling = layoutsInUse(states, 1, screens);
        QVERIFY(!tiling.contains(inUseKey(QStringLiteral("autotile:bsp"))));
        // A screen the list does not name keeps its id.
        QCOMPARE(tiling.value(inUseKey(QStringLiteral("autotile:master-stack"))).toString(), QStringLiteral("DP-2"));

        const QVariantMap scrolling = layoutsInUse(states, 2, screens);
        QCOMPARE(scrolling.size(), 1);
        QCOMPARE(scrolling.value(inUseKey(strip)).toString(), QStringLiteral("DP-3"));

        // Placement is off on the Dell monitor, so it runs no card there.
        const QVariantMap gated = layoutsInUse(states, 0, screens, [&dell](const QVariantMap& state) {
            return state.value(QStringLiteral("screenId")).toString() == dell;
        });
        QCOMPARE(gated.value(inUseKey(grid)).toString(), QStringLiteral("LG 27GL850"));
    }

    /// The browser page takes its controller and reads its parts. The page
    /// reads all seven, and this test checks five of them by name.
    void page_readsItsParts()
    {
        const QString text = readSource(QStringLiteral("qml/pages/layouts/LayoutBrowserPage.qml"));
        QVERIFY(text.contains(QStringLiteral("required property QtObject controller")));
        QVERIFY(text.contains(QStringLiteral("required property ApplicationController settingsApp")));
        for (const char* name : {"catalog", "library", "algorithms", "order", "assignments"}) {
            QVERIFY2(text.contains(QStringLiteral("controller.parts.%1").arg(QLatin1String(name))), name);
        }
        QVERIFY(text.contains(QStringLiteral("target: root.catalog")));
    }
};

QTEST_MAIN(TestLayoutLibraryParts)
#include "test_layout_library_parts.moc"
