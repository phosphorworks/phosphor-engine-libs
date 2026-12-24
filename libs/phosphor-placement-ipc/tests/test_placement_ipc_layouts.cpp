// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The functions that change the layouts, the templates and the settings of the
// algorithms, as a client on a socket calls them.

#include "placementipcfixture.h"

#include <PhosphorEngineRuntime/IHostApps.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorZones/ScrollingTemplateStore.h>

#include <QFileInfo>
#include <QJsonDocument>
#include <QMap>
#include <QScopeGuard>

#include <tuple>

using namespace PlacementIpcTest;

namespace {

const QString kId = QStringLiteral("id");
const QString kKind = QStringLiteral("kind");
const QString kName = QStringLiteral("name");
const QString kZoneList = QStringLiteral("zones");
const QString kColumns = QStringLiteral("columns");
const QString kTemplateKind = QStringLiteral("template");
const QString kBsp = QStringLiteral("autotile:bsp");

QJsonObject area(double x, double width)
{
    return {{QStringLiteral("x"), x},
            {QStringLiteral("y"), 0},
            {QStringLiteral("width"), width},
            {QStringLiteral("height"), 1}};
}

QJsonObject zone(double x, double width)
{
    return {{QStringLiteral("relativeGeometry"), area(x, width)}};
}

QJsonObject zoneLayout(const QString& name = QStringLiteral("Mine"))
{
    return {{kName, name}, {kZoneList, QJsonArray{zone(0, 0.5), zone(0.5, 0.5)}}};
}

QJsonObject columnTemplate(const QString& name = QStringLiteral("Strip"))
{
    return {{kKind, kTemplateKind},
            {kName, name},
            {kColumns, QJsonArray{QJsonObject{{QStringLiteral("width"), 0.5}}}},
            {QStringLiteral("presetColumnWidths"), QJsonArray{0.25, 0.5}}};
}

class RecordedApps final : public PhosphorEngineRuntime::IHostApps
{
public:
    bool openSettings() override
    {
        return false;
    }
    bool openEditor(const EditorRequest& request) override
    {
        requests.append(QStringList{request.screenId, request.layoutId, request.scrollingTemplateId,
                                    request.newScrollingTemplate ? QStringLiteral("new") : QString()}
                            .join(QLatin1Char('/')));
        return isWorking;
    }
    QStringList requests;
    bool isWorking = true;
};

class TestPlacementIpcLayouts : public Fixture
{
    Q_OBJECT

private Q_SLOTS:
    void locked()
    {
        QStringList allowed;
        const QList<PhosphorIpc::IpcFunctionInfo> functions = m_router->functionInfo(QString(Target::Layouts));
        for (const PhosphorIpc::IpcFunctionInfo& function : functions) {
            QVERIFY(function.lockClass);
            if (function.lockClass != PhosphorIpc::IpcLockClass::Refused) {
                allowed.append(function.name);
            }
        }
        QCOMPARE(allowed, QStringList({QStringLiteral("get"), QStringLiteral("list")}));
        m_host->setSessionLocked(true);
        const QString code = QStringLiteral("SESSION_LOCKED");
        const QString path = m_dir->filePath(QStringLiteral("x.json"));
        QCOMPARE(layouts("save", {zoneLayout()}).errorCode, code);
        QCOMPARE(layouts("setFlags", {kBsp, QJsonObject()}).errorCode, code);
        QCOMPARE(layouts("duplicate", {kBsp}).errorCode, code);
        QCOMPARE(layouts("remove", {kBsp}).errorCode, code);
        QCOMPARE(layouts("importFile", {path}).errorCode, code);
        QCOMPARE(layouts("exportFile", {kBsp, path}).errorCode, code);
        QCOMPARE(layouts("edit").errorCode, code);
    }

    void saveLayout()
    {
        subscribe(Target::Layouts, Event::Changed);
        m_events.clear();
        IpcReply reply = layouts("save", {zoneLayout()});
        QCOMPARE(faultOf(reply), kNoFault);
        QJsonObject layout = reply.result.toObject();
        const QString id = layout.value(kId).toString();
        QVERIFY(!QUuid::fromString(id).isNull());
        QCOMPARE(layout.value(kKind), QJsonValue(QString(LayoutKind::Zones)));
        QCOMPARE(layouts("get", {id}).result.toObject(), layout);
        QVERIFY(QFile::exists(layoutFile(id)));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{id});

        // What `get` gives goes back in with each member that a layout has.
        const QStringList zones = zoneIds(id);
        layout.insert(kName, QStringLiteral("Changed"));
        layout.insert(QStringLiteral("description"), QStringLiteral("For the desk"));
        layout.insert(QStringLiteral("showZoneNumbers"), false);
        layout.insert(QStringLiteral("defaultOrder"), 7);
        layout.insert(QStringLiteral("zonePadding"), 4);
        layout.insert(QStringLiteral("outerGap"), 6);
        layout.insert(QStringLiteral("usePerSideOuterGap"), true);
        layout.insert(QStringLiteral("outerGapTop"), 1);
        layout.insert(QStringLiteral("overlayDisplayMode"), 1);
        layout.insert(QStringLiteral("useFullScreenGeometry"), true);
        layout.insert(QStringLiteral("aspectRatioClass"), QStringLiteral("ultrawide"));
        layout.insert(QStringLiteral("minAspectRatio"), 1.5);
        layout.insert(QStringLiteral("maxAspectRatio"), 2.5);
        layout.insert(QStringLiteral("hiddenFromSelector"), true);
        layout.insert(QStringLiteral("autoAssign"), true);
        layout.insert(QStringLiteral("allowedScreens"), QJsonArray{kScreenA});
        layout.insert(QStringLiteral("allowedDesktops"), QJsonArray{2});
        layout.insert(QStringLiteral("allowedActivities"), QJsonArray{QStringLiteral("work")});
        QJsonArray areas = layout.value(kZoneList).toArray();
        QJsonObject last = areas.at(1).toObject();
        last.insert(kName, QStringLiteral("Right"));
        last.insert(QStringLiteral("relativeGeometry"), area(0.75, 0.25));
        areas.replace(1, last);
        layout.insert(kZoneList, areas);
        reply = layouts("save", {layout});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject(), layout);
        QCOMPARE(zoneIds(id), zones);
        // The files have it all.
        QCOMPARE(inTheFiles(id), layout);

        // Left out: a setting goes, and what an editor does not know stays.
        QJsonObject less = zoneLayout(QStringLiteral("Less"));
        less.insert(kId, id);
        reply = layouts("save", {less});
        QCOMPARE(faultOf(reply), kNoFault);
        const QJsonObject after = reply.result.toObject();
        QCOMPARE(after.value(kName), less.value(kName));
        for (const char* const gone : {"zonePadding", "outerGap", "usePerSideOuterGap", "overlayDisplayMode",
                                       "aspectRatioClass", "allowedScreens"}) {
            QVERIFY2(!after.contains(QLatin1StringView(gone)), gone);
        }
        for (const char* const kept :
             {"description", "showZoneNumbers", "defaultOrder", "minAspectRatio", "hiddenFromSelector", "autoAssign"}) {
            QCOMPARE(after.value(QLatin1StringView(kept)), layout.value(QLatin1StringView(kept)));
        }
        QCOMPARE(inTheFiles(id), after);
    }

    void saveBadLayout_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<QString>("path");
        const auto row = [](const char* name, const QString& key, const QJsonValue& value, const QString& path = {}) {
            QTest::newRow(name) << key << value << (path.isEmpty() ? key : path);
        };
        const QJsonValue missing(QJsonValue::Undefined);
        row("id gone", kId, QUuid::createUuid().toString());
        row("id as a number", kId, 1);
        row("kind", kKind, QString(LayoutKind::Algorithm));
        row("no name", kName, missing);
        row("name empty", kName, QString());
        row("name too long", kName, QString(41, QLatin1Char('x')));
        row("name of spaces", kName, QStringLiteral("   "));
        row("name with a space at the end", kName, QStringLiteral("Mine "));
        row("name with half a character", kName, QString(QLatin1Char('x') + QString(QChar(0xD83D))));
        row("gap of a side without the switch", QStringLiteral("outerGapLeft"), 5);
        row("aspect ratio without an end", QStringLiteral("maxAspectRatio"), 1e300);
        row("unknown member", QStringLiteral("zonePading"), 1);
        row("gap as a text", QStringLiteral("zonePadding"), QStringLiteral("4"));
        row("gap too small", QStringLiteral("outerGap"), -2);
        row("gap with a fraction", QStringLiteral("outerGapTop"), 1.5);
        row("overlay mode", QStringLiteral("overlayDisplayMode"), 9);
        row("bool as a number", QStringLiteral("autoAssign"), 1);
        row("aspect ratio", QStringLiteral("aspectRatioClass"), QStringLiteral("wide"));
        row("allowed desktop", QStringLiteral("allowedDesktops"), QJsonArray{1, 0},
            QStringLiteral("allowedDesktops[1]"));
        row("allowed screen", QStringLiteral("allowedScreens"), QJsonArray{QString()},
            QStringLiteral("allowedScreens[0]"));
        row("no zones", kZoneList, missing);
        row("zones empty", kZoneList, QJsonArray());
        const auto second = [](const QString& key, const QJsonValue& value) {
            QJsonObject wrong = zone(0.5, 0.5);
            if (value.isUndefined()) {
                wrong.remove(key);
            } else {
                wrong.insert(key, value);
            }
            return QJsonArray{zone(0, 0.5), wrong};
        };
        const QString geometry = QStringLiteral("relativeGeometry");
        row("a zone as a number", kZoneList, QJsonArray{zone(0, 1), 1}, QStringLiteral("zones[1]"));
        row("a zone without a place", kZoneList, second(geometry, missing),
            QStringLiteral("zones[1].relativeGeometry"));
        row("a zone without a width", kZoneList, second(geometry, area(0, 0)),
            QStringLiteral("zones[1].relativeGeometry.width"));
        row("a zone too far right", kZoneList, second(geometry, area(1.5, 0.5)),
            QStringLiteral("zones[1].relativeGeometry.x"));
        row("a zone with a wrong ID", kZoneList, second(kId, QStringLiteral("x")), QStringLiteral("zones[1].id"));
        row("a zone with an unknown member", kZoneList, second(QStringLiteral("color"), 1),
            QStringLiteral("zones[1].color"));
        row("a fixed zone without a size", kZoneList, second(QStringLiteral("geometryMode"), 1),
            QStringLiteral("zones[1].fixedGeometry"));
        const QJsonObject pixels{{QStringLiteral("x"), 0},
                                 {QStringLiteral("y"), 0},
                                 {QStringLiteral("width"), 100},
                                 {QStringLiteral("height"), 100}};
        row("a fixed place without the mode", kZoneList, second(QStringLiteral("fixedGeometry"), pixels),
            QStringLiteral("zones[1].fixedGeometry"));
        QJsonObject far = pixels;
        far.insert(QStringLiteral("x"), 1e300);
        QJsonArray fixed = second(QStringLiteral("fixedGeometry"), far);
        QJsonObject fixedZone = fixed.at(1).toObject();
        fixedZone.insert(QStringLiteral("geometryMode"), 1);
        fixed.replace(1, fixedZone);
        row("a fixed zone without an end", kZoneList, fixed, QStringLiteral("zones[1].fixedGeometry.x"));
        row("a zone that ends too far right", kZoneList, second(geometry, area(0.75, 0.5)),
            QStringLiteral("zones[1].relativeGeometry.width"));
        QJsonArray same = second(kId, QUuid::createUuid().toString());
        same.replace(0, same.at(1));
        row("two zones with the same ID", kZoneList, same, QStringLiteral("zones[1].id"));
        // The first zone gets the number 1 from its place.
        row("two zones with the same number", kZoneList, second(QStringLiteral("zoneNumber"), 1),
            QStringLiteral("zones[1].zoneNumber"));
        row("a border", kZoneList,
            second(QStringLiteral("appearance"), QJsonObject{{QStringLiteral("borderWidth"), 11}}),
            QStringLiteral("zones[1].appearance.borderWidth"));
        row("a color", kZoneList,
            second(QStringLiteral("appearance"), QJsonObject{{QStringLiteral("borderColor"), QStringLiteral("redd")}}),
            QStringLiteral("zones[1].appearance.borderColor"));
    }

    // A wrong value changes nothing, in a new layout and in one that is there.
    void saveBadLayout()
    {
        QFETCH(QString, key);
        QFETCH(QJsonValue, value);
        QFETCH(QString, path);
        const QString id = saved(zoneLayout());
        const QMap<QString, QJsonValue> before = layoutsById();
        const QJsonObject files = inTheFiles(id);
        for (const bool isNew : {true, false}) {
            QJsonObject layout = zoneLayout(QStringLiteral("Other"));
            if (!isNew) {
                layout.insert(kId, id);
            }
            if (value.isUndefined()) {
                layout.remove(key);
            } else {
                layout.insert(key, value);
            }
            QCOMPARE(faultOf(layouts("save", {layout})), QStringLiteral("INVALID_ARG layout %1").arg(path));
            QCOMPARE(layoutsById(), before);
            QCOMPARE(inTheFiles(id), files);
        }
    }

    // The windows in the zones of the layout stay in them.
    void saveUsedLayout()
    {
        const QStringList zones = useZones(kScreenA);
        const QString id = layoutOf(kScreenA, 1);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(faultOf(call(Target::Placement, QStringLiteral("moveToZone"), {kWindow, 2})), kNoFault);
        QJsonObject layout = layouts("get", {id}).result.toObject();
        layout.insert(QStringLiteral("zonePadding"), 9);
        subscribe(Target::Layouts, Event::Changed);
        m_events.clear();
        QCOMPARE(faultOf(layouts("save", {layout})), kNoFault);
        // The engine is done with the change when the client hears of it.
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_runtime->windowTracker()->getMultiZoneForWindow(kWindow), QStringList{zones.at(1)});
        QCOMPARE(m_runtime->layoutManager()->layoutById(QUuid::fromString(id))->zonePadding(), 9);
    }

    // Each write that a file refuses leaves the memory and the files.
    void notWritten()
    {
        const QString id = saved(zoneLayout());
        const QString strip = saved(columnTemplate());
        QCOMPARE(faultOf(layouts("setFlags", {id, QJsonObject{{QStringLiteral("autoAssign"), true}}})), kNoFault);
        const QString exported = m_dir->filePath(QStringLiteral("x.json"));
        QCOMPARE(faultOf(layouts("exportFile", {id, exported})), kNoFault);
        const QMap<QString, QJsonValue> before = layoutsById();
        const QJsonObject content = layouts("get", {id}).result.toObject();
        const QStringList zones = zoneIds(id);
        const QSet<QString> files = layoutFiles();
        const QByteArray settings = contentOf(settingsPath());
        QSignalSpy modified(m_runtime->layoutManager()->layoutById(QUuid::fromString(id)),
                            &PhosphorZones::Layout::layoutModified);
        subscribe(Target::Layouts, Event::Changed);
        m_events.clear();
        const QString failed = QStringLiteral("WRITE_FAILED");
        const auto isAsBefore = [&] {
            return layoutsById() == before && layouts("get", {id}).result.toObject() == content && zoneIds(id) == zones
                && layoutFiles() == files && contentOf(settingsPath()) == settings;
        };
        QJsonObject layout = content;
        layout.insert(kName, QStringLiteral("Changed"));
        layout.insert(QStringLiteral("zonePadding"), 9);
        {
            const RefusedWrites refused(settingsPath());
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(layouts("save", {layout})), failed);
            QVERIFY(isAsBefore());
            QCOMPARE(faultOf(layouts("save", {zoneLayout(QStringLiteral("New"))})), failed);
            QVERIFY(isAsBefore());
            QCOMPARE(faultOf(layouts("save", {QJsonObject{{kId, kBsp}, {QStringLiteral("zonePadding"), 3}}})), failed);
            QVERIFY(isAsBefore());
            QCOMPARE(faultOf(layouts("duplicate", {id})), failed);
            QVERIFY(isAsBefore());
            QCOMPARE(faultOf(layouts("importFile", {exported})), failed);
            QVERIFY(isAsBefore());
            QCOMPARE(faultOf(layouts("remove", {id})), failed);
            QVERIFY(isAsBefore());
            QCOMPARE(faultOf(layouts("setFlags", {id, QJsonObject{{QStringLiteral("hidden"), true}}})), failed);
            QVERIFY(isAsBefore());
        }
        {
            const RefusedWrites refused(layoutFile(id));
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(layouts("save", {layout})), failed);
            QVERIFY(isAsBefore());
            QCOMPARE(faultOf(layouts("remove", {id})), failed);
            QVERIFY(isAsBefore());
        }
        QCOMPARE(modified.size(), 0);
        QJsonObject columns = layouts("get", {strip}).result.toObject();
        columns.insert(kName, QStringLiteral("Changed"));
        {
            const RefusedWrites refused(templateFile(strip));
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(layouts("save", {columns})), failed);
            QCOMPARE(faultOf(layouts("remove", {strip})), failed);
            QVERIFY(isAsBefore());
        }
        // Nothing changed, so no client hears of it.
        QTest::qWait(50);
        QCOMPARE(m_events.size(), 0);
        // The next write takes nothing of the refused ones along.
        QCOMPARE(faultOf(layouts("setFlags", {id, QJsonObject{{QStringLiteral("hidden"), true}}})), kNoFault);
        QCOMPARE(inTheFiles(id).value(kName), content.value(kName));
        QCOMPARE(faultOf(layouts("save", {layout})), kNoFault);
        QCOMPARE(modified.size(), 1);
        QCOMPARE(inTheFiles(id).value(kName), layout.value(kName));
    }

    // The name of a new template is not known, so its directory refuses it.
    void newTemplateNotWritten()
    {
        const QString strip = saved(columnTemplate());
        const QString stripFile = m_dir->filePath(QStringLiteral("strip.json"));
        QCOMPARE(faultOf(layouts("exportFile", {strip, stripFile})), kNoFault);
        const QMap<QString, QJsonValue> before = layoutsById();
        const QString directory = QFileInfo(templateFile(strip)).path();
        const QFile::Permissions permissions = QFile::permissions(directory);
        const auto clean = qScopeGuard([&] {
            QFile::setPermissions(directory, permissions);
        });
        QVERIFY(QFile::setPermissions(directory, QFile::ReadOwner | QFile::ExeOwner));
        if (QFileInfo(directory).isWritable()) {
            QSKIP("The user of this test can write in each directory.");
        }
        QCOMPARE(faultOf(layouts("duplicate", {strip})), QStringLiteral("WRITE_FAILED"));
        QCOMPARE(faultOf(layouts("importFile", {stripFile})), QStringLiteral("WRITE_FAILED"));
        QCOMPARE(layoutsById(), before);
    }

    // A zone can have its ID only once in all layouts.
    void saveWithATakenZoneId()
    {
        const auto zoneIds = [this](const QString& id) {
            QStringList ids;
            for (const QJsonValue& zone : layouts("get", {id}).result.toObject().value(kZoneList).toArray()) {
                ids.append(zone.toObject().value(kId).toString());
            }
            return ids;
        };
        const QString first = saved(zoneLayout());
        QJsonObject copy = layouts("get", {first}).result.toObject();
        copy.remove(kId);
        const QString second = saved(copy);
        const QStringList taken = zoneIds(first);
        QVERIFY(!taken.isEmpty());
        for (const QString& id : zoneIds(second)) {
            QVERIFY(!id.isEmpty() && !taken.contains(id));
        }
        QCOMPARE(zoneIds(first), taken);
    }

    // The assignments and the quick slots name the layout. When one of their files
    // refuses the write, the layout stays.
    void removeAUsedLayout()
    {
        const QString id = saved(zoneLayout());
        const QString strip = saved(columnTemplate());
        const auto entry = [](const QString& screen, const QString& mode, const QString& key, const QString& layout) {
            return QJsonObject{{QStringLiteral("screen"), screen}, {QStringLiteral("mode"), mode}, {key, layout}};
        };
        const QString snapping = QStringLiteral("snapping");
        const QString scrolling = QStringLiteral("scrolling");
        QCOMPARE(faultOf(call(Target::Assignments, QStringLiteral("apply"),
                              {QJsonValue(QJsonArray{entry(kScreenA, snapping, QStringLiteral("layout"), id),
                                                     entry(kScreenB, scrolling, kTemplateKind, strip)})})),
                 kNoFault);
        const auto slot = [](const QString& mode, const QString& layout) {
            return QJsonObject{{QStringLiteral("mode"), mode},
                               {QStringLiteral("slot"), 1},
                               {QStringLiteral("layout"), layout}};
        };
        QCOMPARE(faultOf(call(Target::Assignments, QStringLiteral("setSlots"),
                              {QJsonValue(QJsonArray{slot(snapping, id), slot(scrolling, strip)})})),
                 kNoFault);
        const QString rules = PhosphorEngineRuntime::ConfigDefaults::rulesFilePath();
        const QString slotsFile = QFileInfo(rules).dir().filePath(QStringLiteral("quicklayouts.json"));
        const QMap<QString, QJsonValue> before = layoutsById();
        const QSet<QString> files = layoutFiles();
        const QByteArray templateContent = contentOf(templateFile(strip));
        const QByteArray rulesContent = contentOf(rules);
        const QJsonValue slotsContent = call(Target::Assignments, QStringLiteral("slots")).result;
        QVERIFY(rulesContent.contains(id.toUtf8()) && rulesContent.contains(strip.toUtf8()));
        for (const QString& refusedFile : {rules, slotsFile}) {
            const RefusedWrites refused(refusedFile);
            QVERIFY(refused.isReady());
            for (const QString& layout : {id, strip}) {
                QCOMPARE(faultOf(layouts("remove", {layout})), QStringLiteral("WRITE_FAILED"));
                QCOMPARE(layoutsById(), before);
                QCOMPARE(layoutFiles(), files);
                QCOMPARE(contentOf(templateFile(strip)), templateContent);
                QCOMPARE(contentOf(rules), rulesContent);
                QCOMPARE(call(Target::Assignments, QStringLiteral("slots")).result, slotsContent);
            }
        }
        for (const QString& layout : {id, strip}) {
            QCOMPARE(faultOf(layouts("remove", {layout})), kNoFault);
            QVERIFY(!contentOf(rules).contains(layout.toUtf8()));
            QVERIFY(!contentOf(slotsFile).contains(layout.toUtf8()));
        }
    }

    void limitsOfTheAspectRatio()
    {
        QJsonObject layout = zoneLayout();
        layout.insert(QStringLiteral("minAspectRatio"), 2);
        const QString id = saved(layout);
        // The limit that is left out stays, so the other one must fit to it.
        QJsonObject other = zoneLayout();
        other.insert(kId, id);
        other.insert(QStringLiteral("maxAspectRatio"), 1.5);
        QCOMPARE(faultOf(layouts("save", {other})), QStringLiteral("INVALID_ARG layout maxAspectRatio"));
        other.insert(QStringLiteral("minAspectRatio"), 1);
        QCOMPARE(faultOf(layouts("save", {other})), kNoFault);
    }

    void saveTemplate()
    {
        IpcReply reply = layouts("save", {columnTemplate()});
        QCOMPARE(faultOf(reply), kNoFault);
        QJsonObject strip = reply.result.toObject();
        const QString id = strip.value(kId).toString();
        QCOMPARE(strip.value(kKind), QJsonValue(kTemplateKind));
        strip.insert(kName, QStringLiteral("Changed"));
        strip.insert(QStringLiteral("description"), QStringLiteral("Two"));
        strip.insert(kColumns,
                     QJsonArray{QJsonObject{{QStringLiteral("width"), 0.25}},
                                QJsonObject{{QStringLiteral("width"), 0.75}, {QStringLiteral("display"), 1}}});
        reply = layouts("save", {strip});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject(), strip);
        QCOMPARE(m_runtime->layoutManager()->scrollingTemplateStore()->templateById(QUuid::fromString(id)).name,
                 QStringLiteral("Changed"));

        const QString width = QStringLiteral("defaultColumnWidth");
        const auto defaultWidth = [](int kind, const char* key, double value) {
            return QJsonObject{{QStringLiteral("kind"), kind}, {QString::fromLatin1(key), value}};
        };
        const QList<std::tuple<QString, QJsonValue, QString>> wrong{
            {kName, QString(), kName},
            {QStringLiteral("description"), QString(501, QLatin1Char('x')), QStringLiteral("description")},
            {kColumns, QJsonArray{QJsonObject{{QStringLiteral("width"), 0.01}}}, QStringLiteral("columns[0].width")},
            {kColumns, QJsonArray{0.5}, QStringLiteral("columns[0]")},
            {QStringLiteral("presetWindowHeights"), QJsonArray{0.5, 2}, QStringLiteral("presetWindowHeights[1]")},
            {QStringLiteral("description"), QStringLiteral("x "), QStringLiteral("description")},
            {QStringLiteral("presetColumnWidths"), QJsonArray{0.5, 0.25}, QStringLiteral("presetColumnWidths[1]")},
            {QStringLiteral("presetWindowHeights"), QJsonArray{0.5, 0.505}, QStringLiteral("presetWindowHeights[1]")},
            {width, defaultWidth(4, "value", 0.5), QStringLiteral("defaultColumnWidth.kind")},
            {width, defaultWidth(0, "value", 3), QStringLiteral("defaultColumnWidth.value")},
            {width, defaultWidth(1, "value", 0.5), QStringLiteral("defaultColumnWidth.value")},
            {width, defaultWidth(3, "presetIndex", 2), QStringLiteral("defaultColumnWidth.presetIndex")},
            {kZoneList, QJsonArray(), kZoneList},
            {kKind, QString(LayoutKind::Zones), kKind},
        };
        for (const auto& [key, value, path] : wrong) {
            QJsonObject bad = strip;
            bad.insert(key, value);
            QCOMPARE(faultOf(layouts("save", {bad})), QStringLiteral("INVALID_ARG layout %1").arg(path));
            QCOMPARE(layouts("get", {id}).result.toObject(), strip);
        }
    }

    // The script of an algorithm stays, and its settings change.
    void saveAlgorithm()
    {
        const QJsonObject before = layouts("get", {kBsp}).result.toObject();
        QJsonObject algorithm = before;
        algorithm.insert(QStringLiteral("zonePadding"), 3);
        algorithm.insert(QStringLiteral("usePerSideOuterGap"), true);
        algorithm.insert(QStringLiteral("outerGapLeft"), 5);
        algorithm.insert(QStringLiteral("overlayDisplayMode"), 1);
        algorithm.insert(QStringLiteral("allowedDesktops"), QJsonArray{1, 3});
        QCOMPARE(faultOf(layouts("setFlags", {kBsp, QJsonObject{{QStringLiteral("hidden"), true}}})), kNoFault);
        IpcReply reply = layouts("save", {algorithm});
        QCOMPARE(faultOf(reply), kNoFault);
        algorithm.insert(QStringLiteral("hiddenFromSelector"), true);
        QCOMPARE(reply.result.toObject(), algorithm);
        QCOMPARE(m_runtime->layoutManager()->loadAutotileOverrides(QStringLiteral("bsp")).size(), 6);

        const auto save = [this](const QString& key, const QJsonValue& value) {
            return layouts("save", {QJsonObject{{kId, kBsp}, {key, value}}});
        };
        for (const auto& [key, value] : QList<std::pair<QString, QJsonValue>>{{kName, QStringLiteral("Mine")},
                                                                              {kZoneList, QJsonArray()},
                                                                              {QStringLiteral("autoAssign"), true}}) {
            reply = save(key, value);
            QCOMPARE(faultOf(reply), QStringLiteral("READ_ONLY"));
            QCOMPARE(reply.errorDetail.value(QLatin1StringView("path")), QJsonValue(key));
        }
        QCOMPARE(faultOf(save(QStringLiteral("zonePadding"), -3)), QStringLiteral("INVALID_ARG layout zonePadding"));
        QCOMPARE(faultOf(save(QStringLiteral("zonePading"), 3)), QStringLiteral("INVALID_ARG layout zonePading"));
        QCOMPARE(layouts("get", {kBsp}).result.toObject(), algorithm);
        // Without them, the settings go back, and the flag stays.
        QCOMPARE(faultOf(layouts("save", {QJsonObject{{kId, kBsp}}})), kNoFault);
        QJsonObject hidden = before;
        hidden.insert(QStringLiteral("hiddenFromSelector"), true);
        QCOMPARE(layouts("get", {kBsp}).result.toObject(), hidden);
    }

    void setFlags()
    {
        const QString id = saved(zoneLayout());
        const QString strip = saved(columnTemplate());
        const QString hidden = QStringLiteral("hidden");
        const QString autoAssign = QStringLiteral("autoAssign");
        const QString aspectRatio = QStringLiteral("aspectRatio");
        const IpcReply reply =
            layouts("setFlags",
                    {id, QJsonObject{{hidden, true}, {autoAssign, true}, {aspectRatio, QStringLiteral("portrait")}}});
        QCOMPARE(faultOf(reply), kNoFault);
        const QJsonObject row = reply.result.toObject();
        QCOMPARE(row.value(kId), QJsonValue(id));
        QCOMPARE(row.value(hidden), QJsonValue(true));
        QCOMPARE(row.value(autoAssign), QJsonValue(true));
        QCOMPARE(row.value(aspectRatio), QJsonValue(QStringLiteral("portrait")));
        QVERIFY(layouts("list").result.toArray().contains(row));
        QCOMPARE(layouts("setFlags", {id, QJsonObject()}).result.toObject(), row);

        const QList<std::pair<QString, QJsonObject>> wrong{
            {id, {{hidden, 1}}},
            {id, {{hidden, false}, {QStringLiteral("hiden"), true}}},
            {id, {{hidden, false}, {aspectRatio, QStringLiteral("wide")}}},
            {id, {{aspectRatio, 1}}},
            {kBsp, {{autoAssign, true}}},
            {strip, {{hidden, true}}},
        };
        for (const auto& [layout, flags] : wrong) {
            QCOMPARE(faultOf(layouts("setFlags", {layout, flags})).section(QLatin1Char(' '), 0, 1),
                     QStringLiteral("INVALID_ARG flags"));
        }
        QVERIFY(layouts("list").result.toArray().contains(row));
        // The aspect ratio is in the other file. All three are one write.
        {
            const RefusedWrites refused(layoutFile(id));
            QVERIFY(refused.isReady());
            QCOMPARE(
                faultOf(layouts(
                    "setFlags",
                    {id, QJsonObject{{hidden, false}, {autoAssign, false}, {aspectRatio, QStringLiteral("any")}}})),
                QStringLiteral("WRITE_FAILED"));
        }
        QVERIFY(layouts("list").result.toArray().contains(row));
        QCOMPARE(faultOf(layouts("setFlags", {QStringLiteral("x"), QJsonObject()})), QStringLiteral("NO_LAYOUT"));
    }

    void duplicateAndRemove()
    {
        const QString id = saved(zoneLayout(QString(40, QLatin1Char('x'))));
        const QString strip = saved(columnTemplate());
        for (const QString& source : {id, strip}) {
            const IpcReply reply = layouts("duplicate", {source});
            QCOMPARE(faultOf(reply), kNoFault);
            const QJsonObject copy = reply.result.toObject();
            const QString copyId = copy.value(kId).toString();
            QVERIFY(copyId != source);
            const QString name = copy.value(kName).toString();
            QVERIFY(name.size() <= 40 && name.endsWith(PhosphorZones::LayoutRegistry::duplicateNameSuffix()));
            QCOMPARE(copy.value(kKind), layouts("get", {source}).result.toObject().value(kKind));
            const IpcReply removed = layouts("remove", {copyId});
            QCOMPARE(faultOf(removed), kNoFault);
            QCOMPARE(faultOf(layouts("get", {copyId})), QStringLiteral("NO_LAYOUT"));
            QCOMPARE(faultOf(layouts("remove", {copyId})), QStringLiteral("NO_LAYOUT"));
            QCOMPARE(faultOf(layouts("duplicate", {copyId})), QStringLiteral("NO_LAYOUT"));
        }
        for (const char* const function : {"duplicate", "remove"}) {
            QCOMPARE(faultOf(layouts(function, {kBsp})), QStringLiteral("READ_ONLY"));
        }
    }

    // A change of a layout of the program makes a file of the user, and remove() takes
    // that away again.
    void systemLayout()
    {
        const QString id = QStringLiteral("{5a4a5a4a-0000-4000-8000-000000000001}");
        QJsonObject file = zoneLayout(QStringLiteral("Bundled"));
        file.insert(kId, id);
        const QString directory = m_dataDir.path() + QStringLiteral("/phosphor-works/layouts");
        QVERIFY(QDir().mkpath(directory));
        const QString path = directory + QStringLiteral("/bundled.json");
        QVERIFY(PhosphorZones::LayoutRegistry::writeJsonFile(path, file));
        const auto clean = qScopeGuard([&path] {
            QFile::remove(path);
        });
        m_runtime->layoutManager()->loadLayouts();
        const QJsonObject before = layouts("get", {id}).result.toObject();
        QCOMPARE(before.value(kName), file.value(kName));
        QCOMPARE(faultOf(layouts("remove", {id})), QStringLiteral("READ_ONLY"));

        QJsonObject layout = before;
        layout.insert(kName, QStringLiteral("Mine"));
        {
            const RefusedWrites refused(layoutFile(id));
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(layouts("save", {layout})), QStringLiteral("WRITE_FAILED"));
        }
        QCOMPARE(layouts("get", {id}).result.toObject(), before);
        QCOMPARE(faultOf(layouts("remove", {id})), QStringLiteral("READ_ONLY"));

        IpcReply reply = layouts("save", {layout});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject().value(kName), layout.value(kName));
        // `get` tells where it comes from, and that goes back in too.
        QVERIFY(reply.result.toObject().contains(QLatin1StringView("systemSourcePath")));
        QCOMPARE(faultOf(layouts("save", {reply.result.toObject()})), kNoFault);
        QVERIFY(QFile::exists(layoutFile(id)));
        QCOMPARE(faultOf(layouts("remove", {id})), kNoFault);
        QCOMPARE(layouts("get", {id}).result.toObject().value(kName), before.value(kName));
        QVERIFY(!QFile::exists(layoutFile(id)));
        // A switch alone makes no file of the user.
        QCOMPARE(
            faultOf(layouts("setFlags",
                            {id, QJsonObject{{QStringLiteral("hidden"), true}, {QStringLiteral("autoAssign"), true}}})),
            kNoFault);
        QVERIFY(!QFile::exists(layoutFile(id)));
    }

    void systemTemplate()
    {
        const QString id = QStringLiteral("{5a4a5a4a-0000-4000-8000-000000000002}");
        QJsonObject file = columnTemplate(QStringLiteral("Bundled strip"));
        file.insert(kId, id);
        const QString user = templateFile(id);
        const QString directory =
            m_dataDir.path() + QStringLiteral("/phosphor-works/") + QFileInfo(user).dir().dirName();
        QVERIFY(QDir().mkpath(directory));
        const QString path = directory + QStringLiteral("/bundled.json");
        QVERIFY(PhosphorZones::LayoutRegistry::writeJsonFile(path, file));
        auto* const templates = m_runtime->layoutManager()->scrollingTemplateStore();
        const auto clean = qScopeGuard([&path] {
            QFile::remove(path);
        });
        templates->loadTemplates();
        const QJsonObject before = layouts("get", {id}).result.toObject();
        QCOMPARE(before.value(kName), file.value(kName));
        QCOMPARE(faultOf(layouts("remove", {id})), QStringLiteral("READ_ONLY"));
        QJsonObject strip = before;
        strip.insert(kName, QStringLiteral("Mine"));
        QCOMPARE(faultOf(layouts("save", {strip})), kNoFault);
        QVERIFY(QFile::exists(user));
        QCOMPARE(faultOf(layouts("remove", {id})), kNoFault);
        QVERIFY(!QFile::exists(user));
        QCOMPARE(layouts("get", {id}).result.toObject().value(kName), before.value(kName));
    }

    void files()
    {
        const QString id = saved(zoneLayout());
        const QString strip = saved(columnTemplate());
        const QString path = m_dir->filePath(QStringLiteral("x.json"));
        for (const QString& source : {id, strip}) {
            QCOMPARE(faultOf(layouts("exportFile", {source, path})), kNoFault);
            const IpcReply reply = layouts("importFile", {path});
            QCOMPARE(faultOf(reply), kNoFault);
            const QJsonObject copy = reply.result.toObject();
            const QJsonObject original = layouts("get", {source}).result.toObject();
            QVERIFY(copy.value(kId) != original.value(kId));
            QCOMPARE(copy.value(kName), original.value(kName));
            QCOMPARE(copy.value(kKind), original.value(kKind));
        }
        // An ID that is free stays.
        QCOMPARE(faultOf(layouts("exportFile", {id, path})), kNoFault);
        QCOMPARE(faultOf(layouts("remove", {id})), kNoFault);
        QCOMPARE(layouts("importFile", {path}).result.toObject().value(kId), QJsonValue(id));

        const QMap<QString, QJsonValue> before = layoutsById();
        const QString error = QStringLiteral("FILE_ERROR");
        QCOMPARE(faultOf(layouts("importFile", {QStringLiteral("x.json")})), QStringLiteral("INVALID_ARG path"));
        QCOMPARE(faultOf(layouts("importFile", {QStringLiteral("~/x.json")})), QStringLiteral("INVALID_ARG path"));
        QCOMPARE(faultOf(layouts("importFile", {m_dir->filePath(QStringLiteral("none.json"))})), error);
        QCOMPARE(faultOf(layouts("importFile", {m_dir->path()})), error);
        QCOMPARE(faultOf(layouts("importFile", {QStringLiteral("/dev/zero")})), error);
        const QJsonObject noZones{{kName, QStringLiteral("x")}, {kId, id}, {kZoneList, QJsonArray()}};
        const QJsonObject noName{{kColumns, QJsonArray()}};
        const QJsonObject onlySpaces{{kColumns, QJsonArray()}, {kName, QStringLiteral("  ")}};
        const QJsonObject noColumns{{kColumns, 1}, {kName, QStringLiteral("x")}};
        QJsonObject spaces = zoneLayout(QStringLiteral("  "));
        spaces.insert(kId, QUuid::createUuid().toString());
        for (const QJsonObject& content : {QJsonObject(), noZones, noName, onlySpaces, noColumns, spaces}) {
            QVERIFY(PhosphorZones::LayoutRegistry::writeJsonFile(path, content));
            QCOMPARE(faultOf(layouts("importFile", {path})), error);
        }
        const QString large = m_dir->filePath(QStringLiteral("large.json"));
        {
            QFile file(large);
            QVERIFY(file.open(QIODevice::WriteOnly) && file.resize(16 * 1024 * 1024 + 1));
        }
        QCOMPARE(faultOf(layouts("importFile", {large})), error);
        QCOMPARE(layoutsById(), before);

        QCOMPARE(faultOf(layouts("exportFile", {kBsp, path})), QStringLiteral("INVALID_ARG id"));
        QCOMPARE(faultOf(layouts("exportFile", {id, QStringLiteral("x.json")})), QStringLiteral("INVALID_ARG path"));
        QCOMPARE(faultOf(layouts("exportFile", {id, m_dir->filePath(QStringLiteral("none/x.json"))})), error);
        QCOMPARE(faultOf(layouts("exportFile", {QStringLiteral("x"), path})), QStringLiteral("NO_LAYOUT"));
    }

    // As the loader does with each file: a long name is cut, and a wrong value is
    // repaired. What `get` adds does not come along.
    void importRepairs()
    {
        const QString path = m_dir->filePath(QStringLiteral("x.json"));
        const QString longName(50, QLatin1Char('x'));
        QJsonObject layout = zoneLayout(longName);
        layout.insert(kId, QUuid::createUuid().toString());
        layout.insert(kKind, QString(LayoutKind::Zones));
        layout.insert(QStringLiteral("isSystem"), false);
        layout.insert(QStringLiteral("systemSourcePath"), path);
        layout.insert(QStringLiteral("hiddenFromSelector"), true);
        layout.insert(QStringLiteral("allowedScreens"), QJsonArray{kScreenA});
        QJsonObject strip = columnTemplate(longName);
        strip.insert(QStringLiteral("isSystem"), true);
        strip.insert(QStringLiteral("presetColumnWidths"), QJsonArray{0.5, 0.25});
        for (const QJsonObject& content : {layout, strip}) {
            QVERIFY(PhosphorZones::LayoutRegistry::writeJsonFile(path, content));
            const IpcReply reply = layouts("importFile", {path});
            QCOMPARE(faultOf(reply), kNoFault);
            const QJsonObject imported = reply.result.toObject();
            QCOMPARE(imported.value(kName), QJsonValue(longName.first(40)));
            QCOMPARE(imported.value(kKind), content.value(kKind));
            for (const char* const gone : {"systemSourcePath", "hiddenFromSelector", "allowedScreens"}) {
                QVERIFY2(!imported.contains(QLatin1StringView(gone)), gone);
            }
            const QString id = imported.value(kId).toString();
            QCOMPARE(faultOf(layouts("remove", {id})), kNoFault);
            QCOMPARE(faultOf(layouts("get", {id})), QStringLiteral("NO_LAYOUT"));
        }
    }

    // The file of a layout can have each name, and there can be two of them.
    void fileWithAnotherName()
    {
        const QString id = saved(zoneLayout());
        const QDir directory(m_runtime->layoutManager()->layoutDirectory());
        const QString own = directory.filePath(QStringLiteral("a-hand-made.json"));
        QVERIFY(QFile::rename(layoutFile(id), own));
        m_runtime->layoutManager()->loadLayouts();
        QJsonObject layout = layouts("get", {id}).result.toObject();
        layout.insert(kName, QStringLiteral("Changed"));
        QCOMPARE(faultOf(layouts("save", {layout})), kNoFault);
        QVERIFY(!QFile::exists(layoutFile(id)));
        QCOMPARE(inTheFiles(id).value(kName), layout.value(kName));

        const QString copy = directory.filePath(QStringLiteral("b-copy.json"));
        QVERIFY(QFile::copy(own, copy));
        QCOMPARE(faultOf(layouts("remove", {id})), kNoFault);
        QVERIFY(!QFile::exists(own) && !QFile::exists(copy));
        m_runtime->layoutManager()->loadLayouts();
        QCOMPARE(faultOf(layouts("get", {id})), QStringLiteral("NO_LAYOUT"));
    }

    // As with the rules, a write reads a repaired file, also while the host holds the
    // reload of the files.
    void writeAfterARepair()
    {
        const QString id = saved(zoneLayout());
        const auto setHidden = [this](const QString& layout, bool hidden) {
            return faultOf(layouts("setFlags", {layout, QJsonObject{{QStringLiteral("hidden"), hidden}}}));
        };
        QCOMPARE(setHidden(id, true), kNoFault);
        const QByteArray good = contentOf(settingsPath());
        const auto replace = [](const QByteArray& content) {
            QFile file(settingsPath());
            return file.open(QIODevice::WriteOnly) && file.write(content) == content.size();
        };
        QVERIFY(replace("{ broken"));
        // The engine sees the broken file, and it reads no file by itself after that.
        m_runtime->layoutManager()->reloadChangedFiles();
        QVERIFY(m_runtime->layoutManager()->layoutSettingsLoadFailed());
        m_runtime->setFileReloadEnabled(false);
        QCOMPARE(setHidden(id, false), QStringLiteral("WRITE_FAILED"));
        QCOMPARE(setHidden(kBsp, true), QStringLiteral("WRITE_FAILED"));
        QVERIFY(replace(good));
        QCOMPARE(setHidden(id, false), kNoFault);
        QCOMPARE(setHidden(kBsp, true), kNoFault);
        QVERIFY(!inTheFiles(id).contains(QLatin1StringView("hiddenFromSelector")));
    }

    // As before, with a layout whose object the read replaces.
    void copyAndSwitchAfterARepair()
    {
        const QString id = saved(zoneLayout());
        const QString padding = QStringLiteral("zonePadding");
        const auto replace = [](const QByteArray& content) {
            QFile file(settingsPath());
            return QDir().mkpath(QFileInfo(settingsPath()).path()) && file.open(QIODevice::WriteOnly)
                && file.write(content) == content.size();
        };
        const auto repairWith = [&](int value) {
            m_runtime->setFileReloadEnabled(true);
            if (!replace("{ broken")) {
                return false;
            }
            m_runtime->layoutManager()->reloadChangedFiles();
            const bool isBroken = m_runtime->layoutManager()->layoutSettingsLoadFailed();
            m_runtime->setFileReloadEnabled(false);
            return isBroken && replace(QJsonDocument(QJsonObject{{id, QJsonObject{{padding, value}}}}).toJson());
        };
        QVERIFY(repairWith(7));
        const IpcReply copy = layouts("duplicate", {id});
        QCOMPARE(faultOf(copy), kNoFault);
        QCOMPARE(copy.result.toObject().value(padding).toInt(), 7);
        QCOMPARE(layouts("get", {id}).result.toObject().value(padding).toInt(), 7);

        QVERIFY(repairWith(8));
        const QJsonObject hide{{QStringLiteral("hidden"), true}};
        QSignalSpy listed(m_runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::layoutListChanged);
        {
            // The list has the padding of the file now, although the write fails.
            const RefusedWrites refused(settingsPath());
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(layouts("setFlags", {id, hide})), QStringLiteral("WRITE_FAILED"));
        }
        QVERIFY(listed.size() > 0);
        QCOMPARE(faultOf(layouts("setFlags", {id, hide})), kNoFault);
        QCOMPARE(inTheFiles(id).value(padding).toInt(), 8);
    }

    void writeKeepsWhatARepairAdded_data()
    {
        QTest::addColumn<bool>("isSave");
        QTest::newRow("a switch") << false;
        QTest::newRow("the settings") << true;
    }

    // The first write after a repair starts from what the file has now.
    void writeKeepsWhatARepairAdded()
    {
        QFETCH(bool, isSave);
        const QString padding = QStringLiteral("zonePadding");
        const QString hidden = QStringLiteral("hiddenFromSelector");
        const auto replace = [](const QByteArray& content) {
            QFile file(settingsPath());
            return QDir().mkpath(QFileInfo(settingsPath()).path()) && file.open(QIODevice::WriteOnly)
                && file.write(content) == content.size();
        };
        QVERIFY(replace("{ broken"));
        m_runtime->layoutManager()->reloadChangedFiles();
        QVERIFY(m_runtime->layoutManager()->layoutSettingsLoadFailed());
        m_runtime->setFileReloadEnabled(false);
        const QJsonObject repaired{{kBsp, QJsonObject{{padding, 7}, {hidden, isSave}}}};
        QVERIFY(replace(QJsonDocument(repaired).toJson()));
        if (isSave) {
            QCOMPARE(faultOf(layouts("save", {QJsonObject{{kId, kBsp}, {padding, 9}}})), kNoFault);
        } else {
            QCOMPARE(faultOf(layouts("setFlags", {kBsp, QJsonObject{{QStringLiteral("hidden"), true}}})), kNoFault);
        }
        const QJsonObject now = QJsonDocument::fromJson(contentOf(settingsPath())).object().value(kBsp).toObject();
        QCOMPARE(now.value(padding).toInt(), isSave ? 9 : 7);
        QCOMPARE(now.value(hidden), QJsonValue(true));
    }

    void edit()
    {
        const QString id = saved(zoneLayout());
        const QString strip = saved(columnTemplate());
        const QString editor(Capability::Editor);
        QVERIFY(!currentStatus()->capabilities.contains(editor));
        QCOMPARE(faultOf(layouts("edit")), QStringLiteral("NO_EDITOR"));
        RecordedApps apps;
        m_runtime->setHostApps(&apps);
        const auto clean = qScopeGuard([this] {
            m_runtime->setHostApps(nullptr);
        });
        QVERIFY(currentStatus()->capabilities.contains(editor));
        for (const QJsonArray& args :
             {QJsonArray(), QJsonArray{QString(), kScreenA}, QJsonArray{id, kScreenA}, QJsonArray{kBsp},
              QJsonArray{strip}, QJsonArray{QString(), QString(), kTemplateKind}}) {
            QCOMPARE(faultOf(layouts("edit", args)), kNoFault);
        }
        QCOMPARE(apps.requests,
                 QStringList({QStringLiteral("///"), kScreenA + QStringLiteral("///"),
                              kScreenA + QLatin1Char('/') + id + QStringLiteral("//"),
                              QLatin1Char('/') + kBsp + QStringLiteral("//"),
                              QStringLiteral("//") + strip + QLatin1Char('/'), QStringLiteral("///new")}));
        apps.requests.clear();
        QCOMPARE(faultOf(layouts("edit", {QStringLiteral("x")})), QStringLiteral("NO_LAYOUT"));
        QCOMPARE(faultOf(layouts("edit", {id, QStringLiteral("x")})), QStringLiteral("NO_SCREEN"));
        QCOMPARE(faultOf(layouts("edit", {id, QString(), kTemplateKind})), QStringLiteral("INVALID_ARG kind"));
        QCOMPARE(faultOf(layouts("edit", {QString(), QString(), QString(LayoutKind::Zones)})),
                 QStringLiteral("INVALID_ARG kind"));
        QVERIFY(apps.requests.isEmpty());
        apps.isWorking = false;
        QCOMPARE(faultOf(layouts("edit", {id})), QStringLiteral("NO_EDITOR"));
    }

private:
    IpcReply layouts(const char* function, const QJsonArray& args = {})
    {
        return call(Target::Layouts, QString::fromLatin1(function), args);
    }
    /// The rows of `list`. The order of two layouts with the same name can change when the
    /// registry reads the files again.
    QMap<QString, QJsonValue> layoutsById()
    {
        QMap<QString, QJsonValue> result;
        const QJsonArray rows = layouts("list").result.toArray();
        for (const QJsonValue& row : rows) {
            result.insert(row.toObject().value(kId).toString(), row);
        }
        return result;
    }
    /// The ID of a new layout.
    QString saved(const QJsonObject& layout)
    {
        return layouts("save", {layout}).result.toObject().value(kId).toString();
    }
    QStringList zoneIds(const QString& layout) const
    {
        QStringList result;
        const auto zones = m_runtime->layoutManager()->layoutById(QUuid::fromString(layout))->zones();
        for (const PhosphorZones::Zone* const zone : zones) {
            result.append(zone->id().toString());
        }
        return result;
    }
    static QString fileName(const QString& id)
    {
        return QUuid::fromString(id).toString(QUuid::WithoutBraces) + QStringLiteral(".json");
    }
    QString layoutFile(const QString& id) const
    {
        return QDir(m_runtime->layoutManager()->layoutDirectory()).filePath(fileName(id));
    }
    QString templateFile(const QString& id) const
    {
        return QDir(m_runtime->layoutManager()->scrollingTemplateStore()->userTemplateDirectory())
            .filePath(fileName(id));
    }
    static QString settingsPath()
    {
        return QFileInfo(PhosphorEngineRuntime::ConfigDefaults::rulesFilePath())
            .dir()
            .filePath(QStringLiteral("layout-settings.json"));
    }
    static QByteArray contentOf(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    /// The names and contents of the layout files.
    QSet<QString> layoutFiles() const
    {
        const QDir directory(m_runtime->layoutManager()->layoutDirectory());
        QSet<QString> result;
        const QStringList names = directory.entryList({QStringLiteral("*.json")}, QDir::Files);
        for (const QString& name : names) {
            result.insert(name + QString::fromUtf8(contentOf(directory.filePath(name))));
        }
        return result;
    }
    /// The layout as a new process reads it, in the form of `get`.
    QJsonObject inTheFiles(const QString& id) const
    {
        PhosphorRules::RuleStore rules(PhosphorEngineRuntime::ConfigDefaults::rulesFilePath());
        PhosphorZones::LayoutRegistry other(&rules, QStringLiteral("phosphor-works/layouts"));
        other.loadLayouts();
        const PhosphorZones::Layout* const layout = other.layoutById(QUuid::fromString(id));
        QJsonObject result = layout ? layout->toJson() : QJsonObject();
        result.insert(kKind, QString(LayoutKind::Zones));
        return result;
    }
};

} // namespace

QTEST_MAIN(TestPlacementIpcLayouts)
#include "test_placement_ipc_layouts.moc"
