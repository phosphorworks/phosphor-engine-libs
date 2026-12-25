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
 * options are pinned the same way. The remaining cases drive the store against
 * a real in-process registry and an in-process placement IPC router over an
 * isolated QTemporaryDir Unix socket.
 */

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScreen>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include "helpers/IsolatedConfigGuard.h"
#include "helpers/TestHost.h"
#include "placementi18n.h"
#include "placementsettingsnamespace.h"
#include "services/layoutstore.h"
#include "utils/placementipcclient.h"

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/LayoutBundleBuilder.h>
#include <PhosphorEngineRuntime/LayoutService.h>
#include <PhosphorEngineRuntime/Utils.h>
#include <PhosphorIpc/IpcCallContext.h>
#include <PhosphorIpc/IpcPendingReply.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorLayoutApi/AspectRatioClass.h>
#include <PhosphorLayoutApi/LayoutId.h>
#include <PhosphorLayoutApi/LayoutSourceBundle.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/ScreenIdentity.h>
#include <PhosphorTiles/AlgorithmRegistry.h>
#include <PhosphorTiles/TilingAlgorithm.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <list>
#include <memory>
#include <optional>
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
/// the composition root builds them.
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

PhosphorZones::Layout* oneZone(const QString& name)
{
    auto* const layout = new PhosphorZones::Layout(name);
    auto* const zone = new PhosphorZones::Zone(layout);
    zone->setZoneNumber(1);
    zone->setRelativeGeometry(QRectF(0.0, 0.0, 1.0, 1.0));
    layout->addZone(zone);
    return layout;
}

/// Mirror LayoutsTarget::toSummary() so the test exercises LayoutStore's
/// exact reverse-projection on wire summaries.
QJsonObject toIpcSummary(QJsonObject obj)
{
    const bool isTemplate = obj.take(QLatin1StringView("isScrollingTemplate")).toBool();
    const bool isAlgorithm = obj.take(QLatin1StringView("isAutotile")).toBool();
    obj.remove(QLatin1StringView("category"));
    obj.insert(QLatin1StringView("kind"),
               isTemplate        ? QString(PhosphorPlacementIpc::LayoutKind::Template)
                   : isAlgorithm ? QString(PhosphorPlacementIpc::LayoutKind::Algorithm)
                                 : QString(PhosphorPlacementIpc::LayoutKind::Zones));
    obj.insert(QLatin1StringView("name"), obj.take(QLatin1StringView("displayName")));
    obj.insert(QLatin1StringView("hidden"), obj.take(QLatin1StringView("hiddenFromSelector")).toBool());
    obj.insert(QLatin1StringView("aspectRatio"), obj.take(QLatin1StringView("aspectRatioClass")));
    return obj;
}

/// In-process placement IPC target wrapping a real LayoutService on the main
/// thread (LayoutStore is 100% async so no worker thread is needed).
class TestLayoutsIpcTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT

public:
    PhosphorRules::RuleStore rules;
    PhosphorZones::ScrollingTemplateStore templates;
    PhosphorZones::LayoutRegistry registry;
    PhosphorTiles::AlgorithmRegistry algorithms{nullptr};
    PhosphorLayout::LayoutSourceBundle sources;
    PhosphorEngineRuntime::LayoutService service;

    QStringList propertyChanges;
    int listSignals = 0;
    bool failSetFlags = false;
    bool failEdit = false;
    bool deferNextSave = false;
    struct DeferredSave
    {
        PhosphorIpc::IpcPendingReply reply;
        QJsonObject payload;
    };
    std::list<DeferredSave> deferredSaves;
    struct EditCall
    {
        QString id;
        QString screen;
        QString kind;
    };
    QList<EditCall> editCalls;

    TestLayoutsIpcTarget(const QString& rulesPath, const QString& layoutsDir, const QString& templatesSubdir)
        : rules(rulesPath)
        , templates(templatesSubdir)
        , registry(&rules, ConfigDefaults::layoutsSubdir())
        , service(&registry)
    {
        PhosphorEngineRuntime::buildStandardLayoutSourceBundle(sources, &registry, &algorithms, &templates);
        service.setLayoutSource(sources.composite());
        service.setAlgorithmRegistry(&algorithms);
        templates.setLiveReload(false);
        templates.loadTemplates();
        registry.setLayoutDirectory(layoutsDir);
        registry.setLiveReload(false);
        registry.setScrollingTemplateStore(&templates);
        registry.loadLayouts();

        connect(&service, &PhosphorEngineRuntime::LayoutService::layoutListChanged, this, [this] {
            ++listSignals;
            emitChanged();
        });
        connect(&service, &PhosphorEngineRuntime::LayoutService::layoutPropertyChanged, this,
                [this](const QString& layoutId, const QString& property, const QVariant& value) {
                    propertyChanges.append(layoutId + QLatin1Char(' ') + property + QLatin1Char('=')
                                           + value.toString());
                    emitChanged({layoutId});
                });
        connect(&service, &PhosphorEngineRuntime::LayoutService::scrollingTemplatesChanged, this, [this] {
            emitChanged();
        });
    }

    QJsonObject engineLayout(const QString& id)
    {
        return QJsonDocument::fromJson(service.getLayout(id).toUtf8()).object();
    }

    std::optional<QJsonObject> summaryById(const QString& id)
    {
        const QUuid uuid = QUuid::fromString(id);
        const QString known = uuid.isNull() ? id : uuid.toString();
        const QStringList rows = service.getLayoutList();
        for (const QString& rowJson : rows) {
            const QJsonObject summary = toIpcSummary(QJsonDocument::fromJson(rowJson.toUtf8()).object());
            if (summary.value(QLatin1StringView("id")).toString() == known) {
                return summary;
            }
        }
        return std::nullopt;
    }

    QJsonObject fullLayout(const QString& id, const QString& kind)
    {
        QJsonObject obj;
        if (kind == PhosphorPlacementIpc::LayoutKind::Template) {
            const QJsonArray arr = QJsonDocument::fromJson(service.getScrollingTemplates().toUtf8()).array();
            for (const QJsonValue& v : arr) {
                if (v.toObject().value(QLatin1StringView("id")).toString() == id) {
                    obj = v.toObject();
                    break;
                }
            }
        } else {
            obj = engineLayout(id);
        }
        obj.insert(QLatin1StringView("kind"), kind);
        return obj;
    }

    Q_INVOKABLE QJsonValue list(const QString& kind)
    {
        QJsonArray out;
        const QStringList rows = service.getLayoutList();
        for (const QString& rowJson : rows) {
            const QJsonObject summary = toIpcSummary(QJsonDocument::fromJson(rowJson.toUtf8()).object());
            if (kind.isEmpty() || summary.value(QLatin1StringView("kind")).toString() == kind) {
                out.append(summary);
            }
        }
        return out;
    }

    Q_INVOKABLE QJsonValue save(const QJsonObject& layout)
    {
        if (deferNextSave) {
            deferNextSave = false;
            deferredSaves.push_back({deferReply(), layout});
            return {};
        }
        return finishSaveObject(layout);
    }

    QJsonValue finishSaveObject(const QJsonObject& layout)
    {
        QJsonObject content = layout;
        const QString kind = content.take(QLatin1StringView("kind")).toString();
        if (kind == PhosphorPlacementIpc::LayoutKind::Template) {
            const QString name = content.value(PhosphorZones::ZoneJsonKeys::Name).toString().trimmed();
            if (name.isEmpty()) {
                sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                               QStringLiteral("name is required"));
                return {};
            }
            const QString id =
                service.saveScrollingTemplate(QString::fromUtf8(QJsonDocument(content).toJson(QJsonDocument::Compact)));
            if (id.isEmpty()) {
                sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                               QStringLiteral("template was not written"));
                return {};
            }
            return fullLayout(id, QString(PhosphorPlacementIpc::LayoutKind::Template));
        }

        if (content.value(PhosphorZones::ZoneJsonKeys::Zones).toArray().isEmpty()) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                           QStringLiteral("zones must have at least 1 entry"));
            return {};
        }
        content.insert(PhosphorZones::ZoneJsonKeys::Id, QUuid::createUuid().toString());
        const QString id =
            service.createLayoutFromJson(QString::fromUtf8(QJsonDocument(content).toJson(QJsonDocument::Compact)));
        if (id.isEmpty()) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                           QStringLiteral("layout was not written"));
            return {};
        }
        return fullLayout(id, QString(PhosphorPlacementIpc::LayoutKind::Zones));
    }

    Q_INVOKABLE QJsonValue setFlags(const QString& id, const QJsonObject& flags)
    {
        if (failSetFlags) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::Unavailable),
                           QStringLiteral("simulated failure"));
            return {};
        }
        const std::optional<QJsonObject> known = summaryById(id);
        if (!known) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::NoLayout),
                           QStringLiteral("no layout '%1'").arg(id));
            return {};
        }
        const QString kind = known->value(QLatin1StringView("kind")).toString();
        PhosphorZones::LayoutRegistry::LayoutFlags wanted;
        if (flags.contains(QLatin1StringView("hidden"))) {
            wanted.hidden = flags.value(QLatin1StringView("hidden")).toBool();
        }
        if (flags.contains(QLatin1StringView("autoAssign"))) {
            wanted.autoAssign = flags.value(QLatin1StringView("autoAssign")).toBool();
        }
        if (flags.contains(QLatin1StringView("aspectRatio"))) {
            const QJsonValue v = flags.value(QLatin1StringView("aspectRatio"));
            if (!v.isString()) {
                sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg),
                               QStringLiteral("aspectRatio must be a string"));
                return {};
            }
            wanted.aspectRatioClass = static_cast<int>(PhosphorLayout::ScreenClassification::fromJsonValue(v));
        }
        const bool ok = kind == PhosphorPlacementIpc::LayoutKind::Zones
            ? service.setLayoutFlags(id, wanted)
            : (!wanted.hidden || service.setLayoutHidden(id, *wanted.hidden));
        if (!ok) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                           QStringLiteral("the layout was not written"));
            return {};
        }
        return summaryById(id).value_or(QJsonObject{});
    }

    Q_INVOKABLE QJsonValue duplicate(const QString& id)
    {
        const std::optional<QJsonObject> known = summaryById(id);
        if (!known) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::NoLayout),
                           QStringLiteral("no layout '%1'").arg(id));
            return {};
        }
        const QString kind = known->value(QLatin1StringView("kind")).toString();
        const QString newId = kind == PhosphorPlacementIpc::LayoutKind::Template
            ? service.duplicateScrollingTemplate(id)
            : service.duplicateLayout(id);
        if (newId.isEmpty()) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                           QStringLiteral("duplicate failed"));
            return {};
        }
        return fullLayout(newId, kind);
    }

    Q_INVOKABLE void remove(const QString& id)
    {
        const std::optional<QJsonObject> known = summaryById(id);
        if (!known) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::NoLayout),
                           QStringLiteral("no layout '%1'").arg(id));
            return;
        }
        const QString kind = known->value(QLatin1StringView("kind")).toString();
        const bool ok = kind == PhosphorPlacementIpc::LayoutKind::Template ? service.deleteScrollingTemplate(id)
                                                                           : service.deleteLayout(id);
        if (!ok) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed), QStringLiteral("remove failed"));
        }
    }

    Q_INVOKABLE QJsonValue importFile(const QString& path)
    {
        const QString safe = PhosphorEngineRuntime::Utils::sanitizeIOPath(path);
        if (safe.isEmpty()) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg), QStringLiteral("unsafe path"));
            return {};
        }
        const auto content = PhosphorZones::LayoutRegistry::readJsonFile(safe);
        if (!content) {
            sendErrorReply(QString(PhosphorPlacementIpc::Error::FileError), content.error());
            return {};
        }
        if (!content->contains(PhosphorZones::ZoneJsonKeys::Zones) && content->contains(QLatin1StringView("columns"))) {
            if (!content->value(QLatin1StringView("columns")).isArray()
                || content->value(PhosphorZones::ZoneJsonKeys::Name).toString().trimmed().isEmpty()) {
                sendErrorReply(QString(PhosphorPlacementIpc::Error::FileError), QStringLiteral("not a template"));
                return {};
            }
            QJsonObject imported = *content;
            imported.remove(QLatin1StringView("id"));
            const QString id = service.saveScrollingTemplate(
                QString::fromUtf8(QJsonDocument(imported).toJson(QJsonDocument::Compact)));
            if (id.isEmpty()) {
                sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                               QStringLiteral("template not written"));
                return {};
            }
            return fullLayout(id, QString(PhosphorPlacementIpc::LayoutKind::Template));
        }
        if (content->value(PhosphorZones::ZoneJsonKeys::Name).toString().trimmed().isEmpty()
            || !PhosphorZones::LayoutRegistry::isLayoutJsonValid(*content, safe)) {
            sendErrorReply(QString(PhosphorPlacementIpc::Error::FileError), QStringLiteral("not a layout"));
            return {};
        }
        const QString id = service.importLayoutJson(*content);
        if (id.isEmpty()) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::WriteFailed),
                           QStringLiteral("layout not written"));
            return {};
        }
        return fullLayout(id, QString(PhosphorPlacementIpc::LayoutKind::Zones));
    }

    Q_INVOKABLE void exportFile(const QString& id, const QString& path)
    {
        const std::optional<QJsonObject> known = summaryById(id);
        if (!known) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::NoLayout),
                           QStringLiteral("no layout '%1'").arg(id));
            return;
        }
        const QString safe = PhosphorEngineRuntime::Utils::sanitizeIOPath(path);
        if (safe.isEmpty()) {
            sendErrorReply(QString::fromLatin1(PhosphorIpc::ErrorCode::InvalidArg), QStringLiteral("unsafe path"));
            return;
        }
        if (!service.exportLayout(id, safe)) {
            sendErrorReply(QString(PhosphorPlacementIpc::Error::FileError), QStringLiteral("not written"));
        }
    }

    Q_INVOKABLE void edit(const QString& id, const QString& screen, const QString& kind)
    {
        editCalls.append({id, screen, kind});
        if (failEdit) {
            sendErrorReply(QString(PhosphorPlacementIpc::Error::NoEditor), QStringLiteral("editor did not start"));
        }
    }

    void emitChanged(const QStringList& changedIds = {})
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("changed"), QJsonArray::fromStringList(changedIds)},
                                   {QStringLiteral("removed"), QJsonArray{}}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

class TestScreensIpcTarget : public QObject, protected PhosphorIpc::IpcCallContext
{
    Q_OBJECT

public:
    QHash<QString, PhosphorPlacementIpc::ScreenInfo> byId;
    int listCalls = 0;

    Q_INVOKABLE QJsonValue list()
    {
        ++listCalls;
        return PhosphorPlacementIpc::listToJson(byId.values());
    }

    void emitChanged(const QStringList& changedIds = {})
    {
        Q_EMIT changed(QJsonObject{{QStringLiteral("revision"), ++m_rev},
                                   {QStringLiteral("changed"), QJsonArray::fromStringList(changedIds)},
                                   {QStringLiteral("removed"), QJsonArray{}}});
    }

Q_SIGNALS:
    void changed(const QJsonObject& change);

private:
    qint64 m_rev = 0;
};

struct TestLayoutIpcServer
{
    QTemporaryDir dir;
    QString socketPath;
    TestLayoutsIpcTarget layouts;
    TestScreensIpcTarget screens;
    // Declared after targets so IpcRouter stops before targets are destroyed.
    std::unique_ptr<PhosphorIpc::IpcRouter> router;

    TestLayoutIpcServer(const QString& rulesPath, const QString& layoutsDir, const QString& templatesSubdir)
        : layouts(rulesPath, layoutsDir, templatesSubdir)
    {
        if (dir.isValid()) {
            socketPath = dir.filePath(QStringLiteral("layouts.sock"));
        }
        QObject::connect(&layouts, &TestLayoutsIpcTarget::changed, &layouts, [this](const QJsonObject& payload) {
            if (router) {
                router->broadcastEvent(QString(PhosphorPlacementIpc::Target::Layouts),
                                       QString(PhosphorPlacementIpc::Event::Changed), {payload});
            }
        });
        QObject::connect(&screens, &TestScreensIpcTarget::changed, &screens, [this](const QJsonObject& payload) {
            if (router) {
                router->broadcastEvent(QString(PhosphorPlacementIpc::Target::Screens),
                                       QString(PhosphorPlacementIpc::Event::Changed), {payload});
            }
        });
    }

    ~TestLayoutIpcServer()
    {
        stop();
    }

    [[nodiscard]] bool start()
    {
        if (!dir.isValid() || socketPath.isEmpty()) {
            return false;
        }
        router = std::make_unique<PhosphorIpc::IpcRouter>();
        const bool ok = router->registerTarget(QString(PhosphorPlacementIpc::Target::Layouts), &layouts)
            && router->registerTarget(QString(PhosphorPlacementIpc::Target::Screens), &screens)
            && router->start(socketPath);
        if (!ok) {
            router.reset();
            return false;
        }
        return true;
    }

    void stop()
    {
        if (router) {
            router->stop();
            router.reset();
        }
    }
};

[[nodiscard]] bool waitForFifoFence(PlacementIpcClient& client, const QObject* context)
{
    bool done = false;
    client.call(PhosphorPlacementIpc::Target::Layouts, QLatin1StringView("list"), {QString()}, context,
                [&done](const PhosphorIpc::IpcReply&) {
                    done = true;
                });
    return QTest::qWaitFor([&done] {
        return done;
    });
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
        store.setLayoutAutoAssign(QStringLiteral("no-such-layout"), true);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(changed.count(), 4);

        const QVariantMap mainRow = rowForId(id);
        QCOMPARE(mainRow.value(QStringLiteral("hiddenFromSelector")).toBool(), true);
        QCOMPARE(mainRow.value(QStringLiteral("autoAssign")).toBool(), true);
        QCOMPARE(mainRow.value(QStringLiteral("aspectRatioClass")).toString(), QStringLiteral("ultrawide"));

        const QVariantMap siblingRow = rowForId(siblingId);
        QCOMPARE(siblingRow.value(QStringLiteral("hiddenFromSelector")).toBool(), true);

        const QVariantMap bspRow = rowForId(QStringLiteral("autotile:bsp"));
        QCOMPARE(bspRow.value(QStringLiteral("hiddenFromSelector")).toBool(), true);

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

    /// The engine does not watch its files, and each flag change applies there
    /// at once through placement IPC `layouts.setFlags`.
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

        TestLayoutIpcServer server(ConfigDefaults::rulesFilePath(), layoutsDir,
                                   ConfigDefaults::scrollingTemplatesSubdir());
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
            QVector<QRect> calculateZones(const PhosphorTiles::TilingParams&) const override
            {
                return {};
            }
        };
        QVERIFY(server.layouts.algorithms.registerAlgorithm(QStringLiteral("bsp"),
                                                            new StubAlgorithm(&server.layouts.algorithms)));
        QVERIFY(server.start());
        QCOMPARE(server.layouts.engineLayout(id).value(QLatin1String("name")).toString(), QStringLiteral("Mine"));
        // The engine sends a list signal a moment after its start.
        QTRY_COMPARE(server.layouts.listSignals, 1);

        PlacementIpcClient ipc(server.socketPath);
        LayoutStore store(reg.layouts, reg.sources, reg.templates, nullptr, &ipc);
        store.loadLocal();
        ipc.start();
        QTRY_VERIFY(ipc.isConnected());
        QVERIFY(waitForFifoFence(ipc, this));

        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        const auto isHiddenInRow = [&store, &id] {
            for (const QVariant& item : store.layouts()) {
                const QVariantMap r = item.toMap();
                if (r.value(QStringLiteral("id")).toString() == id) {
                    return r.value(QStringLiteral("hiddenFromSelector")).toBool();
                }
            }
            return false;
        };

        const int listsAtStart = server.layouts.listSignals;
        store.setLayoutHidden(id, true);
        // Optimistic row update: a rapid second click sends the opposite of the row.
        QVERIFY(isHiddenInRow());
        store.setLayoutAutoAssign(id, true);
        store.setLayoutAspectRatio(id, 2); // Ultrawide
        const QStringList manual{id + QStringLiteral(" hidden=true"), id + QStringLiteral(" autoAssign=true"),
                                 id + QStringLiteral(" aspectRatioClass=2")};
        QTRY_COMPARE(server.layouts.propertyChanges, manual);
        QVERIFY(waitForFifoFence(ipc, this));
        QCOMPARE(server.layouts.listSignals, listsAtStart);
        QVERIFY(isHiddenInRow());

        store.setLayoutHidden(QStringLiteral("autotile:bsp"), true);
        QTRY_COMPARE(server.layouts.propertyChanges, manual + QStringList{QStringLiteral("autotile:bsp hidden=true")});
        const QJsonObject changed = server.layouts.engineLayout(id);
        QVERIFY(changed.value(QLatin1String("hiddenFromSelector")).toBool());
        QVERIFY(changed.value(QLatin1String("autoAssign")).toBool());
        QCOMPARE(changed.value(QLatin1String("aspectRatioClass")).toString(), QStringLiteral("ultrawide"));
        QCOMPARE(failed.count(), 0);
        // The list signal of the algorithm comes a moment later. The steps below must not take it for their own.
        QTRY_COMPARE(server.layouts.listSignals, listsAtStart + 1);
        QVERIFY(waitForFifoFence(ipc, this));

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
        QVERIFY(waitForFifoFence(ipc, this));
        QCOMPARE(reads.count(), 2);
        QVERIFY(isHiddenInRow());

        // The engine finds a change of another program when it saves, so the whole list is new.
        const int listsBefore = server.layouts.listSignals;
        QVERIFY(reg.layouts.setLayoutAutoAssign(otherId, true));
        store.setLayoutAutoAssign(id, false);
        QTRY_VERIFY(server.layouts.listSignals > listsBefore);
        QVERIFY(server.layouts.engineLayout(otherId.toString()).value(QLatin1String("autoAssign")).toBool());
        QTRY_COMPARE(server.layouts.propertyChanges.size(), 5);

        // The engine cannot write its file, and the page tells the user and reverts the row.
        QVERIFY(QDir().mkpath(QFileInfo(ConfigDefaults::rulesFilePath()).absolutePath()
                              + QStringLiteral("/layout-settings.json.lock/busy")));
        store.setLayoutHidden(id, false);
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 20000);
        QVERIFY(server.layouts.engineLayout(id).value(QLatin1String("hiddenFromSelector")).toBool());
        QCOMPARE(server.layouts.propertyChanges.size(), 5);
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
        QCOMPARE(properties.count(), 4);
        QCOMPARE(lists.count(), 1);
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
        QVERIFY(!outcome.readAgain);
        outcome = adoptDaemonReply(list, kLocal);
        QVERIFY(outcome.readAgain);
        QVERIFY(!outcome.layoutsChanged);
        QCOMPARE(list.layouts, kEnriched);
        QCOMPARE(list.pendingSelectId, QStringLiteral("a"));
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
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));
        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.layouts.setLayoutDirectory(layoutsDir);
        auto* const layout = oneZone(QStringLiteral("Mine"));
        const QUuid id = layout->id();
        reg.layouts.addLayout(layout);

        TestLayoutIpcServer server(ConfigDefaults::rulesFilePath(), layoutsDir,
                                   ConfigDefaults::scrollingTemplatesSubdir());
        server.layouts.failSetFlags = true;
        QVERIFY(server.start());

        PlacementIpcClient ipc(server.socketPath);
        LayoutStore store(reg.layouts, reg.sources, reg.templates, nullptr, &ipc);
        store.loadLocal();
        ipc.start();
        QTRY_VERIFY(ipc.isConnected());
        QSignalSpy loaded(&store, &LayoutStore::layoutsChanged);
        store.scheduleLoad();
        QTRY_VERIFY(loaded.count() >= 1);
        const QVariantList saved = store.layouts();
        QVERIFY(containsId(saved, id.toString()));

        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        store.setLayoutHidden(id.toString(), true);
        QTRY_COMPARE(failed.count(), 1);
        QTRY_COMPARE(store.layouts(), saved);

        PhosphorRules::RuleStore rules(ConfigDefaults::rulesFilePath());
        PhosphorZones::LayoutRegistry onDisk(&rules, ConfigDefaults::layoutsSubdir());
        onDisk.setLiveReload(false);
        onDisk.setLayoutDirectory(layoutsDir);
        onDisk.loadLayouts();
        QVERIFY(onDisk.layoutById(id));
        QVERIFY(!onDisk.layoutById(id)->hiddenFromSelector());
    }

    /// The engine refuses delete/duplicate over IPC, and the page reports the
    /// failure cleanly. Valid duplicate and delete succeed asynchronously.
    void layouts_refusalsAndCrudOverIpc()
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

        TestLayoutIpcServer server(ConfigDefaults::rulesFilePath(), layoutsDir,
                                   ConfigDefaults::scrollingTemplatesSubdir());
        QVERIFY(server.start());

        PlacementIpcClient ipc(server.socketPath);
        LayoutStore store(reg.layouts, reg.sources, reg.templates, nullptr, &ipc);
        store.subscribeToDaemon();
        ipc.start();
        QTRY_VERIFY(ipc.isConnected());
        QVERIFY(waitForFifoFence(ipc, this));

        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        const QString gone = QUuid::createUuid().toString();
        store.deleteLayout(gone);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), PlacementI18n::tr("Could not delete the layout."));

        store.duplicateLayout(gone);
        QTRY_COMPARE(failed.count(), 2);
        QCOMPARE(failed.at(1).at(0).toString(), PlacementI18n::tr("Could not duplicate the layout."));

        QSignalSpy added(&store, &LayoutStore::layoutAdded);
        store.duplicateLayout(id);
        QTRY_COMPARE(added.count(), 1);
        QVERIFY(!added.at(0).at(0).toString().isEmpty());

        store.deleteLayout(id);
        QTRY_VERIFY(server.layouts.engineLayout(id).isEmpty());
        QCOMPARE(failed.count(), 2);
    }

    /// createLayout, importLayout, exportLayout, and edit launchers run
    /// asynchronously over placement IPC and surface errors cleanly.
    void layouts_createImportExportAndEditOverIpc()
    {
        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));
        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.layouts.setLayoutDirectory(layoutsDir);

        TestLayoutIpcServer server(ConfigDefaults::rulesFilePath(), layoutsDir,
                                   ConfigDefaults::scrollingTemplatesSubdir());
        QVERIFY(server.start());

        PlacementIpcClient ipc(server.socketPath);
        LayoutStore store(reg.layouts, reg.sources, reg.templates, nullptr, &ipc);
        store.subscribeToDaemon();

        // While disconnected, createLayout fails immediately without blocking.
        QSignalSpy createFinished(&store, &LayoutStore::layoutCreateFinished);
        QSignalSpy failed(&store, &LayoutStore::operationFailed);
        store.createLayout(QStringLiteral("Offline"), QStringLiteral("custom"), 2, false);
        QCOMPARE(createFinished.count(), 1);
        QVERIFY(!createFinished.at(0).at(0).toBool());
        QCOMPARE(failed.count(), 1);
        createFinished.clear();
        failed.clear();

        ipc.start();
        QTRY_VERIFY(ipc.isConnected());

        // Blank canvas ("custom") seeds 1 zone, applies aspectRatioClass, and opens editor.
        QSignalSpy added(&store, &LayoutStore::layoutAdded);
        store.createLayout(QStringLiteral("Blank One"), QStringLiteral("custom"), 2, true);
        QTRY_COMPARE(createFinished.count(), 1);
        QVERIFY(createFinished.at(0).at(0).toBool());
        QTRY_COMPARE(added.count(), 1);
        const QString createdId = added.at(0).at(0).toString();
        QVERIFY(!createdId.isEmpty());
        const QJsonObject saved = server.layouts.engineLayout(createdId);
        QCOMPARE(saved.value(QLatin1String("name")).toString(), QStringLiteral("Blank One"));
        QCOMPARE(saved.value(QLatin1String("aspectRatioClass")).toString(), QStringLiteral("ultrawide"));
        QCOMPARE(saved.value(QLatin1String("zones")).toArray().size(), 1);
        QTRY_COMPARE(server.layouts.editCalls.size(), 1);
        QCOMPARE(server.layouts.editCalls.first().id, createdId);
        QVERIFY(server.layouts.editCalls.first().screen.isEmpty());
        QVERIFY(server.layouts.editCalls.first().kind.isEmpty());

        // Export and re-import the created layout.
        const QString exportPath = guard.dataPath() + QStringLiteral("/exported.json");
        store.exportLayout(createdId, exportPath);
        QTRY_VERIFY(QFileInfo::exists(exportPath));
        QCOMPARE(failed.count(), 0);

        store.importLayout(exportPath);
        QTRY_COMPARE(added.count(), 2);
        QVERIFY(added.at(1).at(0).toString() != createdId);

        // Bad file triggers FILE_ERROR -> user-facing message.
        const QString badFile = guard.dataPath() + QStringLiteral("/bad-layout.json");
        {
            QFile f(badFile);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{}");
        }
        store.importLayout(badFile);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), PlacementI18n::tr("That file is not a layout this app can read."));

        // Scrolling template JSON (columns without zones) is rejected up front by importLayout().
        const QString templateFile = guard.dataPath() + QStringLiteral("/scrolling-template.json");
        {
            PhosphorZones::ScrollingTemplate templ;
            templ.name = QStringLiteral("Not A Zone Layout");
            templ.columns.append(PhosphorZones::ScrollingTemplateColumn{0.5, 0});
            QFile f(templateFile);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(templ.toJson()).toJson(QJsonDocument::Compact));
        }
        store.importLayout(templateFile);
        QCOMPARE(failed.count(), 2);
        QCOMPARE(failed.at(1).at(0).toString(), PlacementI18n::tr("That file is not a layout this app can read."));

        // Edit on screen and edit template pass screen/kind verbatim. NO_EDITOR surfaces an error.
        store.editLayoutOnScreen(createdId, QStringLiteral("DP-1"));
        store.editTemplate(QString());
        QTRY_COMPARE(server.layouts.editCalls.size(), 3);
        QCOMPARE(server.layouts.editCalls.at(1).screen, QStringLiteral("DP-1"));
        QCOMPARE(server.layouts.editCalls.at(2).kind, QString(PhosphorPlacementIpc::LayoutKind::Template));

        server.layouts.failEdit = true;
        store.editLayout(createdId);
        QTRY_COMPARE(failed.count(), 3);
        QCOMPARE(failed.at(2).at(0).toString(), PlacementI18n::tr("Could not open the editor."));
    }

    /// A delayed reply from an earlier createLayout() call is ignored once a
    /// newer createLayout() call starts, while still reloading the saved list.
    void createLayout_staleReplyIgnoredAfterSecondCreate()
    {
        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));
        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.layouts.setLayoutDirectory(layoutsDir);

        TestLayoutIpcServer server(ConfigDefaults::rulesFilePath(), layoutsDir,
                                   ConfigDefaults::scrollingTemplatesSubdir());
        QVERIFY(server.start());

        PlacementIpcClient ipc(server.socketPath);
        LayoutStore store(reg.layouts, reg.sources, reg.templates, nullptr, &ipc);
        store.subscribeToDaemon();
        ipc.start();
        QTRY_VERIFY(ipc.isConnected());

        QSignalSpy createFinished(&store, &LayoutStore::layoutCreateFinished);
        QSignalSpy failed(&store, &LayoutStore::operationFailed);

        server.layouts.deferNextSave = true;
        store.createLayout(QStringLiteral("First"), QStringLiteral("custom"), 1, true);
        QTRY_COMPARE(server.layouts.deferredSaves.size(), size_t{1});

        // Second createLayout() supersedes the first before the first replies.
        store.createLayout(QStringLiteral("Second"), QStringLiteral("custom"), 2, false);
        QTRY_COMPARE(createFinished.count(), 1);
        QVERIFY(createFinished.at(0).at(0).toBool());
        QCOMPARE(failed.count(), 0);
        QCOMPARE(server.layouts.editCalls.size(), 0);

        // Now complete the stale first save. It must not emit layoutCreateFinished
        // or open the editor, yet the newly saved layout must appear after reload.
        auto first = std::move(server.layouts.deferredSaves.front());
        server.layouts.deferredSaves.pop_front();
        const QJsonValue savedFirst = server.layouts.finishSaveObject(first.payload);
        const QString firstId = savedFirst.toObject().value(QLatin1StringView("id")).toString();
        QVERIFY(!firstId.isEmpty());
        first.reply.finish(savedFirst);

        QTRY_VERIFY(containsId(store.layouts(), firstId));
        QCOMPARE(createFinished.count(), 1);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(server.layouts.editCalls.size(), 0);
    }

    /// Scrolling template CRUD runs over placement IPC (`importFile`, `save`,
    /// `duplicate`, `remove`) and surfaces refusals cleanly.
    void scrollingTemplates_ipcCrud()
    {
        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));

        TestLayoutIpcServer server(ConfigDefaults::rulesFilePath(), layoutsDir,
                                   ConfigDefaults::scrollingTemplatesSubdir());
        QVERIFY(server.start());

        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.templates.setLiveReload(false);

        PlacementIpcClient ipc(server.socketPath);
        LayoutStore store(reg.layouts, reg.sources, reg.templates, nullptr, &ipc);
        store.subscribeToDaemon();
        ipc.start();
        QTRY_VERIFY(ipc.isConnected());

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
        QTRY_COMPARE(reg.templates.count(), initialCount + 1);
        QCOMPARE(failed.count(), 0);

        QString savedId;
        for (const PhosphorZones::ScrollingTemplate& item : reg.templates.templates()) {
            if (item.name == QStringLiteral("Wide Split")) {
                savedId = item.id.toString();
                break;
            }
        }
        QVERIFY(!savedId.isEmpty());

        store.duplicateTemplate(savedId);
        QTRY_COMPARE(reg.templates.count(), initialCount + 2);
        QCOMPARE(failed.count(), 0);

        store.deleteTemplate(savedId);
        QTRY_VERIFY(!reg.templates.contains(QUuid::fromString(savedId)));
        QCOMPARE(reg.templates.count(), initialCount + 1);
        QCOMPARE(failed.count(), 0);

        store.deleteTemplate(QUuid::createUuid().toString());
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), PlacementI18n::tr("Could not delete the template."));

        const QString namelessPath = guard.dataPath() + QStringLiteral("/nameless.json");
        {
            QFile out(namelessPath);
            QVERIFY(out.open(QIODevice::WriteOnly));
            out.write("{}");
        }
        store.importTemplate(namelessPath);
        QTRY_COMPARE(failed.count(), 2);
        QCOMPARE(failed.at(1).at(0).toString(),
                 PlacementI18n::tr("Could not save the template: %1")
                     .arg(PlacementI18n::tr("The daemon refused the template. Check that it has a name.")));

        store.duplicateTemplate(QUuid::createUuid().toString());
        QTRY_COMPARE(failed.count(), 3);
        QCOMPARE(failed.at(2).at(0).toString(), PlacementI18n::tr("Could not duplicate the template."));
    }

    /// refreshPrimaryScreenScale queries `screens.list` asynchronously, reacts
    /// to `screens.changed`, and recalculates device-pixel fixed layouts at the
    /// reported logical scale.
    void primaryScreenScale_queriesScreensTargetOverIpc()
    {
        QScreen* const primary = PhosphorEngineRuntime::Utils::primaryScreen();
        if (!primary) {
            QSKIP("No primary screen");
        }

        IsolatedConfigGuard guard;
        const QString layoutsDir = guard.dataPath() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutsDir));
        Registries reg;
        reg.layouts.setLiveReload(false);
        reg.layouts.setLayoutDirectory(layoutsDir);

        auto* const fixedLayout = new PhosphorZones::Layout(QStringLiteral("DevicePx"));
        fixedLayout->setFixedGeometryInDevicePixels(true);
        auto* const zone = new PhosphorZones::Zone(fixedLayout);
        zone->setZoneNumber(1);
        zone->setGeometryMode(PhosphorZones::ZoneGeometryMode::Fixed);
        zone->setFixedGeometry(QRectF(0.0, 0.0, 600.0, 450.0));
        zone->setRelativeGeometry(QRectF(0.0, 0.0, 1.0, 1.0));
        fixedLayout->addZone(zone);
        const QUuid fixedId = fixedLayout->id();
        reg.layouts.addLayout(fixedLayout);

        TestLayoutIpcServer server(ConfigDefaults::rulesFilePath(), layoutsDir,
                                   ConfigDefaults::scrollingTemplatesSubdir());
        const QString primaryId = PhosphorScreens::ScreenIdentity::identifierFor(primary);
        const QString id = primaryId.isEmpty() ? QStringLiteral("DP-1") : primaryId;
        PhosphorPlacementIpc::ScreenInfo info;
        info.screen = id;
        info.output = primary->name().isEmpty() ? QStringLiteral("DP-1") : primary->name();
        info.name = info.output;
        info.geometry = QRect(0, 0, 2560, 1440);
        info.pixelSize = QSize(3840, 2160); // 1.5x logical scale
        info.pixelSizeKnown = true;
        info.primary = true;
        server.screens.byId.insert(id, info);
        QVERIFY(server.start());

        PlacementIpcClient ipc(server.socketPath);
        LayoutStore store(reg.layouts, reg.sources, reg.templates, nullptr, &ipc);
        store.loadLocal();
        store.subscribeToDaemon();
        ipc.start();
        QTRY_VERIFY(ipc.isConnected());

        QTRY_VERIFY(server.screens.listCalls >= 1);
        // 600x450 device pixels at 1.5x scale -> 400x300 logical pixels.
        QTRY_VERIFY(reg.layouts.layoutById(fixedId) != nullptr
                    && qFuzzyCompare(reg.layouts.layoutById(fixedId)->zone(0)->geometry().width(), 400.0)
                    && qFuzzyCompare(reg.layouts.layoutById(fixedId)->zone(0)->geometry().height(), 300.0));

        const int before = server.screens.listCalls;
        server.screens.byId[id].pixelSize = QSize(5120, 2880); // 2.0x logical scale
        server.screens.emitChanged({id});
        QTRY_VERIFY(server.screens.listCalls > before);
        // 600x450 device pixels at 2.0x scale -> 300x225 logical pixels.
        QTRY_VERIFY(reg.layouts.layoutById(fixedId) != nullptr
                    && qFuzzyCompare(reg.layouts.layoutById(fixedId)->zone(0)->geometry().width(), 300.0)
                    && qFuzzyCompare(reg.layouts.layoutById(fixedId)->zone(0)->geometry().height(), 225.0));
    }
};

QTEST_MAIN(TestLayoutStore)
#include "test_layout_store.moc"
