// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The functions that change the assignments and the rules, as a client on a socket
// calls them.

#include "placementipcfixture.h"

#include <PhosphorFsLoader/FileLock.h>
#include <PhosphorIdentity/VirtualScreenId.h>
#include <PhosphorIpc/IpcProtocol.h>
#include <PhosphorTileEngine/AutotileConfig.h>
#include <PhosphorTileEngine/AutotileEngine.h>

#include <QFile>
#include <QFileInfo>

#include <algorithm>
#include <chrono>
#include <functional>

using namespace PlacementIpcTest;

namespace {

using PhosphorRules::MatchExpression;
using EngineMode = PhosphorZones::AssignmentEntry::Mode;

class TestPlacementIpcEdits : public Fixture
{
    Q_OBJECT

private Q_SLOTS:
    void locked()
    {
        QStringList allowed;
        for (const QLatin1StringView target : {Target::Assignments, Target::Rules}) {
            const QList<PhosphorIpc::IpcFunctionInfo> functions = m_router->functionInfo(QString(target));
            for (const PhosphorIpc::IpcFunctionInfo& function : functions) {
                QVERIFY(function.lockClass);
                if (function.lockClass != PhosphorIpc::IpcLockClass::Refused) {
                    allowed.append(target + QLatin1Char('.') + function.name);
                }
            }
        }
        allowed.sort();
        QCOMPARE(allowed,
                 QStringList({QStringLiteral("assignments.list"), QStringLiteral("assignments.resolve"),
                              QStringLiteral("assignments.slots"), QStringLiteral("assignments.states"),
                              QStringLiteral("rules.status")}));
        m_host->setSessionLocked(true);
        const QString code = QStringLiteral("SESSION_LOCKED");
        const QJsonArray noChanges{QJsonValue(QJsonArray())};
        QCOMPARE(assignments("apply", noChanges).errorCode, code);
        QCOMPARE(assignments("setSlots", noChanges).errorCode, code);
        QCOMPARE(assignments("applySlot", {QStringLiteral("snapping"), 1}).errorCode, code);
        QCOMPARE(rules("save", {QJsonObject()}).errorCode, code);
        QCOMPARE(rules("setEnabled", {QStringLiteral("x"), true}).errorCode, code);
        QCOMPARE(rules("remove", {QStringLiteral("x")}).errorCode, code);
    }

    /// The message tells of the other program only when its lock is the reason.
    void aFileInUseIsTheReason()
    {
        const QString layout = addLayout();
        const QString bsp = QStringLiteral("autotile:bsp");
        const QJsonArray set{QJsonObject{{kMode, kTiling}, {QStringLiteral("slot"), 1}, {kLayout, bsp}}};
        QCOMPARE(faultOf(setSlots(set)), kNoFault);
        useMode(kScreenA, EngineMode::Snapping, layout);
        // The rule is off, because it would lock the layout of the screen for the other calls.
        QJsonObject rule = lockRule();
        rule.insert(QStringLiteral("enabled"), false);
        const IpcReply saved = rules("save", {rule});
        QCOMPARE(faultOf(saved), kNoFault);
        const QString id = saved.result.toObject().value(QLatin1StringView("id")).toString();

        const QJsonArray changes{QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kTiling}}};
        const QJsonArray slotChanges{QJsonObject{{kMode, kTiling}, {QStringLiteral("slot"), 1}, {kClear, true}}};
        const QString noRules = QStringLiteral("the rules were not written");
        struct Write
        {
            std::function<IpcReply()> run;
            QString path;
            QString otherReason;
        };
        const QList<Write> writes{
            {[&] {
                 return rules("save", {rule});
             },
             rulesPath(), noRules},
            {[&] {
                 return rules("setEnabled", {id, true});
             },
             rulesPath(), noRules},
            {[&] {
                 return rules("remove", {id});
             },
             rulesPath(), noRules},
            {[&] {
                 return applyChanges(changes);
             },
             rulesPath(), noRules},
            {[&] {
                 return assignments("applySlot", {kTiling, 1, kScreenA});
             },
             rulesPath(), noRules},
            {[&] {
                 return assignments("choose", {kScreenA, 1, QString(), kTiling, bsp});
             },
             rulesPath(), QStringLiteral("the desktop 1 of '%1' cannot have the mode 'tiling'").arg(kScreenA)},
            {[&] {
                 return setSlots(slotChanges);
             },
             slotsPath(), QStringLiteral("the number keys were not written")},
        };
        const PhosphorFsLoader::FileLock::ScopedTimeout noWait(std::chrono::milliseconds::zero());
        for (const Write& write : writes) {
            {
                const auto other = PhosphorFsLoader::FileLock::acquire(write.path);
                QVERIFY(other.isLocked());
                const IpcReply reply = write.run();
                QCOMPARE(reply.errorCode, QStringLiteral("WRITE_FAILED"));
                QCOMPARE(reply.errorMessage, QStringLiteral("Another program uses %1 now. Try again").arg(write.path));
            }
            const RefusedWrites refused(write.path);
            QVERIFY(refused.isReady());
            const IpcReply reply = write.run();
            QCOMPARE(reply.errorCode, QStringLiteral("WRITE_FAILED"));
            QCOMPARE(reply.errorMessage, write.otherReason);
        }
        for (const Write& write : writes) {
            QCOMPARE(faultOf(write.run()), kNoFault);
        }
    }

    // One list can set, change the mode and clear.
    void apply()
    {
        const QString layout = addLayout();
        const QString columns = addTemplate();
        useMode(kScreenB, EngineMode::Snapping, layout);
        subscribe(Target::Assignments, Event::Changed);
        m_events.clear();
        const IpcReply reply =
            applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, layout}},
                          QJsonObject{{QStringLiteral("screen"), kScreenA},
                                      {QStringLiteral("desktop"), 2},
                                      {kMode, kTiling},
                                      {kLayout, QStringLiteral("autotile:bsp")}},
                          QJsonObject{{QStringLiteral("screen"), kScreenA},
                                      {QStringLiteral("desktop"), 3},
                                      {QStringLiteral("activity"), QStringLiteral("home")},
                                      {kMode, QStringLiteral("scrolling")},
                                      {QStringLiteral("template"), columns}},
                          QJsonObject{{QStringLiteral("screen"), kScreenB}, {kClear, true}}});
        QCOMPARE(faultOf(reply), kNoFault);
        const QList<AssignmentInfo> expected{
            {.screen = kScreenA,
             .desktop = 0,
             .activity = {},
             .mode = kSnapping,
             .layout = layout,
             .templateId = {},
             .source = kSaved},
            {.screen = kScreenA,
             .desktop = 2,
             .activity = {},
             .mode = kTiling,
             .layout = QStringLiteral("autotile:bsp"),
             .templateId = {},
             .source = kSaved},
            {.screen = kScreenA,
             .desktop = 3,
             .activity = QStringLiteral("home"),
             .mode = QStringLiteral("scrolling"),
             .layout = {},
             .templateId = columns,
             .source = kSaved},
        };
        QCOMPARE(listed(), expected);
        QCOMPARE(storedRules().size(), 3);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(reply.result.toObject().value(QLatin1StringView("revision")),
                 m_events.constFirst().second.value(QLatin1StringView("revision")));
        // What `list` gives goes back in, without the source.
        QJsonArray again;
        const QJsonArray entries = assignments("list").result.toArray();
        for (const QJsonValue& entry : entries) {
            QJsonObject change = entry.toObject();
            change.remove(QLatin1StringView("source"));
            again.append(change);
        }
        QCOMPARE(faultOf(applyChanges(again)), kNoFault);
        QCOMPARE(listed(), expected);
    }

    void applyBadChange_data()
    {
        QTest::addColumn<QJsonObject>("change");
        QTest::addColumn<QString>("path");
        const QString screen = QStringLiteral("screen");
        const QString desktop = QStringLiteral("desktop");
        const QString activity = QStringLiteral("activity");
        const QString columns = QStringLiteral("template");
        const QString gone = QUuid::createUuid().toString();
        const QJsonObject valid{{screen, kScreenB}, {kMode, kTiling}};
        const auto with = [&valid](const QString& key, const QJsonValue& value) {
            QJsonObject change = valid;
            change.insert(key, value);
            return change;
        };
        const auto scrolling = [&](const QString& key, const QJsonValue& value) {
            QJsonObject change = with(key, value);
            change.insert(kMode, QStringLiteral("scrolling"));
            return change;
        };
        const auto snapping = [&](const QString& key, const QJsonValue& value) {
            QJsonObject change = with(key, value);
            change.insert(kMode, kSnapping);
            return change;
        };
        QTest::newRow("no screen") << QJsonObject{{kMode, kTiling}} << screen;
        QTest::newRow("screen gone") << with(screen, QStringLiteral("none")) << screen;
        QTest::newRow("desktop 0") << with(desktop, 0) << desktop;
        QTest::newRow("desktop as a text") << with(desktop, QStringLiteral("1")) << desktop;
        QTest::newRow("desktop gone") << with(desktop, 9) << desktop;
        QTest::newRow("activity gone") << with(activity, QStringLiteral("none")) << activity;
        QTest::newRow("activity empty") << with(activity, QString()) << activity;
        QTest::newRow("no mode") << QJsonObject{{screen, kScreenB}} << kMode;
        QTest::newRow("mode unknown") << with(kMode, QStringLiteral("autotile")) << kMode;
        QTest::newRow("algorithm gone") << with(kLayout, QStringLiteral("autotile:none-such")) << kLayout;
        QTest::newRow("layout empty") << with(kLayout, QString()) << kLayout;
        QTest::newRow("layout gone") << snapping(kLayout, gone) << kLayout;
        QTest::newRow("algorithm as a layout") << snapping(kLayout, QStringLiteral("autotile:bsp")) << kLayout;
        QTest::newRow("template gone") << scrolling(columns, gone) << columns;
        QTest::newRow("template in another mode") << with(columns, QStringLiteral("none")) << columns;
        QTest::newRow("layout for a strip") << scrolling(kLayout, QStringLiteral("none")) << kLayout;
        QTest::newRow("unknown member") << with(QStringLiteral("tempalte"), 1) << QStringLiteral("tempalte");
        QTest::newRow("clear as a number") << with(kClear, 1) << kClear;
        QTest::newRow("clear with a mode") << with(kClear, true) << kMode;
        QTest::newRow("the same context") << QJsonObject{{screen, kScreenA}, {kClear, true}} << QString();
    }

    // One bad change refuses all of them, saved or not.
    void applyBadChange()
    {
        QFETCH(QJsonObject, change);
        QFETCH(QString, path);
        const QString layout = addLayout();
        useMode(kScreenA, EngineMode::Snapping, layout);
        const QList<AssignmentInfo> before = listed();
        const QByteArray file = rulesFile();
        QSignalSpy assigned(m_runtime->layoutManager(), &PhosphorZones::LayoutRegistry::layoutAssigned);
        const QJsonArray changes{QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kTiling}}, change};
        for (const bool sessionOnly : {false, true}) {
            const IpcReply reply = applyChanges(changes, sessionOnly);
            QCOMPARE(faultOf(reply), QStringLiteral("INVALID_ARG changes 1 %1").arg(path).trimmed());
            QCOMPARE(listed(), before);
            QCOMPARE(rulesFile(), file);
            QCOMPARE(assigned.size(), 0);
        }
    }

    // The assignment of a desktop that is gone can still go away.
    void clearWhatIsGone()
    {
        PhosphorZones::AssignmentEntry entry;
        entry.mode = EngineMode::Autotile;
        m_runtime->layoutManager()->setAssignmentEntryDirect(QStringLiteral("Old:Monitor:1"), 9, QStringLiteral("x"),
                                                             entry);
        QCOMPARE(listed().size(), 1);
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), QStringLiteral("Old:Monitor:1")},
                                                   {QStringLiteral("desktop"), 9},
                                                   {QStringLiteral("activity"), QStringLiteral("x")},
                                                   {kClear, true}}})),
                 kNoFault);
        QVERIFY(listed().isEmpty());
        // Nothing to clear is no error.
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA}, {kClear, true}}})), kNoFault);
        QCOMPARE(faultOf(applyChanges({})), kNoFault);
    }

    void applyForTheSession()
    {
        const QString layout = addLayout();
        useMode(kScreenA, EngineMode::Snapping, layout);
        const QByteArray file = rulesFile();
        const QJsonObject screen{{QStringLiteral("screen"), kScreenA}};
        QJsonObject change = screen;
        change.insert(kMode, kTiling);
        QCOMPARE(faultOf(applyChanges({change}, true)), kNoFault);
        QCOMPARE(effect(kScreenA).mode, kTiling);
        QCOMPARE(effect(kScreenA).source, QString(AssignmentSource::Session));
        QCOMPARE(rulesFile(), file);
        // Back to zones, the entry of the session still has the layout.
        QCOMPARE(m_runtime->layoutManager()->sessionAssignments().cbegin()->snappingLayout, layout);
        // The clear leaves the saved one.
        change = screen;
        change.insert(kClear, true);
        QCOMPARE(faultOf(applyChanges({change}, true)), kNoFault);
        QCOMPARE(effect(kScreenA).layout, layout);
        QCOMPARE(effect(kScreenA).source, kSaved);
        QCOMPARE(rulesFile(), file);
    }

    void applyKeepsTheOtherModes()
    {
        const QString layout = addLayout();
        useMode(kScreenA, EngineMode::Snapping, layout);
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kTiling}}})),
                 kNoFault);
        const PhosphorZones::AssignmentEntry entry =
            m_runtime->layoutManager()->exactContextEntry(kScreenA, 0, QString());
        QCOMPARE(entry.mode, EngineMode::Autotile);
        QCOMPARE(entry.snappingLayout, layout);
        // Without a layout, it is the default one.
        QCOMPARE(entry.tilingAlgorithm, QString());
    }

    void applyNotWritten()
    {
        const QString layout = addLayout();
        useMode(kScreenA, EngineMode::Snapping, layout);
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kTiling}}}, true)),
                 kNoFault);
        const QList<AssignmentInfo> before = listed();
        const QByteArray file = rulesFile();
        const QJsonArray changes{QJsonObject{{QStringLiteral("screen"), kScreenA}, {kClear, true}},
                                 QJsonObject{{QStringLiteral("screen"), kScreenB}, {kMode, kTiling}}};
        QSignalSpy applied(m_runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied);
        {
            const RefusedWrites refused(rulesPath());
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(applyChanges(changes)), QStringLiteral("WRITE_FAILED"));
        }
        QCOMPARE(listed(), before);
        QCOMPARE(rulesFile(), file);
        QCOMPARE(applied.size(), 0);
        QCOMPARE(faultOf(applyChanges(changes)), kNoFault);
        QCOMPARE(listed().size(), 1);
    }

    // The windows of all the screens move one time, into the new layout, and the
    // active layout follows after that.
    void applyMovesTheWindows()
    {
        useZones(kScreenA);
        const QString first = layoutOf(kScreenA, 1);
        const QStringList zones = useZones(kScreenA);
        const QString second = layoutOf(kScreenA, 1);
        QVERIFY(first != second);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QCoreApplication::processEvents();
        QVERIFY(!call(Target::Placement, QStringLiteral("moveToZone"), {kWindow, 2}).isError());
        QCOMPARE(m_runtime->windowTracker()->getMultiZoneForWindow(kWindow), QStringList{zones.at(1)});
        QStringList order;
        QObject receiver;
        connect(m_runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied, &receiver,
                [&order](const QStringList& screens) {
                    order.append(QStringLiteral("applied %1").arg(screens.size()));
                });
        connect(m_runtime->layoutManager(), &PhosphorZones::LayoutRegistry::activeLayoutChanged, &receiver,
                [&order](const PhosphorZones::Layout* layout) {
                    order.append(layout->id().toString());
                });
        QCOMPARE(faultOf(applyChanges(
                     {QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, first}},
                      QJsonObject{{QStringLiteral("screen"), kScreenB}, {kMode, kSnapping}, {kLayout, second}}})),
                 kNoFault);
        const PhosphorZones::Layout* const layout = m_runtime->layoutManager()->layoutById(QUuid::fromString(first));
        const QStringList expected{layout->zones().at(1)->id().toString()};
        QTRY_COMPARE(m_runtime->windowTracker()->getMultiZoneForWindow(kWindow), expected);
        // The reconcile after a write of the rules is queued. It has nothing to move.
        QTest::qWait(50);
        QCOMPARE(order.value(0), QStringLiteral("applied 2"));
        QCOMPARE(order.filter(QStringLiteral("applied")).size(), 1);
        QCOMPARE(order.last(), first);
    }

    // The windows of a split monitor are on its parts, which use its assignment.
    void applyToASplitMonitor()
    {
        const QStringList before = useZones(kScreenA);
        const QStringList after = useZones(kScreenB);
        const QString layout = layoutOf(kScreenB, 1);
        const IpcReply split = setVirtual(kScreenA, halves());
        QVERIFY(!split.isError());
        const std::optional<ScreenInfo> monitor = ScreenInfo::fromJson(split.result.toObject());
        QVERIFY(monitor);
        QCOMPARE(monitor->parts.size(), 2);
        const QString part = monitor->parts.at(0).screen;
        QVERIFY(PhosphorIdentity::VirtualScreenId::isVirtual(part));
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->tilingService()->windowOpened(kWindow, part, 0, 0);
        QCoreApplication::processEvents();
        QCOMPARE(faultOf(call(Target::Placement, QStringLiteral("moveToZone"), {kWindow, 2})), kNoFault);
        QCOMPARE(m_runtime->windowTracker()->getMultiZoneForWindow(kWindow), QStringList{before.at(1)});
        QCOMPARE(faultOf(applyChanges(
                     {QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, layout}}})),
                 kNoFault);
        QTRY_COMPARE(m_runtime->windowTracker()->getMultiZoneForWindow(kWindow), QStringList{after.at(1)});
        QTest::qWait(50);
        QCOMPARE(m_runtime->windowTracker()->getMultiZoneForWindow(kWindow), QStringList{after.at(1)});
        QCOMPARE(m_runtime->layoutManager()->activeLayout()->id().toString(), layout);

        // A part with an assignment of its own does not hear of the one of its monitor.
        QCOMPARE(faultOf(applyChanges(
                     {QJsonObject{{QStringLiteral("screen"), part}, {kMode, kSnapping}, {kLayout, layout}}})),
                 kNoFault);
        QStringList applied;
        QObject receiver;
        connect(m_runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::assignmentChangesApplied, &receiver,
                [&applied](const QStringList& screens) {
                    applied.append(screens);
                });
        QCOMPARE(faultOf(applyChanges(
                     {QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, layout}}})),
                 kNoFault);
        QVERIFY(applied.contains(monitor->parts.at(1).screen));
        QVERIFY(!applied.contains(part));
    }

    // `none` is a layout for each mode, and it is not the default one.
    void applyNoLayout()
    {
        useMode(kScreenA, EngineMode::Snapping, addLayout());
        const QString none = QStringLiteral("none");
        for (const QString& mode : {kSnapping, kTiling, QStringLiteral("scrolling")}) {
            const QString member = mode == QStringLiteral("scrolling") ? QStringLiteral("template") : kLayout;
            QCOMPARE(faultOf(applyChanges(
                         {QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, mode}, {member, none}}})),
                     kNoFault);
            QCOMPARE(effect(kScreenA).mode, mode);
            QCOMPARE(member == kLayout ? effect(kScreenA).layout : effect(kScreenA).templateId, none);
        }
    }

    // Without a layout, a desktop takes the one of the whole screen, and a clear
    // brings the active layout along.
    void applyWithoutALayout()
    {
        const QString wide = addLayout();
        const QString own = addLayout();
        useMode(kScreenA, EngineMode::Snapping, wide);
        QJsonObject change{{QStringLiteral("screen"), kScreenA},
                           {QStringLiteral("desktop"), 2},
                           {kMode, kSnapping},
                           {kLayout, own}};
        QCOMPARE(faultOf(applyChanges({change})), kNoFault);
        QCOMPARE(effect(kScreenA, 2).layout, own);
        change.remove(kLayout);
        QCOMPARE(faultOf(applyChanges({change})), kNoFault);
        QCOMPARE(effect(kScreenA, 2).layout, wide);

        change = {{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, own}};
        QCOMPARE(faultOf(applyChanges({change}, true)), kNoFault);
        const PhosphorZones::LayoutRegistry* const registry = m_runtime->layoutManager();
        QCOMPARE(registry->activeLayout()->id().toString(), own);
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA}, {kClear, true}}}, true)),
                 kNoFault);
        QCOMPARE(registry->activeLayout()->id().toString(), wide);
    }

    // The engine refuses each write of a broken file. A write reads the repaired one,
    // also while the host holds the reload of the files.
    void writeAfterARepair()
    {
        m_runtime->setFileReloadEnabled(false);
        const QString layout = addLayout();
        const auto slot = [&layout](int number) {
            return QJsonObject{{kMode, kSnapping}, {QStringLiteral("slot"), number}, {kLayout, layout}};
        };
        const QJsonObject change{{QStringLiteral("screen"), kScreenB}, {kMode, kTiling}};
        QCOMPARE(faultOf(setSlots({slot(1)})), kNoFault);
        QCOMPARE(faultOf(rules("save", {lockRule()})), kNoFault);
        const auto check = [&](const QString& path, const std::function<IpcReply()>& write) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QByteArray good = file.readAll();
            file.close();
            const auto replace = [&file](const QByteArray& content) {
                return file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.flush();
            };
            QVERIFY(replace("{ broken"));
            file.close();
            QCOMPARE(faultOf(write()), QStringLiteral("WRITE_FAILED"));
            QCOMPARE(faultOf(write()), QStringLiteral("WRITE_FAILED"));
            QVERIFY(replace(good));
            file.close();
            QCOMPARE(faultOf(write()), kNoFault);
        };
        check(slotsPath(), [&] {
            return setSlots({slot(2)});
        });
        QCOMPARE(assignments("slots").result.toObject().value(kSnapping).toObject().size(), 2);
        check(rulesPath(), [&] {
            return applyChanges({change});
        });
        QCOMPARE(storedRules().size(), 2);
        check(rulesPath(), [&] {
            return rules("save", {lockRule()});
        });
        QCOMPARE(storedRules().size(), 3);
    }

    void setSlotLists()
    {
        const QString layout = addLayout();
        const QString columns = addTemplate();
        const auto slot = [](const QString& mode, int number, const QString& id) {
            return QJsonObject{{kMode, mode}, {QStringLiteral("slot"), number}, {kLayout, id}};
        };
        const QString algorithm = QStringLiteral("autotile:bsp");
        const QString scrolling = QStringLiteral("scrolling");
        IpcReply reply =
            setSlots({slot(kSnapping, 1, layout), slot(kTiling, 1, algorithm), slot(scrolling, 9, columns)});
        const QJsonObject expected{{kSnapping, QJsonObject{{QStringLiteral("1"), layout}}},
                                   {kTiling, QJsonObject{{QStringLiteral("1"), algorithm}}},
                                   {scrolling, QJsonObject{{QStringLiteral("9"), columns}}}};
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject(), expected);

        const QJsonObject clear{{kMode, kSnapping}, {QStringLiteral("slot"), 1}, {kClear, true}};
        const QList<std::pair<QJsonObject, QString>> wrong{
            {slot(kSnapping, 0, layout), QStringLiteral("slot")},
            {slot(kSnapping, 10, layout), QStringLiteral("slot")},
            {slot(QStringLiteral("none"), 1, layout), kMode},
            {slot(kSnapping, 2, QUuid::createUuid().toString()), kLayout},
            {slot(kSnapping, 2, QStringLiteral("none")), kLayout},
            {slot(kTiling, 2, layout), kLayout},
            {slot(scrolling, 2, layout), kLayout},
            {QJsonObject{{kMode, kSnapping}, {QStringLiteral("slot"), 2}}, kLayout},
            {clear, QString()},
        };
        for (const auto& [change, path] : wrong) {
            reply = setSlots({clear, change});
            QCOMPARE(faultOf(reply), QStringLiteral("INVALID_ARG changes 1 %1").arg(path).trimmed());
            QCOMPARE(assignments("slots").result.toObject(), expected);
        }
        {
            const RefusedWrites refused(slotsPath());
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(setSlots({clear})), QStringLiteral("WRITE_FAILED"));
            QCOMPARE(assignments("slots").result.toObject(), expected);
        }
        reply = setSlots({clear});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject().value(kSnapping).toObject(), QJsonObject());
    }

    void applySlot()
    {
        const QString layout = addLayout();
        useMode(kScreenA, EngineMode::Autotile);
        QCOMPARE(faultOf(assignments("applySlot", {QStringLiteral("none"), 1})), QStringLiteral("INVALID_ARG mode"));
        QCOMPARE(faultOf(assignments("applySlot", {kSnapping, 0})), QStringLiteral("INVALID_ARG slot"));
        QCOMPARE(faultOf(assignments("applySlot", {kSnapping, 1, QStringLiteral("none")})),
                 QStringLiteral("NO_SCREEN"));
        QCOMPARE(faultOf(assignments("applySlot", {kSnapping, 1, kScreenA})), QStringLiteral("EMPTY_SLOT"));
        QVERIFY(m_runtime->layoutManager()->applyQuickLayoutSlotEdits(
            {{EngineMode::Snapping, 1, layout},
             {EngineMode::Autotile, 2, QStringLiteral("autotile:bsp")},
             {EngineMode::Autotile, 3, QStringLiteral("autotile:none-such")}}));
        QCOMPARE(reasonOf(assignments("applySlot", {kTiling, 3, kScreenA})), QStringLiteral("no_layout"));

        // The key changes the mode too, for the desktop that the screen shows.
        IpcReply reply = assignments("applySlot", {kSnapping, 1, kScreenA});
        QCOMPARE(faultOf(reply), kNoFault);
        std::optional<AssignmentInfo> now = AssignmentInfo::fromJson(reply.result.toObject());
        QVERIFY(now);
        QCOMPARE(now->mode, kSnapping);
        QCOMPARE(now->layout, layout);
        QCOMPARE(now->source, kSaved);
        QCOMPARE(now->desktop, 1);
        QCOMPARE(effect(kScreenA, 2).mode, kTiling);

        // The user wants the switches for the session only.
        m_runtime->settings()->setSessionOnlyLayoutSwitches(true);
        const QByteArray file = rulesFile();
        reply = assignments("applySlot", {kTiling, 2, kScreenA});
        QCOMPARE(faultOf(reply), kNoFault);
        now = AssignmentInfo::fromJson(reply.result.toObject());
        QCOMPARE(now->layout, QStringLiteral("autotile:bsp"));
        QCOMPARE(now->source, QString(AssignmentSource::Session));
        QCOMPARE(rulesFile(), file);
        m_runtime->settings()->setSessionOnlyLayoutSwitches(false);

        const QList<AssignmentInfo> before = listed();
        {
            const RefusedWrites refused(rulesPath());
            QVERIFY(refused.isReady());
            // The rules have the snapping layout already, and this one is new for them.
            QCOMPARE(faultOf(assignments("applySlot", {kTiling, 2, kScreenA})), QStringLiteral("WRITE_FAILED"));
        }
        QCOMPARE(listed(), before);
        m_runtime->settings()->setSnappingEnabled(false);
        QCOMPARE(reasonOf(assignments("applySlot", {kSnapping, 1, kScreenA})), QStringLiteral("mode_disabled"));
        m_runtime->settings()->setSnappingEnabled(true);
        QCOMPARE(faultOf(rules("save", {lockRule()})), kNoFault);
        QCoreApplication::processEvents();
        QCOMPARE(reasonOf(assignments("applySlot", {kSnapping, 1, kScreenA})), QStringLiteral("locked"));
        QCOMPARE(listed(), before);
    }

    void chooseAMode()
    {
        const QString layout = addLayout();
        useMode(kScreenA, EngineMode::Autotile);
        const auto choose = [this](int desktop, const QString& mode, const QString& id = {}) {
            return assignments("choose", {kScreenA, desktop, QString(), mode, id});
        };
        QCOMPARE(faultOf(assignments("choose", {QStringLiteral("none"), 1, QString(), kSnapping})),
                 QStringLiteral("NO_SCREEN"));
        QCOMPARE(faultOf(assignments("choose", {kScreenA, 1, QStringLiteral("none"), kSnapping})),
                 QStringLiteral("INVALID_ARG activity"));
        QCOMPARE(faultOf(choose(-1, kSnapping)), QStringLiteral("INVALID_ARG desktop"));
        QCOMPARE(faultOf(choose(99, kSnapping)), QStringLiteral("INVALID_ARG desktop"));
        QCOMPARE(faultOf(choose(1, QStringLiteral("none"))), QStringLiteral("INVALID_ARG mode"));
        QCOMPARE(faultOf(choose(1, kSnapping, QStringLiteral("autotile:columns"))),
                 QStringLiteral("INVALID_ARG layout"));
        QCOMPARE(faultOf(choose(1, kTiling, QStringLiteral("autotile:none-such"))),
                 QStringLiteral("INVALID_ARG layout"));

        // The desktop comes on with the choice, and the other one stays off.
        const QStringList off{kScreenA + QLatin1String("/1"), kScreenA + QLatin1String("/2")};
        QVERIFY(m_runtime->settings()->setDisabledDesktops(EngineMode::Snapping, off));
        QVERIFY(m_runtime->settings()->setDisabledDesktops(EngineMode::Autotile, off));
        IpcReply reply = choose(2, kSnapping, layout);
        QCOMPARE(faultOf(reply), kNoFault);
        std::optional<AssignmentInfo> now = AssignmentInfo::fromJson(reply.result.toObject());
        QVERIFY(now);
        QCOMPARE(now->desktop, 2);
        QCOMPARE(now->mode, kSnapping);
        QCOMPARE(now->layout, layout);
        QCOMPARE(now->source, kSaved);
        QCOMPARE(now->enabled, std::optional(true));
        QCOMPARE(effect(kScreenA, 1).enabled, std::optional(false));

        // 0 is the desktop that the screen shows. The ID of an algorithm is the one of `layouts`.
        now = AssignmentInfo::fromJson(choose(0, kTiling, QStringLiteral("autotile:columns")).result.toObject());
        QVERIFY(now);
        QCOMPARE(now->desktop, 1);
        QCOMPARE(now->layout, QStringLiteral("autotile:columns"));
        QCOMPARE(now->enabled, std::optional(true));
        // Without a layout, the desktop keeps the one that it has.
        QCOMPARE(faultOf(choose(1, kSnapping)), kNoFault);
        QCOMPARE(AssignmentInfo::fromJson(choose(1, kTiling).result.toObject())->layout,
                 QStringLiteral("autotile:columns"));

        // A refusal changes nothing and tells the reason.
        const auto refusal = [&] {
            const QByteArray file = rulesFile();
            const IpcReply refused = choose(1, kSnapping, layout);
            return rulesFile() == file && refused.errorCode == Error::Refused
                ? refused.errorDetail.value(Error::Reason).toString()
                : refused.errorCode;
        };
        QVERIFY(m_runtime->settings()->setDisabledMonitors(EngineMode::Snapping, {kScreenA}));
        QCOMPARE(refusal(), QStringLiteral("screen_off"));
        QVERIFY(m_runtime->settings()->setDisabledMonitors(EngineMode::Snapping, {}));
        m_runtime->settings()->setSnappingEnabled(false);
        QCOMPARE(refusal(), QStringLiteral("mode_off"));
        m_runtime->settings()->setSnappingEnabled(true);
        const QString activity = QStringLiteral("6e1b1a52-0000-4000-8000-000000000001");
        m_runtime->layoutManager()->setCurrentActivity(activity);
        QVERIFY(m_runtime->settings()->setDisabledActivities(EngineMode::Snapping,
                                                             {kScreenA + QLatin1Char('/') + activity}));
        QCOMPARE(refusal(), QStringLiteral("activity_off"));
        QVERIFY(m_runtime->settings()->setDisabledActivities(EngineMode::Snapping, {}));
        m_runtime->layoutManager()->setCurrentActivity(QString());
        const QString rule = saveModeRule(kScreenA, QStringLiteral("autotile"));
        QCOMPARE(refusal(), QStringLiteral("mode_rule"));
        QVERIFY(m_runtime->ruleService()->removeRule(rule));
        QCOMPARE(effect(kScreenA, 1).mode, kTiling);
        QVERIFY(m_runtime->settings()->setDisabledDesktops(EngineMode::Snapping, off));
        QVERIFY(m_runtime->settings()->setDisabledDesktops(EngineMode::Autotile, off));
        const QByteArray file = rulesFile();
        {
            const RefusedWrites refused(rulesPath());
            QVERIFY(refused.isReady());
            const IpcReply reply = choose(1, kSnapping, layout);
            QCOMPARE(reply.errorCode, QStringLiteral("WRITE_FAILED"));
            QCOMPARE(reply.errorDetail.value(Error::Reason).toString(), QStringLiteral("not_saved"));
        }
        QCOMPARE(rulesFile(), file);
        QCOMPARE(m_runtime->settings()->disabledDesktops(EngineMode::Snapping), off);
        QCOMPARE(m_runtime->settings()->disabledDesktops(EngineMode::Autotile), off);
        QCOMPARE(effect(kScreenA, 1).mode, kTiling);
        QCOMPARE(effect(kScreenA, 1).enabled, std::optional(false));
        QCOMPARE(faultOf(choose(1, kSnapping, layout)), kNoFault);
    }

    /// Tiling without an algorithm is saved, but nothing tiles, and the answer tells it.
    void chooseTilingWithoutAnAlgorithm()
    {
        useMode(kScreenA, EngineMode::Snapping);
        // useMode() gives the screen an algorithm, and its desktops would inherit it.
        PhosphorZones::AssignmentEntry onlyMode;
        onlyMode.mode = EngineMode::Snapping;
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), onlyMode);
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(true);
        const auto choose = [this](int desktop, const QString& mode, const QString& id = {}) {
            return assignments("choose", {kScreenA, desktop, QString(), mode, id});
        };
        for (const int desktop : {1, 2}) {
            const IpcReply reply = choose(desktop, kTiling);
            QCOMPARE(reply.errorCode, QString(Error::Refused));
            QCOMPARE(reply.errorDetail.value(Error::Reason).toString(), QStringLiteral("no_layout"));
            QCOMPARE(effect(kScreenA, desktop).mode, kTiling);
        }
        QCOMPARE(m_runtime->screenModeRouter()->modeFor(kScreenA), EngineMode::Snapping);
        const auto running = [this] {
            const QList<ScreenStateInfo> states = listFromJson<ScreenStateInfo>(assignments("states").result.toArray());
            const auto state = std::ranges::find(states, kScreenA, &ScreenStateInfo::screen);
            return state == states.end() ? QStringLiteral("no state") : state->activeAlgorithmId;
        };
        QCOMPARE(running(), QString());
        // The change of the default is an event, and the default algorithm then tiles.
        QCoreApplication::processEvents();
        QSignalSpy changed(m_runtime->layoutService(), &PhosphorEngineRuntime::LayoutService::screenStatesChanged);
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(false);
        QTRY_VERIFY(!running().isEmpty());
        QTRY_VERIFY(changed.count() > 0);
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(true);
        QTRY_COMPARE(running(), QString());
        // An algorithm starts the mode.
        QCOMPARE(faultOf(choose(1, kTiling, QStringLiteral("autotile:columns"))), kNoFault);
        QCOMPARE(m_runtime->screenModeRouter()->modeFor(kScreenA), EngineMode::Autotile);
        // The desktop keeps the algorithm for the next choice of only the mode.
        QCOMPARE(faultOf(choose(1, kSnapping)), kNoFault);
        QCOMPARE(faultOf(choose(1, kTiling)), kNoFault);
        // "No algorithm" is a choice of the user, so tiling is on and nothing is refused.
        PhosphorZones::AssignmentEntry none;
        none.mode = EngineMode::Autotile;
        none.tilingAlgorithm = QString(PhosphorZones::NoTilingAlgorithm);
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), none);
        QCOMPARE(faultOf(choose(1, kTiling)), kNoFault);
        // A default algorithm is enough.
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(false);
        QCOMPARE(faultOf(choose(2, kSnapping)), kNoFault);
        QCOMPARE(faultOf(choose(2, kTiling)), kNoFault);
        // The user has no algorithm as the default. The mode then comes on as with the key, and nothing tiles.
        m_runtime->settings()->setDefaultAutotileAlgorithm(QString(PhosphorZones::NoTilingAlgorithm));
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), {});
        QCOMPARE(faultOf(choose(1, kTiling)), kNoFault);
        QCOMPARE(m_runtime->layoutManager()->assignmentEntryForScreen(kScreenA, 1, QString()).tilingAlgorithm,
                 QString(PhosphorZones::NoTilingAlgorithm));
        QCOMPARE(m_runtime->screenModeRouter()->modeFor(kScreenA), EngineMode::Autotile);
        QCOMPARE(running(), QString());
    }

    /// An assignment has its effect, also when the user switched its rule off.
    void switchedOffAssignment()
    {
        const QString layout = addLayout();
        const QString other = addLayout();
        const auto assign = [this](const QString& id) {
            return faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA},
                                                     {QStringLiteral("desktop"), 1},
                                                     {kMode, kSnapping},
                                                     {kLayout, id}}}));
        };
        const auto switchOff = [this] {
            const QJsonArray stored = storedRules();
            return stored.size() == 1
                ? faultOf(rules("setEnabled", {stored.at(0).toObject().value(QLatin1StringView("id")), false}))
                : QString::number(stored.size());
        };
        QCOMPARE(assign(layout), kNoFault);
        QCOMPARE(switchOff(), kNoFault);
        QVERIFY(effect(kScreenA, 1).source != kSaved);
        QCOMPARE(assign(layout), kNoFault);
        QCOMPARE(effect(kScreenA, 1).source, kSaved);
        QCOMPARE(effect(kScreenA, 1).layout, layout);

        // A number key writes the rule of the current activity.
        QCOMPARE(
            faultOf(applyChanges(
                {QJsonObject{{QStringLiteral("screen"), kScreenA}, {QStringLiteral("desktop"), 1}, {kClear, true}}})),
            kNoFault);
        QVERIFY(m_runtime->layoutManager()->applyQuickLayoutSlotEdits({{EngineMode::Snapping, 1, other}}));
        const auto press = [this] {
            const IpcReply reply = assignments("applySlot", {kSnapping, 1, kScreenA});
            return reply.isError()
                ? reply.errorCode
                : AssignmentInfo::fromJson(reply.result.toObject()).value_or(AssignmentInfo()).source;
        };
        QCOMPARE(press(), kSaved);
        QCOMPARE(switchOff(), kNoFault);
        QVERIFY(effect(kScreenA, 1).source != kSaved);
        QCOMPARE(press(), kSaved);
        QCOMPARE(effect(kScreenA, 1).layout, other);
        QCOMPARE(storedRules().size(), 1);
    }

    /// The switch of a mode in the settings names no assignment, so a rule of
    /// the desktop stays off. The rule of the screen changes in its place, when it
    /// is on.
    void switchedOffDesktopAssignment_staysOffWhenTheModeChanges_data()
    {
        QTest::addColumn<bool>("hasScreenRule");
        QTest::addColumn<bool>("isScreenRuleOn");
        QTest::newRow("no rule of the screen") << false << false;
        QTest::newRow("rule of the screen") << true << true;
        QTest::newRow("both rules off") << true << false;
    }
    void switchedOffDesktopAssignment_staysOffWhenTheModeChanges()
    {
        QFETCH(const bool, hasScreenRule);
        QFETCH(const bool, isScreenRuleOn);
        const QString layout = addLayout();
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setAutotileEnabled(true);
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA},
                                                   {QStringLiteral("desktop"), 1},
                                                   {kMode, kSnapping},
                                                   {kLayout, layout}}})),
                 kNoFault);
        const QJsonArray stored = storedRules();
        QCOMPARE(stored.size(), 1);
        const QJsonValue id = stored.at(0).toObject().value(QLatin1StringView("id"));
        QCOMPARE(faultOf(rules("setEnabled", {id, false})), kNoFault);
        if (hasScreenRule) {
            QCOMPARE(faultOf(applyChanges(
                         {QJsonObject{{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, layout}}})),
                     kNoFault);
            const QJsonArray both = storedRules();
            QCOMPARE(both.size(), 2);
            for (const QJsonValue& rule : both) {
                const QJsonValue other = rule[QLatin1StringView("id")];
                if (other != id && !isScreenRuleOn) {
                    QCOMPARE(faultOf(rules("setEnabled", {other, false})), kNoFault);
                }
            }
        }

        m_runtime->settings()->setSnappingEnabled(false);
        // Without a rule that is on, the default mode of the screen is tiling now.
        QTRY_COMPARE(effect(kScreenA, 1).mode, kTiling);
        const QJsonArray after = storedRules();
        QCOMPARE(after.size(), hasScreenRule ? 2 : 1);
        for (const QJsonValue& rule : after) {
            const bool isOn = rule[QLatin1StringView("enabled")].toBool(true);
            QCOMPARE(isOn, rule[QLatin1StringView("id")] != id && isScreenRuleOn);
        }
        m_runtime->settings()->setSnappingEnabled(true);
    }
    /// The rule of the activity for all desktops changes in place of the switched-off one.
    void switchedOffDesktopAssignment_changesTheRuleOfTheActivity()
    {
        const QString layout = addLayout();
        const QString activity = m_activities->currentActivity();
        QVERIFY(!activity.isEmpty());
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setAutotileEnabled(true);
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA},
                                                   {QStringLiteral("desktop"), 1},
                                                   {kMode, kSnapping},
                                                   {kLayout, layout}}})),
                 kNoFault);
        const QJsonValue id = storedRules().at(0).toObject().value(QLatin1StringView("id"));
        QCOMPARE(faultOf(rules("setEnabled", {id, false})), kNoFault);
        QCOMPARE(faultOf(applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenA},
                                                   {QStringLiteral("activity"), activity},
                                                   {kMode, kSnapping},
                                                   {kLayout, layout}}})),
                 kNoFault);
        QCOMPARE(effect(kScreenA, 1).mode, kSnapping);

        m_runtime->settings()->setSnappingEnabled(false);
        QTRY_COMPARE(effect(kScreenA, 1).mode, kTiling);
        // No rule comes for the screen, and the one of the desktop stays off.
        const QJsonArray after = storedRules();
        QCOMPARE(after.size(), 2);
        for (const QJsonValue& rule : after) {
            QCOMPARE(rule[QLatin1StringView("enabled")].toBool(true), rule[QLatin1StringView("id")] != id);
        }
        m_runtime->settings()->setSnappingEnabled(true);
    }
    /// The rule of the activity can stand above the one of the desktop, so both change.
    void activityAssignment_doesNotHideTheModeOfTheDesktop()
    {
        const QString layout = addLayout();
        const QString activity = m_activities->currentActivity();
        QVERIFY(!activity.isEmpty());
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setAutotileEnabled(true);
        const QJsonObject change{{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, layout}};
        QJsonObject ofDesktop = change;
        ofDesktop.insert(QStringLiteral("desktop"), 1);
        QJsonObject ofActivity = change;
        ofActivity.insert(QStringLiteral("activity"), activity);
        QCOMPARE(faultOf(applyChanges({ofDesktop})), kNoFault);
        QCOMPARE(faultOf(applyChanges({ofActivity})), kNoFault);
        QCOMPARE(effect(kScreenA, 1).mode, kSnapping);

        m_runtime->settings()->setSnappingEnabled(false);
        QTRY_COMPARE(effect(kScreenA, 1).mode, kTiling);
        QCOMPARE(storedRules().size(), 2);
        m_runtime->settings()->setSnappingEnabled(true);
    }
    /// A rule without a screen keeps the screen on zones. The engine changes no
    /// rule that is off for it, and a new one comes only when the screen has none.
    void switchedOffAssignments_underARuleForAllScreens_data()
    {
        QTest::addColumn<bool>("hasScreenRule");
        QTest::newRow("both rules off") << true;
        QTest::newRow("no rule of the screen") << false;
    }
    void switchedOffAssignments_underARuleForAllScreens()
    {
        QFETCH(const bool, hasScreenRule);
        const QString layout = addLayout();
        const QString tuned = QStringLiteral("columns");
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setAutotileEnabled(true);
        m_runtime->settings()->setDefaultAutotileAlgorithm(tuned);
        auto* const engine = qobject_cast<PhosphorTileEngine::AutotileEngine*>(m_runtime->autotileEngine());
        QVERIFY(engine);
        QTRY_COMPARE(engine->algorithmId(), tuned);
        const QJsonObject allScreens{
            {QStringLiteral("match"),
             MatchExpression::makeLeaf(PhosphorRules::Field::VirtualDesktop, PhosphorRules::Operator::Equals, 1)
                 .toJson()},
            {QStringLiteral("actions"),
             QJsonArray{
                 QJsonObject{{QStringLiteral("type"), QString(PhosphorEngineRules::ActionType::SetEngineMode)},
                             {QString(PhosphorEngineRules::ActionParam::Mode), kSnapping}},
                 QJsonObject{{QStringLiteral("type"), QString(PhosphorEngineRules::ActionType::SetSnappingLayout)},
                             {QString(PhosphorEngineRules::ActionParam::LayoutId), layout}}}}};
        const IpcReply saved = rules("save", {allScreens});
        QCOMPARE(faultOf(saved), kNoFault);
        const QJsonValue common = saved.result.toObject().value(QLatin1StringView("id"));

        QJsonObject change{{QStringLiteral("screen"), kScreenA}, {kMode, kSnapping}, {kLayout, layout}};
        if (hasScreenRule) {
            QCOMPARE(faultOf(applyChanges({change})), kNoFault);
        }
        change.insert(QStringLiteral("desktop"), 1);
        QCOMPARE(faultOf(applyChanges({change})), kNoFault);
        const QJsonArray before = storedRules();
        QCOMPARE(before.size(), hasScreenRule ? 3 : 2);
        for (const QJsonValue& rule : before) {
            if (const QJsonValue id = rule[QLatin1StringView("id")]; id != common) {
                QCOMPARE(faultOf(rules("setEnabled", {id, false})), kNoFault);
            }
        }
        const QJsonArray off = storedRules();
        QCOMPARE(effect(kScreenA, 1).mode, kSnapping);
        engine->setGlobalSplitRatio(0.65);

        m_runtime->settings()->setSnappingEnabled(false);
        QCoreApplication::processEvents();
        // A new rule of the screen comes only without one, and nothing goes on.
        // The second screen has no rule that is off, so it always gets one.
        const QJsonArray after = storedRules();
        QCOMPARE(after.size(), 4);
        int enabled = 0;
        for (const QJsonValue& rule : after) {
            enabled += rule[QLatin1StringView("enabled")].toBool(true) ? 1 : 0;
        }
        QCOMPARE(enabled, hasScreenRule ? 2 : 3);
        // Another priority is no change for the user: a rule of a desktop stays
        // above a new one of its screen.
        for (const QJsonValue& rule : off) {
            const QJsonValue id = rule[QLatin1StringView("id")];
            const auto same = std::ranges::find_if(after, [&id](const QJsonValue& other) {
                return other[QLatin1StringView("id")] == id;
            });
            QVERIFY(same != after.end());
            QCOMPARE((*same)[QLatin1StringView("enabled")].toBool(true), id == common);
            QCOMPARE((*same)[QLatin1StringView("actions")], rule[QLatin1StringView("actions")]);
        }
        QCOMPARE(engine->algorithmId(), tuned);
        QCOMPARE(engine->config()->splitRatio, 0.65);
        m_runtime->settings()->setSnappingEnabled(true);
    }
    /// The same for the rule of an activity.
    void switchedOffAssignment_staysOffWhenTheModeChanges()
    {
        const QString layout = addLayout();
        m_runtime->settings()->setSnappingEnabled(true);
        m_runtime->settings()->setAutotileEnabled(true);
        QVERIFY(m_runtime->layoutManager()->applyQuickLayoutSlotEdits({{EngineMode::Snapping, 1, layout}}));
        QCOMPARE(faultOf(assignments("applySlot", {kSnapping, 1, kScreenA})), kNoFault);
        const QJsonArray stored = storedRules();
        QCOMPARE(stored.size(), 1);
        const QJsonValue id = stored.at(0).toObject().value(QLatin1StringView("id"));
        QCOMPARE(faultOf(rules("setEnabled", {id, false})), kNoFault);

        m_runtime->settings()->setSnappingEnabled(false);
        QTRY_COMPARE(effect(kScreenA, 1).mode, kTiling);
        bool isStored = false;
        const QJsonArray after = storedRules();
        for (const QJsonValue& rule : after) {
            if (rule[QLatin1StringView("id")] == id) {
                isStored = true;
                QVERIFY(!rule[QLatin1StringView("enabled")].toBool(true));
            }
        }
        QVERIFY(isStored);
        m_runtime->settings()->setSnappingEnabled(true);
    }

    void saveRule()
    {
        subscribe(Target::Rules, Event::Changed);
        m_events.clear();
        IpcReply reply = rules("save", {lockRule()});
        QCOMPARE(faultOf(reply), kNoFault);
        QJsonObject rule = reply.result.toObject();
        const QString id = rule.value(QLatin1StringView("id")).toString();
        QVERIFY(!QUuid::fromString(id).isNull());
        QCOMPARE(rule.value(QLatin1StringView("enabled")), QJsonValue(true));
        QCOMPARE(rules("get", {id}).result.toObject(), rule);
        QCOMPARE(storedRules().size(), 1);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{id});

        rule.insert(QStringLiteral("name"), QStringLiteral("Quiet"));
        rule.insert(QStringLiteral("priority"), 7);
        reply = rules("save", {rule});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject(), rule);
        QCOMPARE(storedRules().size(), 1);

        reply = rules("setEnabled", {id, false});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject().value(QLatin1StringView("enabled")), QJsonValue(false));
        rule = reply.result.toObject();
        {
            const RefusedWrites refused(rulesPath());
            QVERIFY(refused.isReady());
            const QString failed = QStringLiteral("WRITE_FAILED");
            QCOMPARE(faultOf(rules("save", {lockRule()})), failed);
            QCOMPARE(faultOf(rules("setEnabled", {id, true})), failed);
            QCOMPARE(faultOf(rules("remove", {id})), failed);
            QCOMPARE(rules("list").result.toArray(), QJsonArray{rule});
        }
        QCOMPARE(storedRules().size(), 1);
        reply = rules("remove", {id});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject(), QJsonObject());
        QVERIFY(storedRules().isEmpty());
        for (const char* const name : {"get", "remove"}) {
            QCOMPARE(faultOf(rules(name, {id})), QStringLiteral("NO_RULE"));
        }
        QCOMPARE(faultOf(rules("setEnabled", {id, true})), QStringLiteral("NO_RULE"));
        QCOMPARE(faultOf(rules("setEnabled", {QStringLiteral("x"), true})), QStringLiteral("NO_RULE"));
    }

    void saveBadRule_data()
    {
        QTest::addColumn<QString>("key");
        QTest::addColumn<QJsonValue>("value");
        QTest::addColumn<QString>("path");
        const QJsonObject good = matchScreen();
        const QJsonObject unknownField{{QStringLiteral("field"), QStringLiteral("noSuchField")},
                                       {QStringLiteral("op"), QStringLiteral("equals")},
                                       {QStringLiteral("value"), 1}};
        const auto nested = [&good](const QJsonObject& inner) {
            return QJsonObject{{QStringLiteral("all"),
                                QJsonArray{good, QJsonObject{{QStringLiteral("any"), QJsonArray{good, good, inner}}}}}};
        };
        const QString match = QStringLiteral("match");
        const QString actions = QStringLiteral("actions");
        const QJsonObject action = lockAction();
        const auto row = [](const char* name, const QString& key, const QJsonValue& value, const QString& path) {
            QTest::newRow(name) << key << value << path;
        };
        row("id gone", QStringLiteral("id"), QUuid::createUuid().toString(), QStringLiteral("id"));
        row("id of another type", QStringLiteral("id"), 1, QStringLiteral("id"));
        row("name", QStringLiteral("name"), 1, QStringLiteral("name"));
        row("enabled", QStringLiteral("enabled"), QStringLiteral("no"), QStringLiteral("enabled"));
        row("priority", QStringLiteral("priority"), 1.5, QStringLiteral("priority"));
        row("managed", QStringLiteral("managed"), true, QStringLiteral("managed"));
        row("unknown member", QStringLiteral("action"), 1, QStringLiteral("action"));
        row("no match", match, QJsonValue(QJsonValue::Undefined), match);
        row("match without an operator", match, QJsonObject{{QStringLiteral("field"), QStringLiteral("appId")}}, match);
        row("a part of a match", match, nested({}), QStringLiteral("match.all[1].any[2]"));
        row("an unknown field", match, nested(unknownField), QStringLiteral("match.all[1].any[2]"));
        const auto with = [&good](const QString& key, const QJsonValue& value) {
            QJsonObject part = good;
            part.insert(key, value);
            return part;
        };
        row("an unknown member of a match", match, nested(with(QStringLiteral("negate"), true)),
            QStringLiteral("match.all[1].any[2].negate"));
        row("a member beside a group", match,
            QJsonObject{{QStringLiteral("all"), QJsonArray{good}}, {QStringLiteral("none_"), QJsonArray{good}}},
            QStringLiteral("match.none_"));
        row("a part that is no object", match, QJsonObject{{QStringLiteral("all"), QJsonArray{good, 1}}},
            QStringLiteral("match.all[1]"));
        row("no actions", actions, QJsonArray(), actions);
        row("an action without a type", actions, QJsonArray{action, QJsonObject()}, QStringLiteral("actions[1]"));
        row("an unknown action", actions,
            QJsonArray{action, QJsonObject{{QStringLiteral("type"), QStringLiteral("noSuchAction")}}},
            QStringLiteral("actions[1]"));
        row("wrong parameters", actions,
            QJsonArray{
                action,
                QJsonObject{{QStringLiteral("type"), QString(PhosphorEngineRules::ActionType::SetTilingAlgorithm)},
                            {QStringLiteral("algo"), QStringLiteral("bsp")}}},
            QStringLiteral("actions[1]"));
    }

    void saveBadRule()
    {
        QFETCH(QString, key);
        QFETCH(QJsonValue, value);
        QFETCH(QString, path);
        QJsonObject rule = lockRule();
        if (value.isUndefined()) {
            rule.remove(key);
        } else {
            rule.insert(key, value);
        }
        QCOMPARE(faultOf(rules("save", {rule})), QStringLiteral("INVALID_ARG rule %1").arg(path));
        QVERIFY(storedRules().isEmpty());
    }

    // Another program knows more actions and fields. An edit here keeps them, and
    // cannot add one.
    void saveRuleOfAnotherProgram()
    {
        const QJsonObject field{{QStringLiteral("field"), QStringLiteral("otherField")},
                                {QStringLiteral("op"), QStringLiteral("equals")},
                                {QStringLiteral("value"), 1}};
        const QJsonObject action{{QStringLiteral("type"), QStringLiteral("otherAction")}, {QStringLiteral("size"), 3}};
        QJsonObject rule = lockRule();
        rule.insert(QStringLiteral("id"), QUuid::createUuid().toString());
        rule.insert(QStringLiteral("match"), QJsonObject{{QStringLiteral("all"), QJsonArray{matchScreen(), field}}});
        rule.insert(QStringLiteral("actions"), QJsonArray{lockAction(), action});
        const std::optional<PhosphorRules::Rule> parsed = PhosphorRules::Rule::fromJson(rule);
        QVERIFY(parsed);
        saveRuleOutside(*parsed);
        rule.insert(QStringLiteral("name"), QStringLiteral("New"));
        IpcReply reply = rules("save", {rule});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject().value(QLatin1StringView("actions")), rule.value(QLatin1StringView("actions")));
        QCOMPARE(reply.result.toObject().value(QLatin1StringView("match")), rule.value(QLatin1StringView("match")));
        // Not a second time
        const QJsonObject good = rule;
        rule.insert(QStringLiteral("actions"), QJsonArray{lockAction(), action, action});
        QCOMPARE(faultOf(rules("save", {rule})), QStringLiteral("INVALID_ARG rule actions[2]"));
        rule = good;
        rule.insert(QStringLiteral("match"),
                    QJsonObject{{QStringLiteral("all"), QJsonArray{matchScreen(), field, field}}});
        QCOMPARE(faultOf(rules("save", {rule})), QStringLiteral("INVALID_ARG rule match.all[2]"));
        rule = good;
        QJsonObject other = action;
        other.insert(QStringLiteral("size"), 4);
        rule.insert(QStringLiteral("actions"), QJsonArray{lockAction(), other});
        QCOMPARE(faultOf(rules("save", {rule})), QStringLiteral("INVALID_ARG rule actions[1]"));
    }

    void saveManagedRule()
    {
        QJsonObject rule = lockRule();
        rule.insert(QStringLiteral("id"), QUuid::createUuid().toString());
        std::optional<PhosphorRules::Rule> parsed = PhosphorRules::Rule::fromJson(rule);
        QVERIFY(parsed);
        parsed->managed = true;
        saveRuleOutside(*parsed);
        rule.insert(QStringLiteral("name"), QStringLiteral("New"));
        // With the member and without it
        for (int i = 0; i < 2; ++i) {
            const IpcReply reply = rules("save", {rule});
            QCOMPARE(faultOf(reply), kNoFault);
            QCOMPARE(reply.result.toObject().value(QLatin1StringView("managed")), QJsonValue(true));
            rule.insert(QStringLiteral("managed"), true);
        }
        rule.insert(QStringLiteral("managed"), false);
        QCOMPARE(faultOf(rules("save", {rule})), QStringLiteral("INVALID_ARG rule managed"));
    }

    void states()
    {
        const QString layoutId = addLayout();
        const QString tplId = addTemplate();
        const QString currentAct = m_activities->currentActivity();
        // Save a multi-slot assignment on screen A (desktop 1, current activity, exact context)
        // with snapping, tiling and scrolling.
        PhosphorZones::AssignmentEntry multi;
        multi.mode = EngineMode::Autotile;
        multi.snappingLayout = layoutId;
        multi.tilingAlgorithm = QStringLiteral("bsp");
        multi.scrollingTemplateLayout = tplId;
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, currentAct, multi);

        // Apply a session-only assignment on screen B (must NOT flip saved *Explicit flags).
        const IpcReply sessionReply = applyChanges({QJsonObject{{QStringLiteral("screen"), kScreenB},
                                                                {QStringLiteral("desktop"), 1},
                                                                {QStringLiteral("activity"), currentAct},
                                                                {kMode, kSnapping},
                                                                {kLayout, QStringLiteral("none")}}},
                                                   /*sessionOnly=*/true);
        QCOMPARE(faultOf(sessionReply), kNoFault);

        const IpcReply reply = assignments("states");
        QCOMPARE(faultOf(reply), kNoFault);
        const QList<ScreenStateInfo> states = listFromJson<ScreenStateInfo>(reply.result.toArray());
        QCOMPARE(states.size(), 2);

        const auto findState = [&states](const QString& screen) -> const ScreenStateInfo* {
            for (const ScreenStateInfo& entry : states) {
                if (entry.screen == screen) {
                    return &entry;
                }
            }
            return nullptr;
        };

        const ScreenStateInfo* const stateA = findState(kScreenA);
        QVERIFY(stateA);
        QCOMPARE(stateA->desktop, 1);
        QCOMPARE(stateA->activity, currentAct);
        QCOMPARE(stateA->mode, kTiling);
        QCOMPARE(stateA->layoutId, layoutId);
        QCOMPARE(stateA->snappingLayoutId, layoutId);
        QVERIFY(stateA->layoutIdExplicit);
        QCOMPARE(stateA->algorithmId, QStringLiteral("bsp"));
        QVERIFY(stateA->algorithmIdExplicit);
        QCOMPARE(stateA->scrollingTemplateId, tplId);
        QVERIFY(stateA->scrollingTemplateExplicit);
        QVERIFY(stateA->activeScrollingTemplateId.isEmpty());
        QCOMPARE(stateA->activeAlgorithmId, QStringLiteral("bsp"));

        const ScreenStateInfo* const stateB = findState(kScreenB);
        QVERIFY(stateB);
        QCOMPARE(stateB->desktop, 1);
        QCOMPARE(stateB->activity, currentAct);
        QCOMPARE(stateB->mode, kSnapping);
        QVERIFY(stateB->layoutId.isEmpty());
        QCOMPARE(stateB->snappingLayoutId, QStringLiteral("none"));
        // Session assignment is not a saved exact context entry.
        QVERIFY(!stateB->layoutIdExplicit);
        QVERIFY(!stateB->algorithmIdExplicit);
        QVERIFY(!stateB->scrollingTemplateExplicit);
        QCOMPARE(stateB->algorithmId, m_runtime->layoutManager()->tilingAlgorithmForScreen(kScreenB, 1, currentAct));
        // No tiling engine runs on snapping screen B, so tiledWindowCount is absent.
        QVERIFY(!stateB->tiledWindowCount.has_value());

        // On an unassigned context (desktop 2 on screen B), snappingLayoutId stays empty
        // rather than turning into "none".
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-2"));
        const QList<ScreenStateInfo> desktop2States =
            listFromJson<ScreenStateInfo>(assignments("states").result.toArray());
        const ScreenStateInfo* stateB2 = nullptr;
        for (const ScreenStateInfo& entry : desktop2States) {
            if (entry.screen == kScreenB) {
                stateB2 = &entry;
                break;
            }
        }
        QVERIFY(stateB2);
        QCOMPARE(stateB2->desktop, 2);
        QVERIFY(stateB2->snappingLayoutId.isEmpty());
        QVERIFY(!stateB2->layoutIdExplicit);
        QCOMPARE(stateB2->mode, kSnapping);

        // The user turns the placement off on that desktop.
        QVERIFY(m_runtime->settings()->setDisabledDesktops(EngineMode::Snapping, {kScreenB + QLatin1String("/2")}));
        const QList<ScreenStateInfo> offStates = listFromJson<ScreenStateInfo>(assignments("states").result.toArray());
        const auto off = std::ranges::find(offStates, kScreenB, &ScreenStateInfo::screen);
        QVERIFY(off != offStates.end());
        QCOMPARE(off->mode, QString(Mode::Off));
        QCOMPARE(off->assignedMode, kSnapping);
    }

private:
    static inline const QString kMode = QStringLiteral("mode");
    static inline const QString kLayout = QStringLiteral("layout");
    static inline const QString kClear = QStringLiteral("clear");
    static inline const QString kSnapping = QStringLiteral("snapping");
    static inline const QString kTiling = QStringLiteral("tiling");
    static inline const QString kSaved = QStringLiteral("saved");

    IpcReply assignments(const char* function, const QJsonArray& args = {})
    {
        return call(Target::Assignments, QString::fromLatin1(function), args);
    }
    IpcReply rules(const char* function, const QJsonArray& args = {})
    {
        return call(Target::Rules, QString::fromLatin1(function), args);
    }
    IpcReply applyChanges(const QJsonArray& changes, bool sessionOnly = false)
    {
        return assignments("apply", {QJsonValue(changes), sessionOnly});
    }
    IpcReply setSlots(const QJsonArray& changes)
    {
        return assignments("setSlots", {QJsonValue(changes)});
    }
    static QString reasonOf(const IpcReply& reply)
    {
        return reply.errorCode == Error::Refused ? reply.errorDetail.value(Error::Reason).toString() : reply.errorCode;
    }
    QList<AssignmentInfo> listed()
    {
        return listFromJson<AssignmentInfo>(assignments("list").result.toArray());
    }
    AssignmentInfo effect(const QString& screen, int desktop = 0)
    {
        return AssignmentInfo::fromJson(assignments("resolve", {screen, desktop}).result.toObject())
            .value_or(AssignmentInfo());
    }
    static QString rulesPath()
    {
        return PhosphorEngineRuntime::ConfigDefaults::rulesFilePath();
    }
    static QString slotsPath()
    {
        return QFileInfo(rulesPath()).dir().filePath(QStringLiteral("quicklayouts.json"));
    }
    static QByteArray rulesFile()
    {
        QFile file(rulesPath());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static QJsonArray storedRules()
    {
        return QJsonDocument::fromJson(rulesFile()).object().value(QLatin1StringView("rules")).toArray();
    }
    /// A layout with zones, for no screen. The result is the ID.
    QString addLayout()
    {
        PhosphorZones::LayoutRegistry* const registry = m_runtime->layoutManager();
        auto* const layout = new PhosphorZones::Layout(QStringLiteral("One"), registry);
        auto* const zone = new PhosphorZones::Zone(layout);
        zone->setZoneNumber(1);
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        registry->addLayout(layout);
        return layout->id().toString();
    }
    static QJsonObject matchScreen()
    {
        return MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId, PhosphorRules::Operator::Equals, kScreenA)
            .toJson();
    }
    static QJsonObject lockAction()
    {
        return {{QStringLiteral("type"), QString(PhosphorEngineRules::ActionType::LockContext)},
                {QString(PhosphorEngineRules::ActionParam::Value), true}};
    }
    /// A new rule that locks the layout of the first screen.
    static QJsonObject lockRule()
    {
        return {{QStringLiteral("match"), matchScreen()}, {QStringLiteral("actions"), QJsonArray{lockAction()}}};
    }
};

} // namespace

QTEST_MAIN(TestPlacementIpcEdits)
#include "test_placement_ipc_edits.moc"
