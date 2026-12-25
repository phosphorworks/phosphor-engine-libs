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

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTest>
#include <QThread>
#include <QTimer>

#include "placementsettingsnamespace.h"
#include "helpers/IsolatedConfigGuard.h"
#include "helpers/TestHost.h"
#include "placementi18n.h"
#include "services/layoutstore.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorPlacementDBus/LayoutAdaptor.h>
#include <PhosphorProtocol/ClientHelpers.h>
#include <PhosphorProtocol/ServiceConstants.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>

#include <utility>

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

/// Hosts a real LayoutService and LayoutAdaptor on its own D-Bus connection.
/// Synchronous DaemonDBus::callDaemon() calls from the main thread exercise
/// live wire method names without blocking the server event loop.
class InProcessLayoutDaemon
{
public:
    InProcessLayoutDaemon(const QString& connectionName, const QString& rulesPath, const QString& layoutsDir,
                          const QString& templatesSubdir)
        : m_connectionName(connectionName)
        , m_rules(rulesPath)
        , m_templates(templatesSubdir)
        , m_registry(&m_rules, ConfigDefaults::layoutsSubdir())
        , m_service(&m_registry)
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(m_sources, &m_registry, &m_algorithms, &m_templates);
        m_service.setLayoutSource(m_sources.composite());
        m_templates.setLiveReload(false);
        m_templates.loadTemplates();
        m_registry.setLayoutDirectory(layoutsDir);
        m_registry.setLiveReload(false);
        m_registry.setScrollingTemplateStore(&m_templates);
        m_registry.loadLayouts();
        new PhosphorPlacementDBus::LayoutAdaptor(&m_service, &m_host);

        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_connectionName);
        m_registered = bus.isConnected()
            && bus.registerObject(QString(PhosphorProtocol::Service::ObjectPath), &m_host,
                                  QDBusConnection::ExportAdaptors)
            && bus.registerService(QString(PhosphorProtocol::Service::Name));
    }

    ~InProcessLayoutDaemon()
    {
        if (!m_connectionName.isEmpty()) {
            {
                QDBusConnection bus(m_connectionName);
                bus.unregisterService(QString(PhosphorProtocol::Service::Name));
                bus.unregisterObject(QString(PhosphorProtocol::Service::ObjectPath));
            }
            QDBusConnection::disconnectFromBus(m_connectionName);
        }
    }

    bool isRegistered() const
    {
        return m_registered;
    }

    QObject& host()
    {
        return m_host;
    }

private:
    QString m_connectionName;
    PhosphorRules::RuleStore m_rules;
    PhosphorZones::ScrollingTemplateStore m_templates;
    PhosphorZones::LayoutRegistry m_registry;
    PhosphorTiles::AlgorithmRegistry m_algorithms{nullptr};
    PhosphorLayout::LayoutSourceBundle m_sources;
    PhosphorEngineRuntime::LayoutService m_service;
    QObject m_host;
    bool m_registered = false;
};

/// Takes the changes that the engine makes itself.
class PropertyChanges final : public QObject
{
    Q_OBJECT

public:
    QStringList seen;
    int lists = 0;

    bool listen()
    {
        const bool hearsLists = QDBusConnection::sessionBus().connect(
            QString(PhosphorProtocol::Service::Name), QString(PhosphorProtocol::Service::ObjectPath),
            QString(PhosphorProtocol::Service::Interface::LayoutRegistry), QStringLiteral("layoutListChanged"), this,
            SLOT(takeList()));
        return hearsLists
            && QDBusConnection::sessionBus().connect(
                QString(PhosphorProtocol::Service::Name), QString(PhosphorProtocol::Service::ObjectPath),
                QString(PhosphorProtocol::Service::Interface::LayoutRegistry), QStringLiteral("layoutPropertyChanged"),
                this, SLOT(take(QString, QString, QDBusVariant)));
    }

private Q_SLOTS:
    void take(const QString& layoutId, const QString& property, const QDBusVariant& value)
    {
        seen.append(layoutId + QLatin1Char(' ') + property + QLatin1Char('=') + value.variant().toString());
    }
    void takeList()
    {
        ++lists;
    }
};

PhosphorZones::Layout* oneZone(const QString& name)
{
    auto* const layout = new PhosphorZones::Layout(name);
    auto* const zone = new PhosphorZones::Zone(layout);
    zone->setZoneNumber(1);
    zone->setRelativeGeometry(QRectF(0.0, 0.0, 1.0, 1.0));
    layout->addZone(zone);
    return layout;
}

/// The layout as the engine has it.
QJsonObject engineLayout(const QString& id)
{
    const QDBusMessage reply = PhosphorProtocol::ClientHelpers::syncCall(
        QString(PhosphorProtocol::Service::Interface::LayoutRegistry), QStringLiteral("getLayout"), {id});
    return QJsonDocument::fromJson(reply.arguments().value(0).toString().toUtf8()).object();
}

class LayoutDaemonThread final : public QThread
{
public:
    LayoutDaemonThread(QString connectionName, QString rulesPath, QString layoutsDir, QString templatesSubdir)
        : m_connectionName(std::move(connectionName))
        , m_rulesPath(std::move(rulesPath))
        , m_layoutsDir(std::move(layoutsDir))
        , m_templatesSubdir(std::move(templatesSubdir))
    {
    }

    ~LayoutDaemonThread() override
    {
        stopAndWait();
    }

    bool startAndWaitReady()
    {
        start();
        m_ready.acquire();
        return m_registered;
    }

    void stopAndWait()
    {
        if (isRunning()) {
            quit();
            wait();
        }
    }

protected:
    void run() override
    {
        InProcessLayoutDaemon daemon(m_connectionName, m_rulesPath, m_layoutsDir, m_templatesSubdir);
        m_registered = daemon.isRegistered();
        QTimer::singleShot(0, &daemon.host(), [this]() {
            m_ready.release();
        });
        exec();
    }

private:
    QString m_connectionName;
    QString m_rulesPath;
    QString m_layoutsDir;
    QString m_templatesSubdir;
    QSemaphore m_ready;
    bool m_registered = false;
};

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

    /// Without a daemon, layout flag edits (hidden, autoAssign,
    /// aspectRatioClass) persist through the LayoutRegistry of this program, keep
    /// all enriched fields intact across rows, and emit layoutsChanged once per
    /// mutation.
    void flags_persistDirectlyWithoutDaemon()
    {
        IsolatedConfigGuard guard;
        Registries reg;
        reg.layouts.setLiveReload(false);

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

        auto* layout = oneZone(QStringLiteral("FlagTest"));
        auto* sibling = oneZone(QStringLiteral("SiblingLayout"));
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

        // No daemon is on the bus, so the store writes the file and says so.
        QSignalSpy written(&store, &LayoutStore::filesWritten);
        store.setLayoutHidden(id, true);
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(written.count(), 1);
        store.setLayoutAutoAssign(id, true);
        QTRY_COMPARE(changed.count(), 2);
        store.setLayoutAspectRatio(id, 2); // Ultrawide
        QTRY_COMPARE(changed.count(), 3);
        store.setLayoutHidden(QStringLiteral("autotile:bsp"), true);
        QTRY_COMPARE(changed.count(), 4);
        // Repeating an identical mutation emits no redundant signal.
        store.setLayoutHidden(id, true);
        // The answer to a refused change comes after the one before it.
        store.setLayoutAutoAssign(QStringLiteral("no-such-layout"), true);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(changed.count(), 4);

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

    /// The engine does not watch its files, and each change applies there at
    /// once, because the engine makes it.
    void flags_applyInAnEngineThatDoesNotReload()
    {
        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));
        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.layouts.setLayoutDirectory(layoutsDir);
        auto* const layout = oneZone(QStringLiteral("Mine"));
        const QString id = layout->id().toString();
        reg.layouts.addLayout(layout);
        auto* const other = oneZone(QStringLiteral("Other"));
        const QUuid otherId = other->id();
        reg.layouts.addLayout(other);

        LayoutDaemonThread daemon(QStringLiteral("test-layout-flags-daemon"), ConfigDefaults::rulesFilePath(),
                                  layoutsDir, ConfigDefaults::scrollingTemplatesSubdir());
        QVERIFY(daemon.startAndWaitReady());
        QCOMPARE(engineLayout(id).value(QLatin1String("name")).toString(), QStringLiteral("Mine"));
        // The start of the engine sends the list once, within 200 ms.
        QTest::qWait(400);
        PropertyChanges changes;
        QVERIFY(changes.listen());

        LayoutStore store(reg.layouts, reg.sources, reg.templates);
        store.loadLocal();
        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        const auto isHiddenInRow = [&store, &id] {
            for (const QVariant& item : store.layouts()) {
                const QVariantMap row = item.toMap();
                if (row.value(QStringLiteral("id")).toString() == id) {
                    return row.value(QStringLiteral("hiddenFromSelector")).toBool();
                }
            }
            return false;
        };
        store.setLayoutHidden(id, true);
        // A second click sends the opposite of the row, so the row does not wait for the answer.
        QVERIFY(isHiddenInRow());
        store.setLayoutAutoAssign(id, true);
        store.setLayoutAspectRatio(id, 2); // Ultrawide
        const QStringList manual{id + QStringLiteral(" hidden=true"), id + QStringLiteral(" autoAssign=true"),
                                 id + QStringLiteral(" aspectRatioClass=2")};
        QTRY_COMPARE(changes.seen, manual);
        // The list is the same. Its signal would come within 200 ms.
        QTest::qWait(400);
        QCOMPARE(changes.lists, 0);
        QVERIFY(isHiddenInRow());
        store.setLayoutHidden(QStringLiteral("autotile:bsp"), true);
        QTRY_COMPARE(changes.seen, manual + QStringList{QStringLiteral("autotile:bsp hidden=true")});
        const QJsonObject changed = engineLayout(id);
        QVERIFY(changed.value(QLatin1String("hiddenFromSelector")).toBool());
        QVERIFY(changed.value(QLatin1String("autoAssign")).toBool());
        QCOMPARE(changed.value(QLatin1String("aspectRatioClass")).toString(), QStringLiteral("ultrawide"));
        QCOMPARE(failed.count(), 0);

        // A change during a read of the list makes the page read again.
        QSignalSpy reads(&store, &LayoutStore::registryReloaded);
        connect(
            &store, &LayoutStore::registryReloaded, &store,
            [&store, &id] {
                store.setLayoutAutoAssign(id, true);
            },
            Qt::SingleShotConnection);
        store.scheduleLoad();
        QTRY_COMPARE(reads.count(), 2);
        QTest::qWait(400);
        QCOMPARE(reads.count(), 2);
        QVERIFY(isHiddenInRow());

        // The engine finds a change of another program when it saves, so the whole list is new.
        const int listsBefore = changes.lists;
        QVERIFY(reg.layouts.setLayoutAutoAssign(otherId, true));
        store.setLayoutAutoAssign(id, false);
        QTRY_VERIFY(changes.lists > listsBefore);
        QVERIFY(engineLayout(otherId.toString()).value(QLatin1String("autoAssign")).toBool());
        QTRY_COMPARE(changes.seen.size(), 5);

        // The engine cannot write its file, and the page tells the user.
        QVERIFY(QDir().mkpath(QFileInfo(ConfigDefaults::rulesFilePath()).absolutePath()
                              + QStringLiteral("/layout-settings.json.lock/busy")));
        store.setLayoutHidden(id, false);
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 20000);
        QVERIFY(engineLayout(id).value(QLatin1String("hiddenFromSelector")).toBool());
        QCOMPARE(changes.seen.size(), 5);
        QTRY_VERIFY(isHiddenInRow());
    }

    /// A list signal that already waits still goes out, and a change of one
    /// value adds none.
    void flags_keepAListSignalThatWaits()
    {
        IsolatedConfigGuard guard;
        Registries reg;
        reg.layouts.setLiveReload(false);
        auto* const layout = oneZone(QStringLiteral("Mine"));
        const QString id = layout->id().toString();
        reg.layouts.addLayout(layout);
        PhosphorEngineRuntime::LayoutService service(&reg.layouts);
        QSignalSpy lists(&service, &PhosphorEngineRuntime::LayoutService::layoutListChanged);
        QSignalSpy properties(&service, &PhosphorEngineRuntime::LayoutService::layoutPropertyChanged);
        service.setLayoutSource(reg.sources.composite());
        QVERIFY(service.setLayoutHidden(id, true));
        QCOMPARE(lists.count(), 0);
        QTRY_COMPARE(lists.count(), 1);
        QVERIFY(service.setLayoutHidden(id, false));
        QVERIFY(service.setLayoutAutoAssign(id, true));
        QVERIFY(service.setLayoutAspectRatioClass(id, 2));
        QTest::qWait(400);
        QCOMPARE(lists.count(), 1);
        QCOMPARE(properties.count(), 4);
    }

    /// A read that began before a change has the old value.
    void list_aReadBeforeAChangeIsNotAdopted()
    {
        LayoutList list;
        list.layouts = kEnriched;
        list.pendingSelectId = QStringLiteral("a");
        beginDaemonRead(list);
        beginDaemonRead(list);
        list.staleDaemonReads = list.pendingDaemonReads;
        DaemonReplyOutcome outcome = adoptDaemonReply(list, kLocal);
        QVERIFY(!outcome.readAgain); // the next one is still under way
        outcome = adoptDaemonReply(list, kLocal);
        QVERIFY(outcome.readAgain);
        QVERIFY(!outcome.layoutsChanged);
        QCOMPARE(list.layouts, kEnriched);
        QCOMPARE(list.pendingSelectId, QStringLiteral("a"));
        // An error of an old read shows no old value either.
        beginDaemonRead(list);
        QVERIFY(!adoptLocalLayouts(list, kLocal));
        list.staleDaemonReads = list.pendingDaemonReads;
        outcome = adoptDaemonReply(list, std::nullopt);
        QVERIFY(outcome.readAgain);
        QCOMPARE(list.layouts, kEnriched);
        QCOMPARE(list.pendingSelectId, QStringLiteral("a"));
        beginDaemonRead(list);
        outcome = adoptDaemonReply(list, kLocal);
        QVERIFY(!outcome.readAgain);
        QCOMPARE(list.layouts, kLocal);
        QCOMPARE(outcome.selectId, QStringLiteral("a"));
    }

    /// A layout whose file cannot be read stays when the save loads the
    /// layouts anew. It still gets its value, and the list is told.
    void flags_tellOfOtherChangesBehindABadFile()
    {
        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));
        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.layouts.setLayoutDirectory(layoutsDir);
        auto* const layout = oneZone(QStringLiteral("Mine"));
        const QUuid id = layout->id();
        reg.layouts.addLayout(layout);
        auto* const other = oneZone(QStringLiteral("Other"));
        const QUuid otherId = other->id();
        reg.layouts.addLayout(other);
        {
            Registries program;
            program.layouts.setLiveReload(false);
            program.layouts.setLayoutDirectory(layoutsDir);
            program.layouts.loadLayouts();
            QVERIFY(program.layouts.setLayoutAutoAssign(otherId, true));
        }
        QFile file(layout->sourcePath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.close();

        PhosphorEngineRuntime::LayoutService service(&reg.layouts);
        QSignalSpy lists(&service, &PhosphorEngineRuntime::LayoutService::layoutListChanged);
        QVERIFY(service.setLayoutHidden(id.toString(), true));
        QCOMPARE(reg.layouts.layoutById(id), layout);
        QVERIFY(layout->hiddenFromSelector());
        QVERIFY(reg.layouts.layoutById(otherId)->autoAssign());
        QCOMPARE(lists.count(), 1);
    }

    /// An engine that answers with an error can still make the change, so the
    /// page writes no file. The row goes back to the saved value.
    void flags_afterAnErrorThePageWritesNothing()
    {
        IsolatedConfigGuard guard;
        Registries reg;
        reg.layouts.setLiveReload(false);
        auto* const layout = oneZone(QStringLiteral("Mine"));
        const QUuid id = layout->id();
        reg.layouts.addLayout(layout);
        LayoutStore store(reg.layouts, reg.sources, reg.templates);
        store.loadLocal();
        const QVariantList saved = store.layouts();
        QVERIFY(containsId(saved, id.toString()));

        // The name has an owner, and the object is not there.
        const QString connection = QStringLiteral("test-layout-flags-no-object");
        QDBusConnection owner = QDBusConnection::connectToBus(QDBusConnection::SessionBus, connection);
        const auto leaveBus = qScopeGuard([&connection] {
            QDBusConnection::disconnectFromBus(connection);
        });
        QVERIFY(owner.registerService(QString(PhosphorProtocol::Service::Name)));
        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        store.setLayoutHidden(id.toString(), true);
        QTRY_COMPARE(failed.count(), 1);
        QTRY_COMPARE(store.layouts(), saved);
        PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
        PhosphorZones::LayoutRegistry onDisk(&rules, ConfigDefaults::layoutsSubdir());
        onDisk.setLiveReload(false);
        onDisk.loadLayouts();
        QVERIFY(onDisk.layoutById(id));
        QVERIFY(!onDisk.layoutById(id)->hiddenFromSelector());
        owner.unregisterService(QString(PhosphorProtocol::Service::Name));
    }

    /// The engine refuses with an answer and not with a D-Bus error, and the page tells the user.
    void layouts_refusalsReachTheUser()
    {
        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));
        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.layouts.setLayoutDirectory(layoutsDir);
        auto* const layout = oneZone(QStringLiteral("Mine"));
        const QString id = layout->id().toString();
        reg.layouts.addLayout(layout);

        LayoutDaemonThread daemon(QStringLiteral("test-layout-refusals-daemon"), ConfigDefaults::rulesFilePath(),
                                  layoutsDir, ConfigDefaults::scrollingTemplatesSubdir());
        QVERIFY(daemon.startAndWaitReady());
        LayoutStore store(reg.layouts, reg.sources, reg.templates);
        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        const QString gone = QUuid::createUuid().toString();
        store.deleteLayout(gone);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), PlacementI18n::tr("Could not delete the layout."));
        store.duplicateLayout(gone);
        QCOMPARE(failed.count(), 2);
        QCOMPARE(failed.at(1).at(0).toString(), PlacementI18n::tr("Could not duplicate the layout."));

        store.duplicateLayout(id);
        store.deleteLayout(id);
        QCOMPARE(failed.count(), 2);
        QVERIFY(engineLayout(id).isEmpty());
    }

    /// Scrolling template CRUD calls saveScrollingTemplate,
    /// duplicateScrollingTemplate, and deleteScrollingTemplate over D-Bus
    /// against the real LayoutAdaptor without falling into UnknownMethod errors.
    void scrollingTemplates_dbusCrudMatchesLayoutAdaptor()
    {
        QVERIFY2(QDBusConnection::sessionBus().isConnected(),
                 "Isolated test session bus must be available for D-Bus CRUD checks");

        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));

        LayoutDaemonThread daemon(QStringLiteral("test-layout-store-daemon"), ConfigDefaults::rulesFilePath(),
                                  layoutsDir, ConfigDefaults::scrollingTemplatesSubdir());
        QVERIFY(daemon.startAndWaitReady());

        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.templates.setLiveReload(false);

        LayoutStore store(reg.layouts, reg.sources, reg.templates);
        QSignalSpy failed(&store, &LayoutStore::operationFailed);

        const int initialCount = reg.templates.count();

        PhosphorZones::ScrollingTemplate templ;
        templ.name = QStringLiteral("Wide Split");
        templ.columns = {{0.6, 0}, {0.4, 1}};
        const QString templatePath = guard.dataPath() + QStringLiteral("/wide-split.json");
        {
            QFile out(templatePath);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write(QJsonDocument(templ.toJson()).toJson(QJsonDocument::Compact));
        }

        store.importTemplate(templatePath);
        QCOMPARE(failed.count(), 0);

        reg.templates.loadTemplates();
        QCOMPARE(reg.templates.count(), initialCount + 1);
        QString savedId;
        for (const PhosphorZones::ScrollingTemplate& item : reg.templates.templates()) {
            if (item.name == QStringLiteral("Wide Split")) {
                savedId = item.id.toString();
                break;
            }
        }
        QVERIFY(!savedId.isEmpty());

        store.duplicateTemplate(savedId);
        QCOMPARE(failed.count(), 0);

        reg.templates.loadTemplates();
        QCOMPARE(reg.templates.count(), initialCount + 2);

        store.deleteTemplate(savedId);
        QCOMPARE(failed.count(), 0);

        reg.templates.loadTemplates();
        QVERIFY(!reg.templates.contains(QUuid::fromString(savedId)));
        QCOMPARE(reg.templates.count(), initialCount + 1);

        // Refusals arrive as valid ReplyMessage answers rather than D-Bus
        // UnknownMethod errors, proving the wire method names match.
        store.deleteTemplate(QUuid::createUuid().toString());
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), PlacementI18n::tr("Could not delete the template."));

        const QString namelessPath = guard.dataPath() + QStringLiteral("/nameless.json");
        {
            QFile out(namelessPath);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write("{}");
        }
        store.importTemplate(namelessPath);
        QCOMPARE(failed.count(), 2);
        QCOMPARE(failed.at(1).at(0).toString(),
                 PlacementI18n::tr("Could not save the template: %1")
                     .arg(PlacementI18n::tr("The daemon refused the template. Check that it has a name.")));

        store.duplicateTemplate(QUuid::createUuid().toString());
        QCOMPARE(failed.count(), 3);
        QCOMPARE(failed.at(2).at(0).toString(), PlacementI18n::tr("Could not duplicate the template."));
    }
};

QTEST_MAIN(TestLayoutStore)
#include "test_layout_store.moc"
