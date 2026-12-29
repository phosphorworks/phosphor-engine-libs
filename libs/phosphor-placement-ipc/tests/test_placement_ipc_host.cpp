// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The targets of an engine without a display, as a client on a socket sees
// them.

#include "placementipcfixture.h"

#include <PhosphorEngineRuntime/SettingsInterfaces.h>

using namespace PlacementIpcTest;

namespace {

class TestPlacementIpcHost : public Fixture
{
    Q_OBJECT

private Q_SLOTS:
    // Without a subscriber, a signal of the engine reads nothing. A query reads its
    // part, and a subscriber gets the change that came before it.
    void readsOnlyForAClient()
    {
        useZones(kScreenA);
        readAll(Target::Placement);
        readAll(Target::Screens);
        readAll(Target::Desktops);
        readAll(Target::Strip);
        QCoreApplication::processEvents();
        ReadCounter reads;
        const auto taken = [&reads] {
            return std::exchange(reads.parts(), {});
        };

        const auto changeAll = [this] {
            pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
            pushWindow(QStringLiteral("Other"), QRect(100, 100, 800, 600), 2);
            m_screens->removeScreen(QStringLiteral("DP-2"));
            m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
            m_activities->setCurrentActivityNow(QStringLiteral("home"));
            useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
            useZones(kScreenA);
            m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
            m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
            addTemplate();
            m_runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}"));
            m_runtime->settings()->setDefaultAutotileAlgorithm(QStringLiteral("columns"));
            useZones(kScreenA);
            m_host->setSessionLocked(true);
            QTest::qWait(20);
            m_host->setSessionLocked(false);
            QTest::qWait(20);
        };
        changeAll();
        QCOMPARE(taken(), QStringList());

        QCOMPARE(windows().size(), 1);
        QCOMPARE(taken(), QStringList{QStringLiteral("windows")});
        for (const QLatin1StringView target : {Target::Layouts, Target::Assignments, Target::Rules}) {
            QVERIFY(!call(target, QStringLiteral("list")).isError());
            QCOMPARE(taken(), QStringList{QString(target)});
        }

        // Only the part of the event, with the change of before.
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        QTest::qWait(20);
        QCOMPARE(taken(), QStringList());
        m_client->subscribe(QString(Target::Placement), QString(Event::StatusChanged), {});
        QTRY_COMPARE(m_events.size(), 1);
        QVERIFY(m_events.at(0).second.value(QLatin1StringView("managedScreens")).toArray().contains(kScreenA));
        QCOMPARE(taken(), QStringList{QStringLiteral("status")});
        // The new mode tiles again after a delay, and that is a change of the status too.
        QTRY_VERIFY(taken().isEmpty() && (QTest::qWait(200), reads.parts().isEmpty()));
        pushWindow(QStringLiteral("Third"), QRect(100, 100, 800, 600), 2);
        QTest::qWait(20);
        QCOMPARE(taken(), QStringList());

        // The last subscriber goes.
        m_client->close();
        QTRY_VERIFY(!m_router->hasSubscribers(QString(Target::Placement), QString(Event::StatusChanged)));
        useZones(kScreenA);
        QTest::qWait(20);
        QCOMPARE(taken(), QStringList());
    }

    // The schema tells everything about each function and event.
    void everythingHasADescription()
    {
        QCOMPARE(m_router->functionsWithoutClass(), QStringList());
        QCOMPARE(m_router->withoutDescription(), QStringList());
        QStringList targets = m_router->listTargets();
        targets.sort();
        QCOMPARE(targets,
                 QStringList({QString(Target::Assignments), QString(Target::Desktops), QString(Target::Layouts),
                              QString(Target::Modes), QString(Target::Overlay), QString(Target::Placement),
                              QString(Target::Rules), QString(Target::Screens), QString(Target::Settings),
                              QString(Target::Strip)}));
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens, QStringList{kScreenA});
        // The query of an event is a function of its target.
        for (const QString& target : std::as_const(targets)) {
            for (const PhosphorIpc::IpcEventInfo& event : m_router->eventInfo(target)) {
                QVERIFY2(!call(target, event.query).isError(), qPrintable(event.name));
            }
        }
    }

    // Each value and each end of a range in the table works, and one outside does not.
    void eachDescribedValueWorks()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens, QStringList{kScreenA});
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_COMPARE(columnCount(kScreenA), 1);
        const QHash<QString, QJsonValue> usual{{QStringLiteral("windowId"), kWindow},
                                               {QStringLiteral("screen"), kScreenA},
                                               {QStringLiteral("activity"), QString()},
                                               {QStringLiteral("mode"), QString(Mode::Snapping)},
                                               {QStringLiteral("modeId"), QStringLiteral("snapping")},
                                               {QStringLiteral("sessionOnly"), true},
                                               {QStringLiteral("slot"), 1},
                                               {QStringLiteral("column"), 0},
                                               {QStringLiteral("from"), 0},
                                               {QStringLiteral("to"), 0},
                                               {QStringLiteral("desktop"), 1},
                                               {QStringLiteral("dx"), 0},
                                               {QStringLiteral("dy"), 0},
                                               {QStringLiteral("delta"), 1},
                                               {QStringLiteral("edges"), QJsonArray{QStringLiteral("left")}}};
        useZones(kScreenB);
        const auto layoutOfKind = [this](const QJsonValue& kind) {
            return call(Target::Layouts, QStringLiteral("list"), {kind})
                .result.toArray()
                .at(0)[QLatin1StringView("id")];
        };
        int checked = 0;
        const QStringList targets = m_router->listTargets();
        for (const QString& target : targets) {
            const QList<PhosphorIpc::IpcFunctionInfo> table = m_router->functionInfo(target);
            for (const PhosphorIpc::IpcFunctionInfo& function : table) {
                for (qsizetype i = 0; i < function.arguments.size(); ++i) {
                    const PhosphorIpc::IpcArgumentInfo& argument = function.arguments.at(i);
                    QJsonArray good = argument.allowedValues;
                    QJsonArray bad;
                    if (!good.isEmpty()) {
                        bad.append(good.last().isString() ? QJsonValue(QStringLiteral("other")) : QJsonValue(0));
                    }
                    if (argument.minimum) {
                        good.append(*argument.minimum);
                        bad.append(*argument.minimum - 1);
                    }
                    if (argument.maximum) {
                        good.append(*argument.maximum);
                        bad.append(*argument.maximum + 1);
                    }
                    const auto callWith = [&](const QJsonValue& value) {
                        QJsonArray args;
                        for (qsizetype other = 0; other < function.arguments.size(); ++other) {
                            args.append(usual.value(function.arguments.at(other).name));
                        }
                        if (target == Target::Layouts && function.name == QLatin1StringView("edit")
                            && (value == LayoutKind::Zones || value == LayoutKind::Algorithm)) {
                            args[0] = layoutOfKind(value); // The editor opens no new one of these.
                        }
                        if ((target == Target::Assignments && function.name == QLatin1StringView("choose"))
                            || (target == Target::Modes && function.name == QLatin1StringView("setScreenMode"))) {
                            args[0] = kScreenB; // The strip of the other screen stays for the tests below.
                        }
                        args[i] = usual.value(argument.name).isArray() ? QJsonValue(QJsonArray{value}) : value;
                        return call(target, function.name, args);
                    };
                    const QString name = target + QLatin1Char('.') + function.name + QLatin1Char(' ') + argument.name;
                    // The codes of a value that is outside. EMPTY_SLOT is a number that is inside.
                    const auto isOutside = [&](const QJsonValue& value) {
                        static const QStringList codes{QStringLiteral("INVALID_ARG"), QString(Error::NoDesktop),
                                                       QString(Error::NoColumn)};
                        return codes.contains(callWith(value).errorCode);
                    };
                    for (const QJsonValue& value : std::as_const(good)) {
                        QVERIFY2(!isOutside(value), qPrintable(name));
                        ++checked;
                    }
                    for (const QJsonValue& value : std::as_const(bad)) {
                        QVERIFY2(isOutside(value), qPrintable(name));
                    }
                }
            }
        }
        QVERIFY(checked > 30);
    }

    // A client warns before a change that stays. `assignments.apply`, `assignments.applySlot` and
    // `placement.toggleTiling` have no effect in the table, because an argument or a setting decides it.
    void theTableTellsWhichFunctionsSave()
    {
        QStringList saved;
        QStringList temporary;
        const QStringList targets = m_router->listTargets();
        for (const QString& target : targets) {
            const QList<PhosphorIpc::IpcFunctionInfo> table = m_router->functionInfo(target);
            for (const PhosphorIpc::IpcFunctionInfo& function : table) {
                if (function.effect) {
                    (*function.effect == PhosphorIpc::IpcEffect::Saved ? saved : temporary)
                        .append(target + QLatin1Char('.') + function.name);
                }
            }
        }
        saved.sort();
        temporary.sort();
        QCOMPARE(saved,
                 QStringList({QStringLiteral("assignments.choose"), QStringLiteral("assignments.setSlots"),
                              QStringLiteral("layouts.duplicate"), QStringLiteral("layouts.importFile"),
                              QStringLiteral("layouts.remove"), QStringLiteral("layouts.save"),
                              QStringLiteral("layouts.setFlags"), QStringLiteral("rules.remove"),
                              QStringLiteral("rules.save"), QStringLiteral("rules.setEnabled"),
                              QStringLiteral("screens.setVirtual"), QStringLiteral("settings.set")}));
        QCOMPARE(temporary,
                 QStringList({QStringLiteral("overlay.hide"), QStringLiteral("overlay.highlight"),
                              QStringLiteral("overlay.show"), QStringLiteral("settings.endPreview"),
                              QStringLiteral("settings.preview")}));
    }

    // Without a pixel size, the size comes from the scale, which the compositor tells late.
    void aNewScaleReadsTheScreensAgain()
    {
        subscribe(Target::Screens, Event::Changed);
        PhosphorScreens::ScreenManager* const manager = m_runtime->screenManager();
        const PhosphorScreens::PhysicalScreen screen = manager->screens().constFirst();
        // Only the signal of the scale tells about each change.
        using Signal = void (PhosphorScreens::ScreenManager::*)(const PhosphorScreens::PhysicalScreen&);
        int number = 7;
        for (const Signal signal : {Signal(&PhosphorScreens::ScreenManager::logicalScaleChanged),
                                    Signal(&PhosphorScreens::ScreenManager::logicalScaleSensorMapped)}) {
            m_events.clear();
            m_screens->renameSilently(0, QStringLiteral("DP-%1").arg(++number));
            Q_EMIT(manager->*signal)(screen);
            QTRY_COMPARE(m_events.size(), 1);
        }
    }

    void status()
    {
        const std::optional<PlacementStatus> status = currentStatus();
        QVERIFY(status);
        QVERIFY(status->running);
        QVERIFY(!status->locked);
        QCOMPARE(status->apiMajor, ApiMajor);
        QCOMPARE(status->apiMinor, ApiMinor);
        QCOMPARE(status->hostName, QStringLiteral("test"));
        QCOMPARE(status->hostVersion, QStringLiteral("1.2"));
        QVERIFY(status->inProcess);
        QCOMPARE(status->capabilities, QStringList({QStringLiteral("activities"), QStringLiteral("virtualScreens")}));
        QCOMPARE(status->screens, QStringList({kScreenA, kScreenB}));
        QCOMPARE(status->tilingEnabled, m_runtime->tilingService()->enabled());
        QCOMPARE(status->scrollingEnabled, m_runtime->settings()->scrollingEnabled());
    }

    void statusChanges()
    {
        subscribe(Target::Placement, Event::StatusChanged);
        const bool enabled = !m_runtime->settings()->scrollingEnabled();
        m_runtime->settings()->setScrollingEnabled(enabled);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("scrollingEnabled")).toBool(), enabled);
        // The focus alone sends nothing, and status() has it.
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenB);
        QCOMPARE(currentStatus()->focusedWindow, kWindow);
        listScreens();
        listScreens();
        QCOMPARE(m_events.size(), 1);
    }

    // An event tells what changed after the last answer, also when the change
    // goes back in one turn of the event loop.
    void changeThatGoesBack()
    {
        subscribe(Target::Placement, Event::StatusChanged);
        const bool enabled = m_runtime->settings()->scrollingEnabled();
        const QLatin1StringView key("scrollingEnabled");
        m_runtime->settings()->setScrollingEnabled(!enabled);
        const QVariant answer = m_router->invoke(QString(Target::Placement), QStringLiteral("status"), {});
        QCOMPARE(answer.toJsonObject().value(key).toBool(), !enabled);
        m_runtime->settings()->setScrollingEnabled(enabled);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(m_events.at(0).second.value(key).toBool(), !enabled);
        QCOMPARE(m_events.at(1).second.value(key).toBool(), enabled);
    }

    void focusOfAClosedWindow()
    {
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        subscribe(Target::Placement, Event::FocusChanged);
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("windowId")), QJsonValue(QString()));
        QVERIFY(currentStatus()->focusedWindow.isEmpty());
    }

    // The answer had the other window, so the first event tells of this one.
    void focusThatGoesBack_data()
    {
        QTest::addColumn<bool>("asksForTheWindow");
        QTest::newRow("status") << false;
        QTest::newRow("window") << true;
    }

    void focusThatGoesBack()
    {
        QFETCH(bool, asksForTheWindow);
        const auto focused = [this, asksForTheWindow] {
            return asksForTheWindow ? call(Target::Placement, QStringLiteral("window"), {QStringLiteral("active")})
                                          .result.toObject()
                                          .value(QLatin1StringView("windowId"))
                                          .toString()
                                    : currentStatus()->focusedWindow;
        };
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        const QString other = QStringLiteral("org.example.app|2");
        m_runtime->windowTracker()->setWindowMetadata(QStringLiteral("2"), kApp, kApp, QStringLiteral("Other"),
                                                      QString(), 100, 1, QString(),
                                                      static_cast<int>(PhosphorProtocol::WindowType::Normal), {});
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        // The status reads the focus, so this window is the known one.
        QCOMPARE(currentStatus()->focusedWindow, kWindow);
        m_runtime->windowTracker()->windowActivated(other, kScreenA);
        QCOMPARE(focused(), other);
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        m_client->subscribe(QString(Target::Placement), QString(Event::FocusChanged), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("windowId")), QJsonValue(kWindow));
    }

    // `managedScreens` has the screens of both engines.
    void statusOfAScrollingScreen()
    {
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens, QStringList{kScreenB});
        QVERIFY(currentStatus()->managedScreens.contains(kScreenB));
        QVERIFY(currentStatus()->tilingEnabled);
    }

    void lockedSession()
    {
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        subscribe(Target::Placement, Event::StatusChanged);
        m_host->setSessionLocked(true);
        m_host->setSessionLocked(true);
        QTRY_COMPARE(m_events.size(), 1);
        QVERIFY(m_events.at(0).second.value(QLatin1StringView("locked")).toBool());
        QCOMPARE(currentStatus()->focusedWindow, kWindow);
        QVERIFY(currentStatus()->locked);
        QVERIFY(!call(Target::Screens, QStringLiteral("list")).isError());
        QVERIFY(!call(Target::Desktops, QStringLiteral("list")).isError());
        QCOMPARE(setVirtual(kScreenA, halves()).errorCode, QStringLiteral("SESSION_LOCKED"));
        QVERIFY(m_runtime->settings()->virtualScreenConfigs().isEmpty());

        m_host->setSessionLocked(false);
        QTRY_COMPARE(m_events.size(), 2);
        QVERIFY(!setVirtual(kScreenA, halves()).isError());
    }

    // Each kind of change of a window with no zone, and of one that gets a zone.
    void windowsOnADesktopWithZones()
    {
        const QStringList zones = useZones(kScreenA);
        QCOMPARE(zones.size(), 2);
        subscribe(Target::Placement, Event::WindowsChanged);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        QTRY_COMPARE(m_events.size(), 1);
        const QJsonObject opened = m_events.at(0).second;
        QCOMPARE(opened.value(QLatin1StringView("revision")).toInt(), 1);
        QVERIFY(opened.value(QLatin1StringView("removed")).toArray().isEmpty());
        const WindowInfo free{.windowId = kWindow,
                              .appId = kApp,
                              .desktopFile = kApp,
                              .title = QStringLiteral("Text"),
                              .screen = kScreenA,
                              .desktop = 1,
                              .desktops = {},
                              .state = QString(WindowState::Free),
                              .zones = {},
                              .geometry = QRect(100, 100, 800, 600),
                              .floating = false,
                              .urgent = false};
        QCOMPARE(changedWindows(0), QList<WindowInfo>{free});
        QCOMPARE(windows(), QList<WindowInfo>{free});
        QCOMPARE(currentStatus()->revision, 1);

        // Another desktop, another title.
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(changedWindows(1).value(0).desktop, 2);
        pushWindow(QStringLiteral("Other"), QRect(100, 100, 800, 600), 1);
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(changedWindows(2).value(0).title, QStringLiteral("Other"));

        // The frame alone tells nothing, except for another screen.
        m_runtime->windowTracker()->setFrameGeometry(kWindow, 200, 100, 800, 600);
        QCOMPARE(windows().value(0).geometry, QRect(200, 100, 800, 600));
        useZones(kScreenB);
        m_runtime->windowTracker()->setFrameGeometry(kWindow, 2700, 100, 800, 600);
        QTRY_COMPARE(m_events.size(), 4);
        QCOMPARE(changedWindows(3).value(0).screen, kScreenB);
        m_runtime->windowTracker()->setFrameGeometry(kWindow, 100, 100, 800, 600);
        QTRY_COMPARE(m_events.size(), 5);

        m_runtime->snapService()->windowSnapped(kWindow, zones.at(1), kScreenA);
        QTRY_COMPARE(m_events.size(), 6);
        QCOMPARE(changedWindows(5).value(0).state, QString(WindowState::Snapped));
        QCOMPARE(changedWindows(5).value(0).zones, QStringList{zones.at(1)});
        const auto zoneList =
            listFromJson<ZoneInfo>(call(Target::Placement, QStringLiteral("zones"), {kScreenA}).result.toArray());
        QCOMPARE(zoneList.size(), 2);
        QCOMPARE(zoneList.at(0).id, zones.at(0));
        QCOMPARE(zoneList.at(0).number, 1);
        QVERIFY(zoneList.at(0).windows.isEmpty());
        QCOMPARE(zoneList.at(1).windows, QStringList{kWindow});
        QVERIFY(zoneList.at(1).geometry.left() >= 1280 && zoneList.at(1).geometry.right() < 2560);

        m_runtime->windowTracker()->setWindowFloatingForScreen(kWindow, kScreenA, true);
        QTRY_COMPARE(windows().value(0).state, QString(WindowState::Floating));
        QVERIFY(windows().value(0).floating);

        const int before = m_events.size();
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTRY_COMPARE(m_events.size(), before + 1);
        QCOMPARE(m_events.constLast().second.value(QLatin1StringView("removed")).toArray(), QJsonArray{kWindow});
        QVERIFY(changedWindows(before).isEmpty());
        QCOMPARE(currentStatus()->revision, before + 1);
        QVERIFY(windows().isEmpty());
    }

    // A window on every desktop, and one on two of them.
    void windowsOfMoreThanOneDesktop()
    {
        useZones(kScreenA);
        const QRect frame(100, 100, 800, 600);
        pushWindow(QStringLiteral("All"), frame, 0);
        QCOMPARE(windows().value(0).desktop, 0);
        QCOMPARE(windows({{QStringLiteral("desktop"), 3}}).size(), 1);
        pushWindow(QStringLiteral("Two"), frame, 2,
                   {{QString(PhosphorProtocol::Service::WindowMetadataKey::VirtualDesktops), QVariantList{2, 3}}});
        QCOMPARE(windows().value(0).desktops, QList<int>({2, 3}));
        QCOMPARE(windows({{QStringLiteral("desktop"), 3}}).size(), 1);
        QVERIFY(windows({{QStringLiteral("desktop"), 1}}).isEmpty());
        // The screens show the desktop 1.
        QVERIFY(windows({{QStringLiteral("desktop"), 0}}).isEmpty());
        QVERIFY(windows({{QStringLiteral("desktop"), 0}, {QStringLiteral("screen"), kScreenA}}).isEmpty());
        QCOMPARE(windows({{QStringLiteral("screen"), QString()}}).size(), 1);
        QVERIFY(windows({{QStringLiteral("screen"), kScreenB}}).isEmpty());
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTRY_COMPARE(windows({{QStringLiteral("desktop"), 0}}).size(), 1);
    }

    // The engine places the window, so the desktops do not change its state.
    void metadataOfAPlacedWindow_data()
    {
        QTest::addColumn<bool>("floating");
        QTest::newRow("in a zone") << false;
        QTest::newRow("floating") << true;
    }

    void metadataOfAPlacedWindow()
    {
        QFETCH(bool, floating);
        const QStringList zones = useZones(kScreenA);
        const QRect frame(100, 100, 800, 600);
        pushWindow(QStringLiteral("Text"), frame);
        m_runtime->snapService()->windowSnapped(kWindow, zones.at(1), kScreenA);
        if (floating) {
            m_runtime->windowTracker()->setWindowFloatingForScreen(kWindow, kScreenA, true);
        }
        QCOMPARE(windows().value(0).state, QString(floating ? WindowState::Floating : WindowState::Snapped));
        subscribe(Target::Placement, Event::WindowsChanged);
        const QString desktops(PhosphorProtocol::Service::WindowMetadataKey::VirtualDesktops);
        pushWindow(QStringLiteral("Text"), frame, 1, {{desktops, QVariantList{1, 2}}});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedWindows(0).value(0).desktops, QList<int>({1, 2}));
        pushWindow(QStringLiteral("Text"), frame, 0);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(changedWindows(1).value(0).desktop, 0);
        pushWindow(QStringLiteral("Text"), frame, 0, {}, QStringLiteral("org.example.other"));
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(changedWindows(2).value(0).desktopFile, QStringLiteral("org.example.other"));
        // The same again, and only the frame.
        pushWindow(QStringLiteral("Text"), QRect(200, 100, 800, 600), 0, {}, QStringLiteral("org.example.other"));
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 3);
    }

    // A rule makes a desktop tile that no screen shows.
    void ruleForAnotherDesktop()
    {
        useZones(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        QCOMPARE(windows().size(), 1);
        subscribe(Target::Placement, Event::WindowsChanged);
        const PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Tile"), kScreenA, 2, QString(), QStringLiteral("autotile"), QString(),
            QStringLiteral("bsp"), 1000, QString());
        saveRuleOutside(rule);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{kWindow});
        QVERIFY(windows().isEmpty());
    }

    // The monitor turns, and a desktop that no screen shows tiles then.
    void shapeForAnotherDesktop()
    {
        useZones(kScreenA);
        saveRuleForAPortrait(kScreenA);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 2);
        QCOMPARE(windows().size(), 1);
        subscribe(Target::Placement, Event::WindowsChanged);
        m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{kWindow});
        QVERIFY(windows().isEmpty());
    }

    void wrongFilter_data()
    {
        QTest::addColumn<QJsonObject>("filter");
        QTest::addColumn<QString>("path");
        const QString screen = QStringLiteral("screen");
        const QString desktop = QStringLiteral("desktop");
        QTest::newRow("no screen") << QJsonObject{{screen, QStringLiteral("none")}} << screen;
        QTest::newRow("number as screen") << QJsonObject{{screen, 1}} << screen;
        QTest::newRow("text as desktop") << QJsonObject{{desktop, QStringLiteral("1")}} << desktop;
        QTest::newRow("negative desktop") << QJsonObject{{desktop, -1}} << desktop;
        QTest::newRow("no member") << QJsonObject{{QStringLiteral("app"), 1}} << QStringLiteral("app");
    }

    void wrongFilter()
    {
        QFETCH(QJsonObject, filter);
        QFETCH(QString, path);
        const IpcReply reply = call(Target::Placement, QStringLiteral("windows"), {filter});
        QCOMPARE(reply.errorCode, QStringLiteral("INVALID_ARG"));
        QCOMPARE(reply.errorDetail,
                 QJsonObject({{QStringLiteral("argument"), QStringLiteral("filter")}, {QStringLiteral("path"), path}}));
    }

    void oneWindow()
    {
        useZones(kScreenA);
        const auto get = [this](const QString& id) {
            return call(Target::Placement, QStringLiteral("window"), {id});
        };
        QCOMPARE(get(QStringLiteral("active")).errorCode, QStringLiteral("NO_WINDOW"));
        QCOMPARE(get(QString()).errorCode, QStringLiteral("NO_WINDOW"));
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        QCOMPARE(get(kWindow).result.toObject(), windows().value(0).toJson());
        QCOMPARE(get(QStringLiteral("active")).errorCode, QStringLiteral("NO_WINDOW"));

        subscribe(Target::Placement, Event::FocusChanged);
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("screen"), kScreenA}, {QStringLiteral("windowId"), kWindow}}));
        QCOMPARE(get(QStringLiteral("active")).result.toObject(), windows().value(0).toJson());
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenA);
        windows();
        QCOMPARE(m_events.size(), 1);
        for (const QString& function : {QStringLiteral("zones"), QStringLiteral("tiles")}) {
            QCOMPARE(call(Target::Placement, function, {QStringLiteral("none")}).errorCode,
                     QStringLiteral("NO_SCREEN"));
        }
    }

    // No event and no answer has a title while the session is locked.
    void titlesOfALockedSession()
    {
        useZones(kScreenA);
        const QRect frame(100, 100, 800, 600);
        pushWindow(QStringLiteral("Secret one"), frame);
        subscribe(Target::Placement, Event::WindowsChanged);
        m_host->setSessionLocked(true);
        QCOMPARE(windows().value(0).title, QString());
        QCOMPARE(windows().value(0).appId, kApp);
        const IpcReply one = call(Target::Placement, QStringLiteral("window"), {kWindow});
        QCOMPARE(one.result.toObject().value(QLatin1StringView("windowId")).toString(), kWindow);
        QVERIFY(!one.result.toObject().contains(QLatin1StringView("title")));
        const QJsonArray all = call(Target::Placement, QStringLiteral("windows"), {QJsonObject()}).result.toArray();
        QCOMPARE(all.size(), 1);
        QVERIFY(!all.first().toObject().contains(QLatin1StringView("title")));
        // A new title tells nothing, and another change comes without it.
        pushWindow(QStringLiteral("Secret two"), frame);
        windows();
        windows();
        QVERIFY(m_events.isEmpty());
        pushWindow(QStringLiteral("Secret two"), frame, 2);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedWindows(0).value(0).desktop, 2);
        QCOMPARE(changedWindows(0).value(0).title, QString());

        m_host->setSessionLocked(false);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(changedWindows(1).value(0).title, QStringLiteral("Secret two"));
        QCOMPARE(windows().value(0).title, QStringLiteral("Secret two"));
    }

    // The title is the only field that these answers leave out while the session is locked.
    void theTableMarksTheTitleAsPrivate()
    {
        const QList<PhosphorIpc::IpcFunctionInfo> table = m_router->functionInfo(QString(Target::Placement));
        QStringList marked;
        for (const PhosphorIpc::IpcFunctionInfo& function : table) {
            for (const PhosphorIpc::IpcResultField& field : function.result.fields) {
                if (field.isPrivate) {
                    marked.append(function.name + QLatin1Char('.') + field.name);
                }
            }
        }
        marked.sort();
        QCOMPARE(marked, QStringList({QStringLiteral("window.title"), QStringLiteral("windows.title")}));
    }

    void windowOnAMonitorThatIsOff_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<QString>("state");
        QTest::newRow("in no zone") << int(PhosphorZones::AssignmentEntry::Snapping) << QString(WindowState::Free);
        QTest::newRow("in a zone") << int(PhosphorZones::AssignmentEntry::Snapping) << QString(WindowState::Snapped);
        QTest::newRow("a float") << int(PhosphorZones::AssignmentEntry::Snapping) << QString(WindowState::Floating);
        QTest::newRow("tiling") << int(PhosphorZones::AssignmentEntry::Autotile) << QString(WindowState::Tiled);
        QTest::newRow("scrolling") << int(PhosphorZones::AssignmentEntry::Scrolling) << QString(WindowState::Tiled);
    }

    // The host tells the monitor. The window has its state from before when the host stops to tell it.
    void windowOnAMonitorThatIsOff()
    {
        QFETCH(const int, mode);
        QFETCH(const QString, state);
        const QString kOff = QStringLiteral("Test:monitor:off");
        PhosphorEngineRuntime::WindowTracker* const tracker = m_runtime->windowTracker();
        QStringList zones;
        if (mode == PhosphorZones::AssignmentEntry::Snapping) {
            zones = useZones(kScreenA);
        } else {
            useMode(kScreenA, PhosphorZones::AssignmentEntry::Mode(mode));
        }
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        if (mode != PhosphorZones::AssignmentEntry::Snapping) {
            QTRY_VERIFY(currentStatus()->managedScreens.contains(kScreenA)
                        || currentStatus()->scrollingScreens.contains(kScreenA));
            m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        } else if (state != WindowState::Free) {
            m_runtime->snapService()->windowSnapped(kWindow, zones.at(1), kScreenA);
            tracker->setWindowFloatingForScreen(kWindow, kScreenA, state == WindowState::Floating);
        }
        QTRY_COMPARE(windows().value(0).state, state);
        const WindowInfo before = windows().value(0);
        const auto rows = [&] {
            return tracker->getWindowStatesForDesktop(QString(), 1).size();
        };
        const auto rowsBefore = rows();
        subscribe(Target::Placement, Event::WindowsChanged);
        QTest::qWait(20);
        m_events.clear();

        QString off = kOff;
        tracker->setWaitingScreenResolver([this, &off](const QString& windowId) {
            return windowId == kWindow ? off : QString();
        });
        const auto cleanUp = qScopeGuard([tracker] {
            tracker->setWaitingScreenResolver({});
        });
        Q_EMIT tracker->waitingWindowsChanged();
        QTRY_COMPARE(m_events.size(), 1);
        const WindowInfo waiting = changedWindows(0).value(0);
        QCOMPARE(windows(), QList<WindowInfo>{waiting});
        QCOMPARE(waiting.state, QString(WindowState::Waiting));
        QCOMPARE(waiting.screen, kOff);
        QCOMPARE(waiting.zones, QStringList());
        QCOMPARE(waiting.floating, state == WindowState::Floating);
        QCOMPARE(waiting.title, before.title);
        QCOMPARE(rows(), rowsBefore - 1);

        off.clear();
        Q_EMIT tracker->waitingWindowsChanged();
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(changedWindows(1), QList<WindowInfo>{before});
        QCOMPARE(windows(), QList<WindowInfo>{before});
        QCOMPARE(rows(), rowsBefore);
    }

    void dialogOnAMonitorThatIsOff_data()
    {
        QTest::addColumn<int>("mode");
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("what");
        QTest::newRow("in no zone") << int(PhosphorZones::AssignmentEntry::Snapping) << QString() << QString();
        QTest::newRow("in a zone") << int(PhosphorZones::AssignmentEntry::Snapping) << QString(WindowState::Snapped)
                                   << QString();
        QTest::newRow("a float") << int(PhosphorZones::AssignmentEntry::Snapping) << QString(WindowState::Floating)
                                 << QString();
        QTest::newRow("tiling") << int(PhosphorZones::AssignmentEntry::Autotile) << QString(WindowState::Tiled)
                                << QString();
        QTest::newRow("a float on a tiling desktop")
            << int(PhosphorZones::AssignmentEntry::Autotile) << QString(WindowState::Floating) << QString();
        QTest::newRow("scrolling") << int(PhosphorZones::AssignmentEntry::Scrolling) << QString(WindowState::Tiled)
                                   << QString();
        for (const char* const what : {"rule", "rule, no taskbar"}) {
            QTest::addRow("a tiling float, %s", what) << int(PhosphorZones::AssignmentEntry::Autotile)
                                                      << QString(WindowState::Floating) << QString::fromLatin1(what);
            QTest::addRow("a scrolling float, %s", what) << int(PhosphorZones::AssignmentEntry::Scrolling)
                                                         << QString(WindowState::Floating) << QString::fromLatin1(what);
        }
    }

    // A dialog is in the list only while an engine holds it. The engine lets it go with the monitor, and the list keeps
    // it.
    void dialogOnAMonitorThatIsOff()
    {
        QFETCH(const int, mode);
        QFETCH(const QString, state);
        QFETCH(const QString, what);
        const bool isByRule = what.startsWith(QLatin1StringView("rule"));
        const bool isListed = !state.isEmpty() && !what.endsWith(QLatin1StringView("no taskbar"));
        PhosphorEngineRuntime::WindowTracker* const tracker = m_runtime->windowTracker();
        if (isByRule) {
            const QJsonObject rule{{QStringLiteral("name"), QStringLiteral("Float")},
                                   {QStringLiteral("match"),
                                    QJsonObject{{QStringLiteral("field"), QStringLiteral("appId")},
                                                {QStringLiteral("op"), QStringLiteral("equals")},
                                                {QStringLiteral("value"), kApp}}},
                                   {QStringLiteral("actions"),
                                    QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("float")}}}}};
            const PhosphorIpc::IpcReply saved = call(Target::Rules, QStringLiteral("save"), {rule});
            QVERIFY2(!saved.isError(), qPrintable(saved.errorMessage));
        }
        const bool isSnapping = mode == PhosphorZones::AssignmentEntry::Snapping;
        QStringList zones;
        if (isSnapping) {
            zones = useZones(kScreenB);
        } else {
            useMode(kScreenB, PhosphorZones::AssignmentEntry::Mode(mode));
            QTRY_VERIFY(currentStatus()->managedScreens.contains(kScreenB)
                        || currentStatus()->scrollingScreens.contains(kScreenB));
        }
        const QString skips(PhosphorProtocol::Service::WindowMetadataKey::SkipTaskbar);
        pushWindow(QStringLiteral("Dialog"), QRect(2700, 100, 800, 600), 1,
                   {{skips, what.endsWith(QLatin1StringView("no taskbar"))}}, {}, PhosphorProtocol::WindowType::Dialog);
        if (!isSnapping) {
            // The service takes no dialog.
            PhosphorEngine::PlacementEngineBase* engine = m_runtime->autotileEngine();
            if (mode == PhosphorZones::AssignmentEntry::Scrolling) {
                engine = m_runtime->scrollEngine();
            }
            engine->windowOpened(kWindow, kScreenB, 0, 0);
        } else if (!state.isEmpty()) {
            m_runtime->snapService()->windowSnapped(kWindow, zones.at(1), kScreenB);
        }
        if (state == WindowState::Floating && !isByRule) {
            tracker->setWindowFloatingForScreen(kWindow, kScreenB, true);
        }
        QTRY_COMPARE(tracker->isWindowFloating(kWindow), state == WindowState::Floating);
        QTRY_COMPARE(windows().value(0).state, isListed ? state : QString());

        tracker->setWaitingScreenResolver([](const QString&) {
            return kScreenB;
        });
        const auto cleanUp = qScopeGuard([tracker] {
            tracker->setWaitingScreenResolver({});
        });
        (void)tracker->parkOutput(kScreenB);
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QCoreApplication::processEvents();
        QCOMPARE(windows().size(), isListed ? 1 : 0);
        if (!isListed) {
            return;
        }
        QCOMPARE(windows().at(0).state, QString(WindowState::Waiting));
        QCOMPARE(windows().at(0).screen, kScreenB);
        QCOMPARE(windows().at(0).floating, state == WindowState::Floating);
    }

    // Snapping keeps the float and forgets its screen when the monitor goes. The window is where its frame is.
    void floatOfAMonitorThatWentAway_data()
    {
        QTest::addColumn<bool>("isFrameLate");
        QTest::addColumn<bool>("isRecordFirst");
        QTest::newRow("the frame first") << false << false;
        QTest::newRow("the notice first") << true << false;
        QTest::newRow("the record first") << true << true;
    }

    void floatOfAMonitorThatWentAway()
    {
        QFETCH(const bool, isFrameLate);
        QFETCH(const bool, isRecordFirst);
        PhosphorEngineRuntime::WindowTracker* const tracker = m_runtime->windowTracker();
        useZones(kScreenA);
        const QStringList zones = useZones(kScreenB);
        pushWindow(QStringLiteral("Text"), QRect(2700, 100, 800, 600));
        m_runtime->snapService()->windowSnapped(kWindow, zones.at(0), kScreenB);
        tracker->setWindowFloatingForScreen(kWindow, kScreenB, true);
        QTRY_COMPARE(windows().value(0).state, QString(WindowState::Floating));
        QCOMPARE(windows().value(0).screen, kScreenB);
        (void)tracker->parkOutput(kScreenB);
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QCoreApplication::processEvents();
        subscribe(Target::Placement, Event::WindowsChanged);
        QTest::qWait(20);
        m_events.clear();

        if (isRecordFirst) {
            // Sends the record with the new position, and then the frame.
            pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        } else if (isFrameLate) {
            tracker->reportWindowScreenCrossing(kWindow, kScreenB, kScreenA);
            QTest::qWait(20);
        }
        tracker->setFrameGeometry(kWindow, 100, 100, 800, 600);
        if (!isFrameLate) {
            tracker->reportWindowScreenCrossing(kWindow, kScreenB, kScreenA);
        }
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedWindows(0).value(0).screen, kScreenA);
        QCOMPARE(windows().value(0).screen, kScreenA);
        const QString filter = QStringLiteral("screen");
        QCOMPARE(call(Target::Placement, QStringLiteral("windows"), {QJsonObject{{filter, kScreenA}}})
                     .result.toArray()
                     .size(),
                 1);
    }

    void tilesOfAScreen()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        QTRY_VERIFY(currentStatus()->managedScreens.contains(kScreenA));
        subscribe(Target::Placement, Event::TilesChanged);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        const auto tiles = [this] {
            return listFromJson<TileInfo>(
                call(Target::Placement, QStringLiteral("tiles"), {kScreenA}).result.toArray());
        };
        QTRY_COMPARE(tiles().size(), 1);
        QCOMPARE(tiles().at(0).windowId, kWindow);
        QVERIFY(tiles().at(0).geometry.width() > 1280);
        QVERIFY(!tiles().at(0).floating);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(windows().value(0).state, QString(WindowState::Tiled));
        QVERIFY(call(Target::Placement, QStringLiteral("zones"), {kScreenA}).result.toArray().isEmpty());

        // The screen stops to tile.
        QCoreApplication::processEvents();
        m_events.clear();
        useZones(kScreenA);
        QTRY_VERIFY(!m_events.isEmpty());
        QVERIFY(tiles().isEmpty());
        QTRY_COMPARE(windows().value(0).state, QString(WindowState::Free));
    }

    void shortcuts()
    {
        const ShortcutInfo close{.id = QStringLiteral("close"),
                                 .group = QStringLiteral("Windows"),
                                 .label = QStringLiteral("Close"),
                                 .description = QStringLiteral("Closes it"),
                                 .templateDescription = QStringLiteral("Closes the column"),
                                 .mode = QString(Mode::Tiling),
                                 .sequences = {QStringLiteral("Meta+Q"), QStringLiteral("Alt+F4")}};
        m_runtime->controlService()->setShortcutCatalogProvider([close] {
            return QVariantList{QVariantMap{{QStringLiteral("id"), close.id},
                                            {QStringLiteral("category"), close.group},
                                            {QStringLiteral("label"), close.label},
                                            {QStringLiteral("description"), close.description},
                                            {QStringLiteral("templatesDescription"), close.templateDescription},
                                            {QStringLiteral("mode"), QStringLiteral("autotile")},
                                            {QStringLiteral("triggers"), close.sequences}}};
        });
        subscribe(Target::Placement, Event::ShortcutsChanged);
        Q_EMIT m_runtime->controlService()->shortcutsChanged();
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(listFromJson<ShortcutInfo>(call(Target::Placement, QStringLiteral("shortcuts")).result.toArray()),
                 QList<ShortcutInfo>{close});
    }

    void strip()
    {
        const auto get = [this](const QString& screen) {
            return call(Target::Strip, QStringLiteral("get"), {screen});
        };
        useZones(kScreenA);
        QCOMPARE(get(QStringLiteral("none")).errorCode, QStringLiteral("NO_SCREEN"));
        QCOMPARE(get(kScreenA).errorCode, QStringLiteral("WRONG_MODE"));
        subscribe(Target::Strip, Event::Changed);
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));

        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600));
        m_events.clear();
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_VERIFY(!m_events.isEmpty());
        const QJsonObject strip = get(kScreenA).result.toObject();
        const QJsonArray columns =
            strip.value(QLatin1StringView("model")).toObject().value(QLatin1StringView("columns")).toArray();
        QCOMPARE(columns.size(), 1);
        QCOMPARE(strip.value(QLatin1StringView("visible")).toArray().size(), 1);
        QVERIFY(strip.value(QLatin1StringView("blueprint")).toObject().contains(QLatin1StringView("total")));
        QVERIFY(strip.value(QLatin1StringView("presets")).toObject().contains(QLatin1StringView("columnWidths")));
        QVERIFY(strip.value(QLatin1StringView("groups")).isArray());

        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->settings()->setScrollingPresetColumnWidths(QStringLiteral("0.2,0.4,0.8"));
        QTRY_VERIFY(!m_events.isEmpty());
        const auto widths = [&get] {
            return get(kScreenA)
                .result.toObject()
                .value(QLatin1StringView("presets"))
                .toObject()
                .value(QLatin1StringView("columnWidths"))
                .toArray();
        };
        QCOMPARE(widths(), QJsonArray({0.2, 0.4, 0.8}));

        // Another desktop has a strip of its own.
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QVERIFY(get(kScreenA)
                    .result.toObject()
                    .value(QLatin1StringView("model"))
                    .toObject()
                    .value(QLatin1StringView("columns"))
                    .toArray()
                    .isEmpty());
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 1);

        // The template of the screen has its own.
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
        entry.scrollingTemplateLayout = addTemplate(0, {0.3, 0.6});
        QVERIFY(!entry.scrollingTemplateLayout.isEmpty());
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(widths(), QJsonArray({0.3, 0.6}));

        // A rule of another process has another one.
        const QString ruleTemplate = addTemplate(0, {0.25, 0.5});
        QCoreApplication::processEvents();
        m_events.clear();
        const PhosphorRules::Rule columnsRule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Columns"), kScreenA, 1, QString(), QStringLiteral("scrolling"), QString(), QString(), 1000,
            ruleTemplate);
        saveRuleOutside(columnsRule);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(widths(), QJsonArray({0.25, 0.5}));
        QVERIFY(m_runtime->ruleService()->removeRule(columnsRule.id.toString()));
        QTRY_COMPARE(widths(), QJsonArray({0.3, 0.6}));

        m_host->setSessionLocked(true);
        QVERIFY(!get(kScreenA).isError());
        m_host->setSessionLocked(false);
        QCoreApplication::processEvents();
        m_events.clear();
        useZones(kScreenA);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(get(kScreenA).errorCode, QStringLiteral("WRONG_MODE"));
    }

    // Another template with the same presets and one more column.
    void stripOfAnotherTemplate()
    {
        const auto assign = [this](int columns) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
            entry.scrollingTemplateLayout = addTemplate(columns, {0.3, 0.6});
            m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 0, QString(), entry);
        };
        const auto total = [this] {
            return call(Target::Strip, QStringLiteral("get"), {kScreenA})
                .result.toObject()
                .value(QLatin1StringView("blueprint"))
                .toObject()
                .value(QLatin1StringView("total"))
                .toInt();
        };
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        assign(2);
        QTRY_COMPARE(total(), 2);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        assign(3);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(total(), 3);
    }

    // The monitor turns, and a rule gives it another template then.
    void stripForAnotherShape()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Portrait"), kScreenA, 1, QString(), QStringLiteral("scrolling"), QString(), QString(), 1000,
            addTemplate(1, {0.25, 0.5}));
        rule.match = PhosphorRules::MatchExpression::makeAll(
            {rule.match,
             PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenOrientation,
                                                      PhosphorRules::Operator::Equals, QStringLiteral("portrait"))});
        saveRuleOutside(rule);
        const auto widths = [this] {
            return call(Target::Strip, QStringLiteral("get"), {kScreenA})
                .result.toObject()
                .value(QLatin1StringView("presets"))
                .toObject()
                .value(QLatin1StringView("columnWidths"))
                .toArray();
        };
        QTest::qWait(50);
        QVERIFY(widths() != QJsonArray({0.25, 0.5}));
        subscribe(Target::Strip, Event::Changed);
        m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(widths(), QJsonArray({0.25, 0.5}));
    }

    // A strip that scrolls changes at each step. The other strips are not read then.
    void stepReadsOneStrip()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens.size(), 2);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        ReadCounter reads;
        Q_EMIT m_runtime->scrollingService()->stripChanged(kScreenA);
        QTRY_COMPARE(m_events.size(), 1);
        QTest::qWait(20);
        QCOMPARE(reads.parts(), QStringList{QStringLiteral("strip")});
        // The answer is the strip that the query read.
        QVERIFY(!call(Target::Strip, QStringLiteral("get"), {kScreenB}).isError());
        QCOMPARE(reads.parts(), QStringList(2, QStringLiteral("strip")));
    }

    // The query of one strip does not take the event of another one.
    void queryKeepsTheOtherChange()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTRY_COMPARE(currentStatus()->scrollingScreens.size(), 2);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        ReadCounter reads;
        // The strip changes directly before the function runs.
        bool isChanged = false;
        m_router->setAccessCheck([this, &isChanged](const IpcCallInfo& info) {
            if (!std::exchange(isChanged, true)) {
                Q_EMIT m_runtime->scrollingService()->stripChanged(kScreenA);
            }
            return m_host->checkAccess(info);
        });
        QVERIFY(!call(Target::Strip, QStringLiteral("get"), {kScreenB}).isError());
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(reads.parts(), QStringList(2, QStringLiteral("strip")));
        m_router->setAccessCheck({});
    }

    // A new subscriber gets the change that came before it, without a query.
    void stripThatChangedBeforeTheSubscription()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        QTest::qWait(50);
        readAll(Target::Strip);
        Q_EMIT m_runtime->scrollingService()->stripChanged(kScreenA);
        QTest::qWait(20);
        m_client->subscribe(QString(Target::Strip), QString(Event::Changed), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
    }

    // The engine gives no signal of the strip for this.
    void stripOfARemovedMonitor()
    {
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Scrolling);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenB}}));
    }

    // The next desktop gets the number of the removed one, so the strip has the
    // same screen and desktop as before, with other columns.
    void stripOfARemovedDesktop()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 3);
        QTest::qWait(50);
        pushWindow(QStringLiteral("Text"), QRect(100, 100, 800, 600), 3);
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_COMPARE(columnCount(kScreenA), 1);
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTRY_COMPARE(columnCount(kScreenA), 0);
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_desktops->removeDesktopNow(QStringLiteral("desktop-2"));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(columnCount(kScreenA), 1);
    }

    // All windows are on every desktop, so the screen keeps its strip in a switch.
    // The template of the other desktop has other presets.
    void stripThatStaysInASwitch()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        const QList<QJsonArray> presets{QJsonArray{0.3, 0.6}, QJsonArray{0.25, 0.5}};
        for (int desktop = 1; desktop <= 2; ++desktop) {
            PhosphorZones::AssignmentEntry entry;
            entry.mode = PhosphorZones::AssignmentEntry::Scrolling;
            entry.scrollingTemplateLayout = addTemplate(0, presets.at(desktop - 1));
            m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, desktop, QString(), entry);
        }
        pushWindow(QStringLiteral("All"), QRect(100, 100, 800, 600), 0);
        m_runtime->windowTracker()->setWindowSticky(kWindow, true);
        m_runtime->tilingService()->windowOpened(kWindow, kScreenA, 0, 0);
        QTRY_COMPARE(columnCount(kScreenA), 1);
        const auto widths = [this] {
            return call(Target::Strip, QStringLiteral("get"), {kScreenA})
                .result.toObject()
                .value(QLatin1StringView("presets"))
                .toObject()
                .value(QLatin1StringView("columnWidths"))
                .toArray();
        };
        QTRY_COMPARE(widths(), presets.at(0));
        QTest::qWait(50);
        subscribe(Target::Strip, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        QSignalSpy contextChanged(m_runtime->scrollingService(),
                                  &PhosphorEngineRuntime::ScrollingService::stripContextChanged);
        m_runtime->windowTracker()->screenDesktopChanged(kScreenA, 2);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(contextChanged.size(), 0);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("screen"), kScreenA}}));
        QCOMPARE(widths(), presets.at(1));
        QCOMPARE(columnCount(kScreenA), 1);
    }

    // A rule can depend on the color scheme.
    void colorSchemeIsReadAgain()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Scrolling);
        subscribe(Target::Placement, Event::WindowsChanged);
        subscribe(Target::Strip, Event::Changed);
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        ReadCounter reads;
        Q_EMIT m_runtime->settings()->systemColorSchemeChanged();
        QTRY_VERIFY(reads.parts().contains(QStringLiteral("windows")));
        QTRY_VERIFY(reads.parts().contains(QStringLiteral("strip")));
        QTRY_VERIFY(reads.parts().contains(QStringLiteral("assignments")));
    }

    void layouts()
    {
        const auto list = [this](const QString& kind = {}) {
            return call(Target::Layouts, QStringLiteral("list"), {kind}).result.toArray();
        };
        const auto get = [this](const QString& id) {
            return call(Target::Layouts, QStringLiteral("get"), {id});
        };
        QCOMPARE(call(Target::Layouts, QStringLiteral("list"), {QStringLiteral("other")}).errorCode,
                 QStringLiteral("INVALID_ARG"));
        QCOMPARE(get(QStringLiteral("other")).errorCode, QStringLiteral("NO_LAYOUT"));
        QCOMPARE(get(QUuid::createUuid().toString()).errorCode, QStringLiteral("NO_LAYOUT"));
        const QString bsp = QStringLiteral("autotile:bsp");
        const QJsonArray algorithms = list(QStringLiteral("algorithm"));
        QVERIFY(std::any_of(algorithms.begin(), algorithms.end(), [&bsp](const QJsonValue& entry) {
            return entry.toObject().value(QLatin1StringView("id")).toString() == bsp;
        }));
        QCOMPARE(get(bsp).result.toObject().value(QLatin1StringView("kind")).toString(), QStringLiteral("algorithm"));
        QCOMPARE(get(bsp).result, get(bsp).result);

        subscribe(Target::Layouts, Event::Changed);
        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("revision"), 1},
                              {QStringLiteral("changed"), QJsonArray{id}},
                              {QStringLiteral("removed"), QJsonArray()}}));
        const QJsonArray zones = list(QStringLiteral("zones"));
        QCOMPARE(zones.size(), 1);
        const QJsonObject summary = zones.at(0).toObject();
        QCOMPARE(summary.value(QLatin1StringView("id")).toString(), id);
        QCOMPARE(summary.value(QLatin1StringView("name")).toString(), QStringLiteral("Halves"));
        QCOMPARE(summary.value(QLatin1StringView("zones")).toArray().size(), 2);
        QCOMPARE(summary.value(QLatin1StringView("hidden")), QJsonValue(false));
        QCOMPARE(list().size(), algorithms.size() + 1 + list(QStringLiteral("template")).size());
        const QJsonObject full = get(QUuid::fromString(id).toString(QUuid::WithoutBraces)).result.toObject();
        QCOMPARE(full.value(QLatin1StringView("kind")).toString(), QStringLiteral("zones"));
        QCOMPARE(full.value(QLatin1StringView("zones")).toArray().size(), 2);

        m_runtime->layoutService()->setLayoutHidden(id, true);
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(list(QStringLiteral("zones")).at(0).toObject().value(QLatin1StringView("hidden")), QJsonValue(true));

        const QString templateId = addTemplate();
        QVERIFY(!templateId.isEmpty());
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(m_events.at(2).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{templateId});
        const QJsonObject stored = get(templateId).result.toObject();
        QCOMPARE(stored.value(QLatin1StringView("kind")).toString(), QStringLiteral("template"));
        QCOMPARE(stored.value(QLatin1StringView("columns")).toArray().size(), 1);

        m_runtime->layoutService()->deleteLayout(id);
        QTRY_COMPARE(m_events.size(), 4);
        QCOMPARE(m_events.at(3).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{id});
        m_host->setSessionLocked(true);
        QVERIFY(!call(Target::Layouts, QStringLiteral("list")).isError());
        QVERIFY(!get(templateId).isError());
    }

    void assignments()
    {
        const auto list = [this] {
            return listFromJson<AssignmentInfo>(call(Target::Assignments, QStringLiteral("list")).result.toArray());
        };
        const auto resolve = [this](const QJsonArray& args) {
            return AssignmentInfo::fromJson(
                call(Target::Assignments, QStringLiteral("resolve"), args).result.toObject());
        };
        QVERIFY(list().isEmpty());
        QCOMPARE(resolve({kScreenA})->source, QStringLiteral("default"));
        QCOMPARE(resolve({kScreenA})->activity, QStringLiteral("work"));
        QCOMPARE(call(Target::Assignments, QStringLiteral("resolve"), {QStringLiteral("none")}).errorCode,
                 QStringLiteral("NO_SCREEN"));
        QCOMPARE(call(Target::Assignments, QStringLiteral("resolve"), {kScreenA, -1}).errorCode,
                 QStringLiteral("INVALID_ARG"));

        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        QCoreApplication::processEvents();
        subscribe(Target::Assignments, Event::Changed);
        PhosphorZones::AssignmentEntry entry;
        entry.mode = PhosphorZones::AssignmentEntry::Autotile;
        entry.tilingAlgorithm = QStringLiteral("bsp");
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 2, QString(), entry);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        const AssignmentInfo whole{.screen = kScreenA,
                                   .desktop = 0,
                                   .activity = {},
                                   .mode = QString(Mode::Snapping),
                                   .layout = id,
                                   .templateId = {},
                                   .source = QString(AssignmentSource::Saved)};
        const AssignmentInfo second{.screen = kScreenA,
                                    .desktop = 2,
                                    .activity = {},
                                    .mode = QString(Mode::Tiling),
                                    .layout = QStringLiteral("autotile:bsp"),
                                    .templateId = {},
                                    .source = QString(AssignmentSource::Saved)};
        QCOMPARE(list(), QList<AssignmentInfo>({whole, second}));
        QCOMPARE(resolve({kScreenA})->layout, id);
        QCOMPARE(resolve({kScreenA})->desktop, 1);
        QCOMPARE(resolve({kScreenA, 2})->layout, second.layout);
        QCOMPARE(resolve({kScreenA, 2, QStringLiteral("home")})->activity, QStringLiteral("home"));

        // A switch for the session only.
        m_runtime->layoutManager()->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const PhosphorZones::LayoutRegistry::LayoutSwitchScope scope(m_runtime->layoutManager());
            m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenA, 1, QString(), entry);
        }
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(list().size(), 3);
        QCOMPARE(list().at(1).source, QStringLiteral("session"));
        QCOMPARE(resolve({kScreenA})->source, QStringLiteral("session"));
        QCOMPARE(resolve({kScreenA})->mode, QStringLiteral("tiling"));

        // Another desktop has another entry in effect.
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTRY_VERIFY(m_events.size() > 2);
        QCOMPARE(resolve({kScreenA})->layout, id);

        // The defaults, on a desktop that no screen shows.
        PhosphorZones::AssignmentEntry onlyMode;
        onlyMode.mode = PhosphorZones::AssignmentEntry::Autotile;
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 2, QString(), onlyMode);
        QTRY_COMPARE(resolve({kScreenB, 2})->mode, QString(Mode::Tiling));
        QCOMPARE(resolve({kScreenB, 2})->layout,
                 QStringLiteral("autotile:") + m_runtime->settings()->defaultAutotileAlgorithm());
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->settings()->setDefaultAutotileAlgorithm(QStringLiteral("columns"));
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(resolve({kScreenB, 2})->layout, QStringLiteral("autotile:columns"));
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(true);
        QTRY_COMPARE(resolve({kScreenB, 2})->layout, QStringLiteral("none"));
        m_runtime->settings()->setSuppressDefaultLayoutAssignment(false);

        const QString templateId = addTemplate();
        onlyMode.mode = PhosphorZones::AssignmentEntry::Scrolling;
        m_runtime->layoutManager()->setAssignmentEntryDirect(kScreenB, 2, QString(), onlyMode);
        QTRY_COMPARE(resolve({kScreenB, 2})->mode, QString(Mode::Scrolling));
        QVERIFY(resolve({kScreenB, 2})->templateId != templateId);
        QCoreApplication::processEvents();
        m_events.clear();
        m_runtime->settings()->setDefaultScrollingTemplate(templateId);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.constLast().second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenB});
        QCOMPARE(resolve({kScreenB, 2})->templateId, templateId);

        // The user turns only tiling off for a desktop that tiles. It snaps, so its placement is still on.
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Autotile);
        const auto running = [this] {
            const QJsonArray states = call(Target::Assignments, QStringLiteral("states")).result.toArray();
            const auto state = std::ranges::find_if(states, [](const QJsonValue& value) {
                return value[QLatin1StringView("screen")].toString() == kScreenB;
            });
            return state == states.end() ? QStringLiteral("no state")
                                         : (*state)[QLatin1StringView("activeAlgorithmId")].toString();
        };
        QTRY_COMPARE(running(), QStringLiteral("bsp"));
        QTest::qWait(50);
        m_events.clear();
        QVERIFY(m_runtime->settings()->setDisabledDesktops(PhosphorZones::AssignmentEntry::Autotile,
                                                           {kScreenB + QStringLiteral("/3")}));
        QTRY_COMPARE(running(), QString());
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.constLast().second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenB});
        QVERIFY(m_runtime->settings()->setDisabledDesktops(PhosphorZones::AssignmentEntry::Autotile, {}));
        m_host->setSessionLocked(true);
        QVERIFY(!call(Target::Assignments, QStringLiteral("list")).isError());
        QVERIFY(!call(Target::Assignments, QStringLiteral("slots")).isError());
    }

    // The assignment stays, but the state of the screen is another one. The second desktop is out of view.
    void placementOffIsAChange()
    {
        useZones(kScreenA);
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        using EngineMode = PhosphorZones::AssignmentEntry::Mode;
        for (const QString& desktop : {QStringLiteral("/1"), QStringLiteral("/2")}) {
            for (const QStringList& off : {QStringList{kScreenA + desktop}, QStringList{}}) {
                QVERIFY(m_runtime->settings()->setDisabledDesktops(EngineMode::Snapping, off));
                QTRY_COMPARE(m_events.size(), 1);
                QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
                m_events.clear();
                // The mode stays the one that runs when the placement is on again.
                for (const int number : {1, 2}) {
                    const auto entry = AssignmentInfo::fromJson(
                        call(Target::Assignments, QStringLiteral("resolve"), {kScreenA, number}).result.toObject());
                    QVERIFY(entry);
                    QCOMPARE(entry->mode, QString(Mode::Snapping));
                    QCOMPARE(entry->enabled,
                             std::optional(!off.contains(kScreenA + QLatin1Char('/') + QString::number(number))));
                }
            }
        }
    }

    // The screen tiles, and tiling is off already. The assignment and the state of the mode stay.
    void theLastModeThatGoesOffIsAChange()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        m_runtime->settings()->setAutotileEnabled(false);
        m_runtime->settings()->setScrollingEnabled(false);
        const auto hasLayouts = [this] {
            const auto states =
                listFromJson<ScreenStateInfo>(call(Target::Assignments, QStringLiteral("states")).result.toArray());
            const auto state = std::ranges::find(states, kScreenA, &ScreenStateInfo::screen);
            return state != states.cend() && state->layoutsAvailable;
        };
        QTRY_VERIFY(hasLayouts());
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_runtime->settings()->setSnappingEnabled(false);
        QTRY_VERIFY(!m_events.isEmpty());
        QVERIFY(m_events.constLast().second.value(QLatin1StringView("screens")).toArray().contains(kScreenA));
        QVERIFY(!hasLayouts());
    }

    // The monitor turns, and a desktop that no screen shows tiles then.
    void assignmentForAnotherShape()
    {
        useZones(kScreenA);
        saveRuleForAPortrait(kScreenA);
        const auto mode = [this] {
            return call(Target::Assignments, QStringLiteral("resolve"), {kScreenA, 2})
                .result.toObject()
                .value(QLatin1StringView("mode"))
                .toString();
        };
        QCOMPARE(mode(), QString(Mode::Snapping));
        subscribe(Target::Assignments, Event::Changed);
        m_screens->resizeScreen(QStringLiteral("DP-1"), QRect(0, 0, 1440, 2560));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        QCOMPARE(mode(), QString(Mode::Tiling));
    }

    // A rule gives a desktop with a tile another algorithm. The desktop is out of
    // view when its window closes.
    void assignmentForTheTilesOfAHiddenDesktop()
    {
        tileOnAHiddenDesktop();
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        {
            // The number of tiles stays, so the assignments are not read.
            ReadCounter reads;
            Q_EMIT m_runtime->tilingService()->tilingChanged(kScreenA);
            QTest::qWait(20);
            QCOMPARE(reads.parts(), QStringList{QStringLiteral("tile counts")});
        }
        m_runtime->tilingService()->windowClosed(kWindow);
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        QCOMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:bsp"));
    }

    // The window stays open, so only the engine tells of the tile that it lost.
    void assignmentForAHiddenTileThatLeaves()
    {
        tileOnAHiddenDesktop();
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_runtime->autotileEngine()->handoffRelease(kWindow);
        QTRY_VERIFY(!m_events.isEmpty());
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
        QCOMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:bsp"));
    }

    void assignmentForAHiddenTileOnAnotherMonitor()
    {
        useMode(kScreenB, PhosphorZones::AssignmentEntry::Autotile);
        tileOnAHiddenDesktop();
        subscribe(Target::Assignments, Event::Changed);
        QTest::qWait(50);
        m_events.clear();
        m_runtime->windowTracker()->reportWindowScreenCrossing(kWindow, kScreenA, kScreenB);
        QTRY_COMPARE(layoutOf(kScreenA, 2), QStringLiteral("autotile:bsp"));
        QTRY_VERIFY(!m_events.isEmpty());
        QVERIFY(m_events.at(0).second.value(QLatin1StringView("screens")).toArray().contains(kScreenA));
    }

    // A subscriber gets the change that came before it, also one of the tiles.
    void assignmentThatChangedBeforeTheSubscription()
    {
        tileOnAHiddenDesktop();
        readAll(Target::Assignments);
        QTest::qWait(50);
        {
            // Nobody waits, so not even the tiles are counted.
            ReadCounter reads;
            Q_EMIT m_runtime->tilingService()->tilingChanged(kScreenA);
            QTest::qWait(20);
            QCOMPARE(reads.parts(), QStringList());
        }
        m_runtime->tilingService()->windowClosed(kWindow);
        m_runtime->windowTracker()->windowClosed(kWindow, kScreenA);
        QTest::qWait(50);
        QCOMPARE(m_events.size(), 0);
        m_client->subscribe(QString(Target::Assignments), QString(Event::Changed), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("screens")).toArray(), QJsonArray{kScreenA});
    }

    // A client that waits for one event leaves the change of the other event.
    void assignmentsAndNumberKeysApart_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("second");
        QTest::newRow("keys first") << QString(Event::SlotsChanged) << QStringLiteral("slots")
                                    << QString(Event::Changed);
        QTest::newRow("assignments first")
            << QString(Event::Changed) << QStringLiteral("list") << QString(Event::SlotsChanged);
    }

    void assignmentsAndNumberKeysApart()
    {
        QFETCH(QString, first);
        QFETCH(QString, query);
        QFETCH(QString, second);
        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        QTest::qWait(50);
        readAll(Target::Assignments);
        QTest::qWait(50);
        m_client->subscribe(QString(Target::Assignments), first, {});
        QTRY_VERIFY(m_router->hasSubscribers(QString(Target::Assignments), first));
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        m_runtime->layoutService()->setQuickLayoutSlot(0, 3, id);
        const auto names = [this] {
            QSet<QString> result;
            for (const auto& event : std::as_const(m_events)) {
                result.insert(event.first);
            }
            return result;
        };
        QTRY_VERIFY(!m_events.isEmpty());
        QTest::qWait(50);
        QCOMPARE(names(), QSet<QString>{QStringLiteral("assignments.") + first});
        QVERIFY(!call(Target::Assignments, query).isError());
        m_events.clear();
        m_client->subscribe(QString(Target::Assignments), second, {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(names(), QSet<QString>{QStringLiteral("assignments.") + second});
    }

    void numberKeys()
    {
        useZones(kScreenA);
        const QString id = m_runtime->layoutManager()->layoutForScreen(kScreenA, 1, QString())->id().toString();
        subscribe(Target::Assignments, Event::SlotsChanged);
        m_runtime->layoutService()->setQuickLayoutSlot(0, 3, id);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("revision"), 1}}));
        const QJsonObject keys = call(Target::Assignments, QStringLiteral("slots")).result.toObject();
        QCOMPARE(keys.keys(),
                 QStringList({QStringLiteral("scrolling"), QStringLiteral("snapping"), QStringLiteral("tiling")}));
        QCOMPARE(keys.value(QLatin1StringView("snapping")).toObject(), QJsonObject({{QStringLiteral("3"), id}}));
        const QString templateId = addTemplate();
        m_runtime->layoutService()->setQuickLayoutSlot(1, 4, QStringLiteral("autotile:bsp"));
        m_runtime->layoutService()->setQuickLayoutSlot(2, 5, templateId);
        QCOMPARE(
            call(Target::Assignments, QStringLiteral("slots")).result.toObject(),
            QJsonObject({{QStringLiteral("snapping"), QJsonObject{{QStringLiteral("3"), id}}},
                         {QStringLiteral("tiling"), QJsonObject{{QStringLiteral("4"), QStringLiteral("autotile:bsp")}}},
                         {QStringLiteral("scrolling"), QJsonObject{{QStringLiteral("5"), templateId}}}}));
    }

    void rules()
    {
        const auto status = [this] {
            return call(Target::Rules, QStringLiteral("status")).result.toObject();
        };
        QVERIFY(m_runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}")));
        QCOMPARE(status().value(QLatin1StringView("count")).toInt(), 0);
        QCOMPARE(status().value(QLatin1StringView("persisted")), QJsonValue(true));
        QCOMPARE(status().value(QLatin1StringView("windowRulesHeldOnRenumber")), QJsonValue(false));
        subscribe(Target::Rules, Event::Changed);
        const int before = status().value(QLatin1StringView("revision")).toInt();
        PhosphorRules::Rule rule;
        rule.id = QUuid::createUuid();
        rule.name = QStringLiteral("Float it");
        rule.enabled = true;
        rule.priority = 10;
        rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::AppId,
                                                              PhosphorRules::Operator::Equals, kApp);
        PhosphorRules::RuleAction action;
        action.type = QString(PhosphorEngineRules::ActionType::Exclude);
        rule.actions = {action};
        QVERIFY(m_runtime->ruleService()->addRule(
            QString::fromUtf8(QJsonDocument(rule.toJson()).toJson(QJsonDocument::Compact))));
        QTRY_COMPARE(m_events.size(), 1);
        const QString id = rule.id.toString();
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("revision"), before + 1},
                              {QStringLiteral("changed"), QJsonArray{id}},
                              {QStringLiteral("removed"), QJsonArray()},
                              {QStringLiteral("persisted"), true}}));
        const auto get = [this](const QString& ruleId) {
            return call(Target::Rules, QStringLiteral("get"), {ruleId});
        };
        QCOMPARE(get(id).result.toObject(), rule.toJson());
        QCOMPARE(get(rule.id.toString(QUuid::WithoutBraces)).result.toObject(), rule.toJson());
        QCOMPARE(get(QStringLiteral("other")).errorCode, QStringLiteral("NO_RULE"));
        QCOMPARE(call(Target::Rules, QStringLiteral("list")).result.toArray(), QJsonArray{rule.toJson()});

        m_host->setSessionLocked(true);
        QCOMPARE(get(id).errorCode, QStringLiteral("SESSION_LOCKED"));
        QCOMPARE(call(Target::Rules, QStringLiteral("list")).errorCode, QStringLiteral("SESSION_LOCKED"));
        QCOMPARE(status().value(QLatin1StringView("count")).toInt(), 1);
        QVERIFY(m_runtime->ruleService()->removeRule(id));
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(m_events.at(1).second.value(QLatin1StringView("removed")).toArray(), QJsonArray{id});
    }

    // No rule changes, only the status.
    void renumberThatHoldsTheRules()
    {
        QVERIFY(m_runtime->ruleService()->setAllRules(QStringLiteral("{\"rules\":[]}")));
        subscribe(Target::Rules, Event::Changed);
        m_workspaceHost.isDynamic = true;
        m_desktops->removeDesktopNow(QStringLiteral("desktop-2"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray());
        const QJsonObject status = call(Target::Rules, QStringLiteral("status")).result.toObject();
        QCOMPARE(status.value(QLatin1StringView("windowRulesHeldOnRenumber")), QJsonValue(true));
    }

    void accessByClass()
    {
        const auto kind = [this](std::optional<PhosphorIpc::IpcLockClass> lockClass) {
            IpcCallInfo call;
            call.lockClass = lockClass;
            return m_host->checkAccess(call).kind;
        };
        using PhosphorIpc::IpcLockClass;
        QCOMPARE(kind(IpcLockClass::Refused), IpcAccess::Kind::Allow);
        QCOMPARE(kind(std::nullopt), IpcAccess::Kind::Allow);
        // A new host does not know the state.
        const PlacementIpcHost fresh(m_runtime.get(), {});
        QVERIFY(fresh.isSessionLocked());
        m_host->setSessionLocked(true);
        QCOMPARE(kind(IpcLockClass::Allowed), IpcAccess::Kind::Allow);
        QCOMPARE(kind(IpcLockClass::Reduced), IpcAccess::Kind::Reduce);
        QCOMPARE(kind(IpcLockClass::Refused), IpcAccess::Kind::Deny);
        QCOMPARE(kind(std::nullopt), IpcAccess::Kind::Deny);
        QVERIFY(m_host->hasTarget(QStringLiteral("screens")));
        QVERIFY(!m_host->hasTarget(QStringLiteral("other")));
    }

    void screens()
    {
        QList<ScreenInfo> list = listScreens();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list.at(0).screen, kScreenA);
        QCOMPARE(list.at(0).output, QStringLiteral("DP-1"));
        QCOMPARE(list.at(0).name, QStringLiteral("DP-1"));
        QCOMPARE(list.at(0).geometry, QRect(0, 0, 2560, 1440));
        QCOMPARE(list.at(1).geometry, QRect(2560, 0, 1920, 1080));
        QCOMPARE(list.at(0).pixelSize, QSize(2560, 1440));
        QVERIFY(!list.at(0).pixelSizeKnown);
        QVERIFY(list.at(0).primary && !list.at(1).primary);
        QVERIFY(list.at(0).parts.isEmpty());

        const auto get = [this](const QString& screen) {
            return ScreenInfo::fromJson(call(Target::Screens, QStringLiteral("get"), {screen}).result.toObject());
        };
        QCOMPARE(get(kScreenB), list.at(1));
        // Without a window, the primary one.
        QCOMPARE(get(QString()), list.at(0));
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenB);
        QCOMPARE(get(QString()), list.at(1));
        const IpcReply none = call(Target::Screens, QStringLiteral("get"), {QStringLiteral("none")});
        QCOMPARE(none.errorCode, QStringLiteral("NO_SCREEN"));

        subscribe(Target::Screens, Event::Changed);
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("revision"), 1},
                              {QStringLiteral("changed"), QJsonArray()},
                              {QStringLiteral("removed"), QJsonArray{kScreenB}}}));
        QCOMPARE(listScreens().size(), 1);
        QCOMPARE(currentStatus()->screens, QStringList{kScreenA});
        // The focus was on the monitor that went away.
        QCOMPARE(get(QString())->screen, kScreenA);

        // Seeding a known device-pixel size reports pixelSizeKnown = true and triggers screens.changed.
        m_events.clear();
        m_runtime->screenManager()->seedPixelSize(kScreenA, QSize(3840, 2160));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second,
                 QJsonObject({{QStringLiteral("revision"), 2},
                              {QStringLiteral("changed"), QJsonArray{kScreenA}},
                              {QStringLiteral("removed"), QJsonArray()}}));
        const QList<ScreenInfo> seeded = listScreens();
        QCOMPARE(seeded.size(), 1);
        QCOMPARE(seeded.at(0).pixelSize, QSize(3840, 2160));
        QVERIFY(seeded.at(0).pixelSizeKnown);
    }

    void screenStripAxisResolution()
    {
        using CD = PhosphorEngineRuntime::ConfigDefaults;
        const QString axisKey = QLatin1String(PhosphorEngineRuntime::PerScreenScrollingKey::StripAxis);

        // Default is Auto: landscape monitor -> horizontal, portrait monitor -> vertical.
        m_screens->resizeScreen(QStringLiteral("DP-2"), QRect(2560, 0, 1080, 1920));
        QList<ScreenInfo> list = listScreens();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list.at(0).stripAxis, QString(StripAxis::Horizontal));
        QCOMPARE(list.at(1).stripAxis, QString(StripAxis::Vertical));

        // Global scrollingStripAxis fallback overrides Auto geometry for screens without an explicit override.
        subscribe(Target::Screens, Event::Changed);
        m_runtime->settings()->setScrollingStripAxis(CD::scrollingStripAxisVertical());
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{kScreenA});
        list = listScreens();
        QCOMPARE(list.at(0).stripAxis, QString(StripAxis::Vertical));
        QCOMPARE(list.at(1).stripAxis, QString(StripAxis::Vertical));

        m_events.clear();
        m_runtime->settings()->setScrollingStripAxis(CD::scrollingStripAxisHorizontal());
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray({kScreenA, kScreenB}));
        list = listScreens();
        QCOMPARE(list.at(0).stripAxis, QString(StripAxis::Horizontal));
        QCOMPARE(list.at(1).stripAxis, QString(StripAxis::Horizontal));

        // Explicit per-screen override wins over global setting.
        m_events.clear();
        m_runtime->settings()->setPerScreenScrollingSetting(kScreenA, axisKey, CD::scrollingStripAxisVertical());
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{kScreenA});
        list = listScreens();
        QCOMPARE(list.at(0).stripAxis, QString(StripAxis::Vertical));
        QCOMPARE(list.at(1).stripAxis, QString(StripAxis::Horizontal));

        // Explicit per-screen Auto override resolves from screen geometry even when global is Horizontal.
        m_runtime->settings()->setPerScreenScrollingSetting(kScreenB, axisKey, CD::scrollingStripAxisAuto());
        list = listScreens();
        QCOMPARE(list.at(1).stripAxis, QString(StripAxis::Vertical));

        // Virtual screen parts resolve from their own geometry under Auto, and inherit/override cleanly.
        m_runtime->settings()->clearPerScreenScrollingSettings(kScreenA);
        m_runtime->settings()->setScrollingStripAxis(CD::scrollingStripAxisAuto());
        QVERIFY(!setVirtual(kScreenA, halves()).isError());
        list = listScreens();
        QCOMPARE(list.at(0).stripAxis, QString(StripAxis::Horizontal));
        QCOMPARE(list.at(0).parts.size(), 2);
        // Each half of 2560x1440 is 1280x1440 -> portrait -> vertical in Auto.
        QCOMPARE(list.at(0).parts.at(0).stripAxis, QString(StripAxis::Vertical));
        QCOMPARE(list.at(0).parts.at(1).stripAxis, QString(StripAxis::Vertical));
        const auto partInfo = ScreenInfo::fromJson(
            call(Target::Screens, QStringLiteral("get"), {list.at(0).parts.at(0).screen}).result.toObject());
        QVERIFY(partInfo);
        QCOMPARE(partInfo->stripAxis, QString(StripAxis::Vertical));

        // Per-part override wins over physical monitor override, while sibling inherits physical override.
        // Changing only a virtual part's stripAxis reports [kScreenA] in screens.changed.
        m_runtime->settings()->setPerScreenScrollingSetting(kScreenA, axisKey, CD::scrollingStripAxisHorizontal());
        list = listScreens();
        QCOMPARE(list.at(0).parts.at(0).stripAxis, QString(StripAxis::Horizontal));
        QCOMPARE(list.at(0).parts.at(1).stripAxis, QString(StripAxis::Horizontal));

        m_events.clear();
        const QString part0Id = list.at(0).parts.at(0).screen;
        m_runtime->settings()->setPerScreenScrollingSetting(part0Id, axisKey, CD::scrollingStripAxisVertical());
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{kScreenA});
        list = listScreens();
        QCOMPARE(list.at(0).parts.at(0).stripAxis, QString(StripAxis::Vertical));
        QCOMPARE(list.at(0).parts.at(1).stripAxis, QString(StripAxis::Horizontal));

        // A non-empty sizing-only virtual part override does NOT inherit physical StripAxis.
        // It falls back to global scrollingStripAxis (Auto -> portrait -> vertical), matching ScrollEngine.
        const QString widthKey = QLatin1String(PhosphorEngineRuntime::PerScreenScrollingKey::DefaultColumnWidthValue);
        m_runtime->settings()->clearPerScreenScrollingSettings(part0Id);
        m_runtime->settings()->setPerScreenScrollingSetting(part0Id, widthKey, 0.5);
        list = listScreens();
        QCOMPARE(list.at(0).parts.at(0).stripAxis, QString(StripAxis::Vertical));
        QCOMPARE(list.at(0).parts.at(1).stripAxis, QString(StripAxis::Horizontal));

        // Connector-keyed virtual part override ("DP-1/vs:0") applies when id-keyed map is empty.
        m_runtime->settings()->clearPerScreenScrollingSettings(part0Id);
        const QString connectorPart0 = QStringLiteral("DP-1/vs:0");
        m_runtime->settings()->setPerScreenScrollingSetting(connectorPart0, axisKey, CD::scrollingStripAxisVertical());
        list = listScreens();
        QCOMPARE(list.at(0).parts.at(0).stripAxis, QString(StripAxis::Vertical));
        QCOMPARE(list.at(0).parts.at(1).stripAxis, QString(StripAxis::Horizontal));
        m_runtime->settings()->clearPerScreenScrollingSettings(connectorPart0);

        // Connector-name ("DP-1") fallback applies to the monitor and parts without their own overrides.
        m_runtime->settings()->clearPerScreenScrollingSettings(kScreenA);
        m_runtime->settings()->setPerScreenScrollingSetting(QStringLiteral("DP-1"), axisKey,
                                                            CD::scrollingStripAxisVertical());
        list = listScreens();
        QCOMPARE(list.at(0).stripAxis, QString(StripAxis::Vertical));
        m_runtime->settings()->setPerScreenScrollingSetting(QStringLiteral("DP-1"), axisKey,
                                                            CD::scrollingStripAxisHorizontal());
        list = listScreens();
        QCOMPARE(list.at(0).stripAxis, QString(StripAxis::Horizontal));
        QCOMPARE(list.at(0).parts.at(0).stripAxis, QString(StripAxis::Horizontal));
        QCOMPARE(list.at(0).parts.at(1).stripAxis, QString(StripAxis::Horizontal));
        m_runtime->settings()->clearPerScreenScrollingSettings(QStringLiteral("DP-1"));

        // Under Auto, an empty screen rect produces an empty stripAxis (omitted in JSON).
        // An explicit setting still returns its configured axis.
        m_runtime->settings()->clearPerScreenScrollingSettings(kScreenB);
        m_runtime->settings()->setScrollingStripAxis(CD::scrollingStripAxisAuto());
        m_screens->resizeScreen(QStringLiteral("DP-2"), QRect(0, 0, 0, 0));
        list = listScreens();
        QVERIFY(list.at(1).stripAxis.isEmpty());
        QVERIFY(!call(Target::Screens, QStringLiteral("get"), {kScreenB})
                     .result.toObject()
                     .contains(QLatin1StringView("stripAxis")));
        m_runtime->settings()->setScrollingStripAxis(CD::scrollingStripAxisHorizontal());
        list = listScreens();
        QCOMPARE(list.at(1).stripAxis, QString(StripAxis::Horizontal));
    }

    void splitAMonitor()
    {
        subscribe(Target::Screens, Event::Changed);
        const IpcReply reply = setVirtual(kScreenA, halves());
        QVERIFY2(!reply.isError(), qPrintable(reply.errorMessage));
        // The event came before the answer.
        QCOMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{kScreenA});
        const std::optional<ScreenInfo> monitor = ScreenInfo::fromJson(reply.result.toObject());
        QVERIFY(monitor);
        QCOMPARE(monitor->screen, kScreenA);
        QCOMPARE(monitor->parts.size(), 2);
        const ScreenPart left = monitor->parts.at(0);
        const ScreenPart right = monitor->parts.at(1);
        QCOMPARE(left.name, QStringLiteral("Left"));
        QCOMPARE(left.geometry, QRect(0, 0, 1280, 1440));
        QCOMPARE(right.geometry, QRect(1280, 0, 1280, 1440));
        QCOMPARE(right.region, QRectF(0.5, 0, 0.5, 1));
        QVERIFY(left.primary && !right.primary);
        QCOMPARE(currentStatus()->screens, QStringList({left.screen, right.screen, kScreenB}));
        QCOMPARE(listScreens().at(0), *monitor);

        const auto one =
            ScreenInfo::fromJson(call(Target::Screens, QStringLiteral("get"), {right.screen}).result.toObject());
        QVERIFY(one);
        QCOMPARE(one->screen, right.screen);
        QCOMPARE(one->geometry, right.geometry);
        QCOMPARE(one->monitor, kScreenA);
        QCOMPARE(one->index, 1);
        QCOMPARE(one->region, right.region);
        QVERIFY(one->parts.isEmpty());

        // It is in the file.
        QFile file(PhosphorEngineRuntime::ConfigDefaults::configFilePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("Right"));

        // The parts of an answer are good as an argument, and a reload gives the
        // same ones.
        QVERIFY(!setVirtual(kScreenA, reply.result.toObject().value(QLatin1StringView("parts")).toArray()).isError());
        m_runtime->settings()->load();
        QCOMPARE(listScreens().at(0), *monitor);
        QCOMPARE(m_events.size(), 1);

        QVERIFY(ScreenInfo::fromJson(setVirtual(kScreenA, {}).result.toObject())->parts.isEmpty());
        QVERIFY(m_runtime->settings()->virtualScreenConfigs().isEmpty());
        QCOMPARE(m_events.size(), 2);
        QCOMPARE(m_events.at(1).second.value(QLatin1StringView("revision")).toInt(), 2);
    }

    // A monitor that comes, and one that is split again.
    void screenEvents()
    {
        subscribe(Target::Screens, Event::Changed);
        const QString screen = QStringLiteral("Acme:DisplayC:3003");
        m_screens->addScreen({.name = QStringLiteral("DP-3"),
                              .identifier = screen,
                              .geometry = QRect(4480, 0, 1920, 1080),
                              .qscreen = nullptr});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second.value(QLatin1StringView("changed")).toArray(), QJsonArray{screen});
        QCOMPARE(listScreens().size(), 3);

        QVERIFY(!setVirtual(kScreenA, halves()).isError());
        QCOMPARE(m_events.size(), 2);
        subscribe(Target::Placement, Event::StatusChanged);
        // Only the regions change.
        const QJsonArray thirds{part(QStringLiteral("Left"), 0, 0.25), part(QStringLiteral("Right"), 0.25, 0.75)};
        QVERIFY(!setVirtual(kScreenA, thirds).isError());
        QCOMPARE(m_events.size(), 3);
        QCOMPARE(listScreens().at(0).parts.at(0).geometry, QRect(0, 0, 640, 1440));
        // The list of the status gets shorter.
        QVERIFY(!setVirtual(kScreenA, {}).isError());
        QTRY_COMPARE(m_events.size(), 5);
        QCOMPARE(m_events.at(4).first, QStringLiteral("placement.statusChanged"));
        QCOMPARE(m_events.at(4).second.value(QLatin1StringView("screens")).toArray(),
                 QJsonArray({kScreenA, kScreenB, screen}));
    }

    void partsWithoutAName()
    {
        const QJsonObject left{{QStringLiteral("region"), rectToJson(QRectF(0, 0, 0.5, 1))}};
        const QJsonObject right{{QStringLiteral("region"), rectToJson(QRectF(0.5, 0, 0.5, 1))}};
        const auto monitor = ScreenInfo::fromJson(setVirtual(kScreenA, {left, right}).result.toObject());
        QVERIFY(monitor);
        QCOMPARE(monitor->parts.size(), 2);
        QCOMPARE(monitor->parts.at(1).name, PhosphorEngineRuntime::ConfigDefaults::defaultVirtualScreenName(1));
    }

    // Without a window with the focus, it is the screen with the cursor, and
    // then the primary one.
    void screenWithoutAWindow()
    {
        QCOMPARE(m_runtime->focusedScreenId(), kScreenA);
        const auto monitor = ScreenInfo::fromJson(setVirtual(kScreenA, halves()).result.toObject());
        QVERIFY(monitor);
        QCOMPARE(m_runtime->focusedScreenId(), monitor->parts.at(0).screen);
        m_runtime->windowTracker()->cursorScreenChanged(kScreenB);
        QCOMPARE(m_runtime->focusedScreenId(), kScreenB);
    }

    // An empty screen is the one with the focus, and always one that exists.
    void screenWithTheFocus()
    {
        const auto focused = [this] {
            return ScreenInfo::fromJson(call(Target::Screens, QStringLiteral("get"), {QString()}).result.toObject())
                .value_or(ScreenInfo())
                .screen;
        };
        m_runtime->windowTracker()->windowActivated(kWindow, kScreenB);
        const auto monitor = ScreenInfo::fromJson(setVirtual(QString(), halves()).result.toObject());
        QVERIFY(monitor);
        QCOMPARE(monitor->screen, kScreenB);
        const QString right = monitor->parts.at(1).screen;
        m_runtime->windowTracker()->windowActivated(kWindow, right);
        QCOMPARE(focused(), right);
        QVERIFY(!setVirtual(QString(), {}).isError());
        QCOMPARE(focused(), kScreenB);
    }

    void wrongParts_data()
    {
        QTest::addColumn<QString>("screen");
        QTest::addColumn<QJsonArray>("parts");
        QTest::addColumn<QString>("code");
        QTest::addColumn<QJsonObject>("detail");
        const QString wrong = QStringLiteral("INVALID_ARG");
        const QJsonObject good = halves().at(0).toObject();
        const auto with = [&good](const QString& key, const QJsonValue& value) {
            QJsonObject object = good;
            object.insert(key, value);
            return QJsonArray{good, object};
        };
        const auto detail = [](const QString& path) {
            QJsonObject object{{QStringLiteral("argument"), QStringLiteral("parts")}, {QStringLiteral("index"), 1}};
            if (!path.isEmpty()) {
                object.insert(QStringLiteral("path"), path);
            }
            return object;
        };
        const QString index = QStringLiteral("index");
        const QString region = QStringLiteral("region");
        QTest::newRow("no monitor") << QStringLiteral("none") << halves() << QStringLiteral("NO_SCREEN")
                                    << QJsonObject();
        QTest::newRow("a part") << kScreenA + QStringLiteral("/vs:0") << halves() << wrong
                                << QJsonObject{{QStringLiteral("argument"), QStringLiteral("screen")}};
        QTest::newRow("no object") << kScreenA << QJsonArray{good, 5} << wrong << detail(QString());
        QTest::newRow("text as index") << kScreenA << with(index, QStringLiteral("1")) << wrong << detail(index);
        QTest::newRow("broken index") << kScreenA << with(index, 1.5) << wrong << detail(index);
        QTest::newRow("another position") << kScreenA << with(index, 0) << wrong << detail(index);
        QTest::newRow("number as name") << kScreenA << with(QStringLiteral("name"), 5) << wrong
                                        << detail(QStringLiteral("name"));
        QTest::newRow("negative index") << kScreenA << with(index, -1) << wrong << detail(index);
        QTest::newRow("no region") << kScreenA << with(region, {}) << wrong << detail(region);
        QTest::newRow("region too large")
            << kScreenA << with(region, rectToJson(QRectF(0.5, 0, 0.6, 1))) << wrong << detail(region);
        const QJsonObject all{{QStringLiteral("argument"), QStringLiteral("parts")}};
        QTest::newRow("one part") << kScreenA << QJsonArray{good} << wrong << all;
        QTest::newRow("overlap") << kScreenA << QJsonArray{good, good} << wrong << all;
    }

    void wrongParts()
    {
        QFETCH(QString, screen);
        QFETCH(QJsonArray, parts);
        QFETCH(QString, code);
        QFETCH(QJsonObject, detail);
        subscribe(Target::Screens, Event::Changed);
        const IpcReply reply = setVirtual(screen, parts);
        QCOMPARE(reply.errorCode, code);
        QVERIFY(!reply.errorMessage.isEmpty());
        QCOMPARE(reply.errorDetail, detail);
        QVERIFY(m_runtime->settings()->virtualScreenConfigs().isEmpty());
        listScreens();
        listScreens();
        QVERIFY(m_events.isEmpty());
    }

    // The old parts stay when the file cannot be written.
    void settingsThatCannotBeWritten()
    {
        QVERIFY(!setVirtual(kScreenA, halves()).isError());
        const QList<ScreenInfo> before = listScreens();
        const QString path = PhosphorEngineRuntime::ConfigDefaults::configFilePath();
        const QString saved = path + QStringLiteral(".saved");
        QVERIFY(QFile::rename(path, saved));
        // A file cannot replace a directory that has an entry.
        QVERIFY(QDir().mkpath(path + QStringLiteral("/entry")));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("save: failed to write")));
        const QSignalSpy changes(m_runtime->screenManager(), &PhosphorScreens::ScreenManager::virtualScreensChanged);
        subscribe(Target::Screens, Event::Changed);
        const IpcReply reply = setVirtual(kScreenA, {});
        QCOMPARE(reply.errorCode, QStringLiteral("WRITE_FAILED"));
        // The engine did not see the change, so it moved no window.
        QCOMPARE(changes.size(), 0);
        QCOMPARE(listScreens(), before);
        QCOMPARE(m_runtime->settings()->virtualScreenConfigs().size(), 1);
        QVERIFY(m_events.isEmpty());
        QVERIFY(QDir(path).removeRecursively());
        QVERIFY(QFile::rename(saved, path));
        // The next save does not write the refused change either.
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        QVERIFY(m_runtime->settings()->save());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("Right"));
    }

    void desktops()
    {
        const auto list = [this] {
            return listFromJson<DesktopInfo>(call(Target::Desktops, QStringLiteral("list")).result.toArray());
        };
        const QList<DesktopInfo> before = list();
        QCOMPARE(before.size(), 3);
        QCOMPARE(before.at(0),
                 (DesktopInfo{.number = 1,
                              .id = QStringLiteral("desktop-1"),
                              .name = QStringLiteral("Desktop 1"),
                              .current = {kScreenA, kScreenB}}));
        QVERIFY(before.at(1).current.isEmpty());

        subscribe(Target::Desktops, Event::Changed);
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("revision"), 1}}));
        QCOMPARE(list().at(2).current, QStringList({kScreenA, kScreenB}));
        m_desktops->removeDesktopNow(QStringLiteral("desktop-2"));
        QTRY_COMPARE(m_events.size(), 2);
        const QList<DesktopInfo> after = list();
        QCOMPARE(after.size(), 2);
        QCOMPARE(after.at(1).id, QStringLiteral("desktop-3"));
        QCOMPARE(after.at(1).number, 2);
        m_screens->removeScreen(QStringLiteral("DP-2"));
        QTRY_COMPARE(m_events.size(), 3);
        QCOMPARE(list().at(0).current.size() + list().at(1).current.size(), 1);
    }

    void activities()
    {
        const auto list = [this] {
            return ActivityList::fromJson(call(Target::Desktops, QStringLiteral("activities")).result.toObject());
        };
        const std::optional<ActivityList> before = list();
        QVERIFY(before);
        QVERIFY(before->available);
        QCOMPARE(before->current, QStringLiteral("work"));
        QCOMPARE(before->activities.size(), 2);
        QCOMPARE(before->activities.at(1).name, QStringLiteral("home"));

        subscribe(Target::Desktops, Event::ActivitiesChanged);
        m_activities->setCurrentActivityNow(QStringLiteral("home"));
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).second, QJsonObject({{QStringLiteral("current"), QStringLiteral("home")}}));
        QCOMPARE(list()->current, QStringLiteral("home"));

        // The next query finds a new name, and the event agrees with it.
        m_activities->renameActivity(QStringLiteral("home"), QStringLiteral("At home"));
        QCOMPARE(list()->activities.at(1).name, QStringLiteral("At home"));
        QTRY_COMPARE(m_events.size(), 2);
        list();
        QCOMPARE(m_events.size(), 2);
    }

    // A client that waits for one event leaves the change of the other event.
    void desktopsAndActivitiesApart()
    {
        readAll(Target::Desktops);
        m_client->subscribe(QString(Target::Desktops), QString(Event::ActivitiesChanged), {});
        QTRY_VERIFY(m_router->hasSubscribers(QString(Target::Desktops), QString(Event::ActivitiesChanged)));
        m_desktops->setCurrentDesktop(QStringLiteral("desktop-3"));
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);
        QVERIFY(!call(Target::Desktops, QStringLiteral("activities")).isError());
        m_client->subscribe(QString(Target::Desktops), QString(Event::Changed), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).first, QStringLiteral("desktops.changed"));
    }

    void activitiesThatChangeForAClientOfTheDesktops()
    {
        readAll(Target::Desktops);
        m_client->subscribe(QString(Target::Desktops), QString(Event::Changed), {});
        QTRY_VERIFY(m_router->hasSubscribers(QString(Target::Desktops), QString(Event::Changed)));
        m_activities->setCurrentActivityNow(QStringLiteral("home"));
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);
        QVERIFY(!call(Target::Desktops, QStringLiteral("list")).isError());
        m_client->subscribe(QString(Target::Desktops), QString(Event::ActivitiesChanged), {});
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(m_events.at(0).first, QStringLiteral("desktops.activitiesChanged"));
    }

    void hostOfAnExternalBridge()
    {
        PlacementIpcHost host(m_runtime.get(), HostOptions{.mode = HostOptions::Mode::ExternalBridge});
        IpcRouter router;
        QVERIFY(host.registerOn(router));
        const QVariant answer = router.invoke(QString(Target::Placement), QStringLiteral("status"), {});
        const auto status = PlacementStatus::fromJson(answer.toJsonObject());
        QVERIFY(status);
        QVERIFY(!status->inProcess);
    }

    // The host goes while the engine runs on and a change waits for its event.
    void hostGoesFirst()
    {
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        m_host.reset();
        QVERIFY(m_router->listTargets().isEmpty());
        QCoreApplication::processEvents();
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        QCoreApplication::processEvents();
    }

    // An event goes to the clients of each router.
    void twoRouters()
    {
        IpcRouter second;
        QVERIFY(m_host->registerOn(second));
        QVERIFY(m_host->registerOn(second));
        const QString path = m_dir->filePath(QStringLiteral("b.sock"));
        QVERIFY(second.start(path));
        IpcClient client;
        QVERIFY(client.connectToServer(path));
        int events = 0;
        connect(&client, &IpcClient::eventReceived, &client, [&events] {
            ++events;
        });
        bool subscribed = false;
        client.subscribe(QString(Target::Placement), QString(Event::StatusChanged), [&subscribed](const IpcReply&) {
            subscribed = true;
        });
        QTRY_VERIFY(subscribed);
        subscribe(Target::Placement, Event::StatusChanged);
        m_host->setSessionLocked(true);
        QTRY_COMPARE(events, 1);
        QTRY_COMPARE(m_events.size(), 1);
        m_host->unregister();
        QVERIFY(second.listTargets().isEmpty());
        QVERIFY(m_router->listTargets().isEmpty());
        QVERIFY(m_host->registerOn(*m_router));
        QCOMPARE(m_router->listTargets().size(), 10);
    }

    // All of the targets or none.
    void nameOfAnotherTarget()
    {
        IpcRouter router;
        QObject other;
        QVERIFY(router.registerTarget(QString(Target::Desktops), &other));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("desktops")));
        QVERIFY(!m_host->registerOn(router));
        QCOMPARE(router.listTargets(), QStringList{QString(Target::Desktops)});
        QCOMPARE(router.target(QString(Target::Desktops)), &other);
    }

    void engineStops()
    {
        // A change waits for its event.
        m_runtime->settings()->setScrollingEnabled(!m_runtime->settings()->scrollingEnabled());
        m_runtime->stop();
        QVERIFY(m_router->listTargets().isEmpty());
        QVERIFY(!m_host->registerOn(*m_router));
        // The access check of the router still asks the host.
        QVERIFY(m_host->hasTarget(QString(Target::Screens)));
        m_host->setSessionLocked(false);
        QVERIFY(m_host->isSessionLocked());
        m_runtime.reset();
        QCoreApplication::processEvents();
    }
};

} // namespace

QTEST_MAIN(TestPlacementIpcHost)
#include "test_placement_ipc_host.moc"
