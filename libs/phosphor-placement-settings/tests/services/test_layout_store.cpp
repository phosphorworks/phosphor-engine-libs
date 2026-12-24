// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_layout_store.cpp
 * @brief LayoutStore owns the layout list that every page reads.
 *
 * The transitions of the list are plain functions over LayoutList, so the
 * first cases pin them with no daemon: the local view is withheld while a
 * daemon read is in flight, the last failed read adopts it, and a successful
 * read hands out the pending selection. The sort and the ActiveLayout match
 * options are pinned the same way. The last cases drive the store against a
 * real in-process registry in an isolated data directory.
 */

#include <QFile>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTest>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "helpers/TestHost.h"
#include "placementi18n.h"
#include "services/layoutstore.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

QVariantMap row(const QString& id, const QString& name, bool autotile = false)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("displayName"), name},
            {QStringLiteral("isAutotile"), autotile}};
}

const QVariantList kLocal{row(QStringLiteral("a"), QStringLiteral("A"))};
const QVariantList kEnriched{QVariantMap{{QStringLiteral("id"), QStringLiteral("a")},
                                         {QStringLiteral("displayName"), QStringLiteral("A")},
                                         {QStringLiteral("hasSystemOrigin"), true}}};

/// The in-process registry, its source bundle and the template store, as
/// The composition root builds them.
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

bool containsId(const QVariantList& list, const QString& id)
{
    for (const QVariant& v : list) {
        if (v.toMap().value(QStringLiteral("id")).toString() == id) {
            return true;
        }
    }
    return false;
}

} // namespace

class TestLayoutStore : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// With no read in flight a local view is published, an equal one is
    /// not, and a wipe to zero layouts is.
    void list_localViewPublishesOnAChange()
    {
        LayoutList list;
        QVERIFY(adoptLocalLayouts(list, kLocal));
        QCOMPARE(list.layouts, kLocal);
        QVERIFY(!adoptLocalLayouts(list, kLocal));
        QVERIFY(adoptLocalLayouts(list, {}));
        QVERIFY(list.layouts.isEmpty());
    }

    /// While a read is in flight the local view is withheld, and the list
    /// keeps its enrichment.
    void list_localViewIsWithheldDuringARead()
    {
        LayoutList list;
        list.layouts = kEnriched;
        beginDaemonRead(list);
        QVERIFY(!adoptLocalLayouts(list, kLocal));
        QCOMPARE(list.layouts, kEnriched);
        QVERIFY(list.withheldLocal.has_value());
        QCOMPARE(*list.withheldLocal, kLocal);
        // A new read drops the view that the one before held back.
        beginDaemonRead(list);
        QVERIFY(!list.withheldLocal.has_value());
        QCOMPARE(list.pendingDaemonReads, 2);
    }

    /// A failed read with a newer one in flight changes nothing.
    void list_errorWithANewerReadChangesNothing()
    {
        LayoutList list;
        list.layouts = kEnriched;
        beginDaemonRead(list);
        beginDaemonRead(list);
        adoptLocalLayouts(list, kLocal);
        list.pendingSelectId = QStringLiteral("new");
        const DaemonReplyOutcome outcome = adoptDaemonReply(list, std::nullopt);
        QVERIFY(!outcome.layoutsChanged);
        QVERIFY(outcome.selectId.isEmpty());
        QCOMPARE(list.layouts, kEnriched);
        QVERIFY(list.withheldLocal.has_value());
        QCOMPARE(list.pendingSelectId, QStringLiteral("new"));
        QCOMPARE(list.pendingDaemonReads, 1);
    }

    /// The last failed read adopts the withheld view, drops the selection and
    /// announces the list even when the view did not change it.
    void list_lastErrorAdoptsTheWithheldView()
    {
        LayoutList list;
        list.layouts = kEnriched;
        beginDaemonRead(list);
        adoptLocalLayouts(list, kLocal);
        list.pendingSelectId = QStringLiteral("new");
        DaemonReplyOutcome outcome = adoptDaemonReply(list, std::nullopt);
        QVERIFY(outcome.layoutsChanged);
        QVERIFY(outcome.selectId.isEmpty());
        QCOMPARE(list.layouts, kLocal);
        QVERIFY(!list.withheldLocal.has_value());
        QVERIFY(list.pendingSelectId.isEmpty());

        beginDaemonRead(list);
        outcome = adoptDaemonReply(list, std::nullopt);
        QVERIFY(outcome.layoutsChanged);
        QCOMPARE(list.layouts, kLocal);
    }

    /// A successful read replaces the list, drops the withheld view and hands
    /// out the selection, which it does even when the list did not change.
    void list_successHandsOutTheSelection()
    {
        LayoutList list;
        list.layouts = kLocal;
        beginDaemonRead(list);
        adoptLocalLayouts(list, kLocal);
        list.pendingSelectId = QStringLiteral("new");
        DaemonReplyOutcome outcome = adoptDaemonReply(list, kEnriched);
        QVERIFY(outcome.layoutsChanged);
        QCOMPARE(outcome.selectId, QStringLiteral("new"));
        QCOMPARE(list.layouts, kEnriched);
        QVERIFY(!list.withheldLocal.has_value());
        QVERIFY(list.pendingSelectId.isEmpty());

        beginDaemonRead(list);
        list.pendingSelectId = QStringLiteral("again");
        outcome = adoptDaemonReply(list, kEnriched);
        QVERIFY(!outcome.layoutsChanged);
        QCOMPARE(outcome.selectId, QStringLiteral("again"));
    }

    /// A stray reply cannot take the count below zero and open the gate
    /// while a read is in flight.
    void list_strayReplyKeepsTheCountAtZero()
    {
        LayoutList list;
        adoptDaemonReply(list, kEnriched);
        QCOMPARE(list.pendingDaemonReads, 0);
        beginDaemonRead(list);
        QCOMPARE(list.pendingDaemonReads, 1);
        QVERIFY(!adoptLocalLayouts(list, kLocal));
    }

    /// Tiling algorithms sort last, and the rest by name with no regard to
    /// case.
    void sort_autotileLastThenByName()
    {
        QVariantList list{row(QStringLiteral("t"), QStringLiteral("bsp"), true),
                          row(QStringLiteral("b"), QStringLiteral("beta")),
                          row(QStringLiteral("a"), QStringLiteral("Alpha"))};
        sortMergedLayoutList(list);
        QCOMPARE(list.at(0).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("a"));
        QCOMPARE(list.at(1).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("b"));
        QCOMPARE(list.at(2).toMap().value(QStringLiteral("id")).toString(), QStringLiteral("t"));
    }

    /// The bare "scrolling:" sentinel leads, a template row gets its wire id
    /// and label, and every other row passes through.
    void matchOptions_sentinelFirstAndTemplatesRewritten()
    {
        const QString uuid = QStringLiteral("{11111111-2222-3333-4444-555555555555}");
        QVariantMap templ = row(uuid, QStringLiteral("Wide"));
        templ.insert(QStringLiteral("isScrollingTemplate"), true);
        const QVariantMap manual = row(QStringLiteral("m"), QStringLiteral("Manual"));
        const QVariantList options = activeLayoutMatchOptions({manual, templ});
        QCOMPARE(options.size(), 3);
        QCOMPARE(options.at(0).toMap().value(QStringLiteral("id")).toString(),
                 QString(PhosphorLayout::LayoutId::ScrollingId));
        QCOMPARE(options.at(1).toMap(), manual);
        const QVariantMap derived = options.at(2).toMap();
        QCOMPARE(derived.value(QStringLiteral("id")).toString(), PhosphorLayout::LayoutId::makeScrollingId(uuid));
        QVERIFY(derived.value(QStringLiteral("displayName")).toString().contains(QStringLiteral("Wide")));
        QVERIFY(!derived.contains(QStringLiteral("isScrollingTemplate")));
    }

    /// A local load publishes the registry's layouts, and the registry
    /// reload is announced before the list.
    void store_localLoadPublishesTheRegistry()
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
        QStringList order;
        connect(&store, &LayoutStore::registryReloaded, this, [&order] {
            order << QStringLiteral("registry");
        });
        connect(&store, &LayoutStore::layoutsChanged, this, [&order] {
            order << QStringLiteral("layouts");
        });
        store.loadLocal();
        QVERIFY(containsId(store.layouts(), id));
        QCOMPARE(order, (QStringList{QStringLiteral("registry"), QStringLiteral("layouts")}));

        // The file the registry loaded the layout from.
        const QString path = store.layoutFilePath(id);
        QVERIFY(!path.isEmpty());
        QVERIFY(QFile::exists(path));
        QVERIFY(store.layoutFilePath(QStringLiteral("not-a-uuid")).isEmpty());
        QVERIFY(!store.hasTemplate(QUuid::createUuid().toString()));

        // A reload with nothing new does not announce the list again.
        order.clear();
        store.loadLocal();
        QCOMPARE(order, (QStringList{QStringLiteral("registry")}));
    }

    /// A file import from a path that the sanitizer refuses reports zero
    /// layouts and a message, does not reach the host's source, and selects
    /// nothing.
    void store_layoutImportRefusesAnUnsafePath()
    {
        IsolatedConfigGuard guard;
        Registries r;
        LayoutStore store(r.layouts, r.sources, r.templates);
        QSignalSpy finished(&store, &LayoutStore::layoutImportFinished);
        const QString before = TestHost::lastImportedFile();
        QCOMPARE(
            store.importLayoutsFromFile(TestHost::layoutImportSourceId(), QStringLiteral("../../etc/layouts.json")), 0);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.at(0).at(0).toInt(), 0);
        QVERIFY(!finished.at(0).at(1).toString().isEmpty());
        QCOMPARE(TestHost::lastImportedFile(), before);
    }

    /// A file import of a path that is not a regular file, or of a file
    /// larger than 1 MiB, reports zero layouts and a message, and does not
    /// reach the host's source.
    void store_layoutImportRefusesAnIrregularOrHugeFile()
    {
        IsolatedConfigGuard guard;
        Registries r;
        LayoutStore store(r.layouts, r.sources, r.templates);
        QSignalSpy finished(&store, &LayoutStore::layoutImportFinished);
        const QString before = TestHost::lastImportedFile();

        QCOMPARE(store.importLayoutsFromFile(TestHost::layoutImportSourceId(), guard.dataPath()), 0);
        const QString huge = guard.dataPath() + QStringLiteral("/huge.json");
        QFile file(huge);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(1024 * 1024 + 1));
        file.close();
        QCOMPARE(store.importLayoutsFromFile(TestHost::layoutImportSourceId(), huge), 0);

        QCOMPARE(finished.count(), 2);
        // Both reach the check of the file, not the check of the path.
        for (const QList<QVariant>& args : std::as_const(finished)) {
            QCOMPARE(args.at(1).toString(), PlacementI18n::tr("That file is not a layout file that can be imported."));
        }
        QCOMPARE(TestHost::lastImportedFile(), before);
    }

    /// The host's sources are listed with their labels, and an import goes
    /// to the source that it names and reports what the source reported.
    void store_layoutImportGoesToTheHostSource()
    {
        IsolatedConfigGuard guard;
        Registries r;
        LayoutStore store(r.layouts, r.sources, r.templates);
        const QVariantList sources = store.layoutImportSources();
        QCOMPARE(sources.size(), 1);
        const QVariantMap source = sources.first().toMap();
        QCOMPARE(source.value(QStringLiteral("id")).toString(), TestHost::layoutImportSourceId());
        QVERIFY(!source.value(QStringLiteral("importLabel")).toString().isEmpty());
        QVERIFY(!source.value(QStringLiteral("fileLabel")).toString().isEmpty());
        QCOMPARE(source.value(QStringLiteral("fileNameFilters")).toStringList().size(), 1);

        TestHost::setLayoutImportConfigAvailable(false);
        QVERIFY(!store.layoutImportConfigAvailable(TestHost::layoutImportSourceId()));
        TestHost::setLayoutImportConfigAvailable(true);
        QVERIFY(store.layoutImportConfigAvailable(TestHost::layoutImportSourceId()));
        QVERIFY(!store.layoutImportConfigAvailable(QStringLiteral("no-such-source")));

        QSignalSpy finished(&store, &LayoutStore::layoutImportFinished);
        QCOMPARE(store.importLayoutsFromConfig(TestHost::layoutImportSourceId()), TestHost::configImportCount());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finished.at(0).at(0).toInt(), TestHost::configImportCount());

        const QString file = guard.dataPath() + QStringLiteral("/layouts.json");
        {
            QFile layouts(file);
            QVERIFY(layouts.open(QIODevice::WriteOnly));
            layouts.write("{}");
        }
        QCOMPARE(store.importLayoutsFromFile(TestHost::layoutImportSourceId(), file), 1);
        QCOMPARE(TestHost::lastImportedFile(), file);
        QCOMPARE(finished.count(), 2);

        // An unknown source refuses with a message.
        QCOMPARE(store.importLayoutsFromConfig(QStringLiteral("no-such-source")), 0);
        QCOMPARE(finished.count(), 3);
        QCOMPARE(finished.at(2).at(0).toInt(), 0);
        QVERIFY(!finished.at(2).at(1).toString().isEmpty());
    }

    /// Layout flag edits (hidden, autoAssign, aspectRatioClass) persist
    /// directly through LayoutRegistry without needing a running daemon, keep
    /// all enriched fields intact across rows, and emit layoutsChanged once per
    /// mutation.
    void flags_persistDirectlyWithoutDaemon()
    {
        IsolatedConfigGuard guard;
        Registries reg;
        reg.layouts.setLiveReload(false);

        auto makeLayout = [](const QString& name) {
            auto* layout = new PhosphorZones::Layout(name);
            auto* zone = new PhosphorZones::Zone(layout);
            zone->setZoneNumber(1);
            zone->setRelativeGeometry(QRectF(0.0, 0.0, 1.0, 1.0));
            layout->addZone(zone);
            return layout;
        };

        class StubAlgorithm final : public PhosphorTiles::TilingAlgorithm
        {
        public:
            explicit StubAlgorithm(QObject* parent = nullptr)
                : PhosphorTiles::TilingAlgorithm(parent)
            {
            }
            QString name() const override
            {
                return QStringLiteral("BSP");
            }
            QString description() const override
            {
                return QStringLiteral("Stub");
            }
            QVector<QRect> calculateZones(const PhosphorTiles::TilingParams& /*params*/) const override
            {
                return {};
            }
        };
        QVERIFY(reg.algorithms.registerAlgorithm(QStringLiteral("bsp"), new StubAlgorithm(&reg.algorithms)));

        auto* layout = makeLayout(QStringLiteral("FlagTest"));
        auto* sibling = makeLayout(QStringLiteral("SiblingLayout"));
        const QString id = layout->id().toString();
        const QString siblingId = sibling->id().toString();
        reg.layouts.addLayout(layout);
        reg.layouts.addLayout(sibling);
        QVERIFY(reg.layouts.setLayoutHidden(sibling->id(), true));

        LayoutStore store(reg.layouts, reg.sources, reg.templates);
        store.loadLocal();

        const auto rowForId = [&store](const QString& targetId) -> QVariantMap {
            for (const QVariant& item : store.layouts()) {
                const QVariantMap m = item.toMap();
                if (m.value(QStringLiteral("id")).toString() == targetId) {
                    return m;
                }
            }
            return {};
        };

        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        QSignalSpy changed(&store, &LayoutStore::layoutsChanged);

        store.setLayoutHidden(id, true);
        QCOMPARE(changed.count(), 1);
        store.setLayoutAutoAssign(id, true);
        QCOMPARE(changed.count(), 2);
        store.setLayoutAspectRatio(id, 2); // Ultrawide
        QCOMPARE(changed.count(), 3);
        store.setLayoutHidden(QStringLiteral("autotile:bsp"), true);
        QCOMPARE(changed.count(), 4);
        // Repeating an identical mutation emits no redundant signal.
        store.setLayoutHidden(id, true);
        QCOMPARE(changed.count(), 4);
        QCOMPARE(failed.count(), 0);

        // Verify store.layouts() preserves BOTH hiddenFromSelector and
        // autoAssign together on the mutated row, plus sibling & autotile rows.
        const QVariantMap mainRow = rowForId(id);
        QCOMPARE(mainRow.value(QStringLiteral("hiddenFromSelector")).toBool(), true);
        QCOMPARE(mainRow.value(QStringLiteral("autoAssign")).toBool(), true);
        QCOMPARE(mainRow.value(QStringLiteral("aspectRatioClass")).toString(), QStringLiteral("ultrawide"));

        const QVariantMap siblingRow = rowForId(siblingId);
        QCOMPARE(siblingRow.value(QStringLiteral("hiddenFromSelector")).toBool(), true);

        const QVariantMap bspRow = rowForId(QStringLiteral("autotile:bsp"));
        QCOMPARE(bspRow.value(QStringLiteral("hiddenFromSelector")).toBool(), true);

        // Reload in a fresh registry to verify disk persistence.
        PhosphorRules::RuleStore verifyRules(ConfigDefaults::rulesFilePath());
        PhosphorZones::LayoutRegistry verifyReg(&verifyRules, ConfigDefaults::layoutsSubdir());
        verifyReg.setLiveReload(false);
        verifyReg.loadLayouts();
        PhosphorZones::Layout* reloaded = verifyReg.layoutById(QUuid::fromString(id));
        QVERIFY(reloaded != nullptr);
        QVERIFY(reloaded->hiddenFromSelector());
        QVERIFY(reloaded->autoAssign());
        QCOMPARE(static_cast<int>(reloaded->aspectRatioClass()), 2);
        QVERIFY(verifyReg.loadAutotileOverrides(QStringLiteral("bsp"))
                    .value(QStringLiteral("hiddenFromSelector"))
                    .toBool());
    }
};

QTEST_MAIN(TestLayoutStore)
#include "test_layout_store.moc"
