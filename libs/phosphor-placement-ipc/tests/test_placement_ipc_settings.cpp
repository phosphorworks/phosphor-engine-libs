// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The target of the settings, as a client on a socket calls it.

#include "placementipcfixture.h"

#include <PhosphorAnimation/CurveRegistry.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRuntime/SettingsService.h>
#include <PhosphorIpc/IpcProtocol.h>

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QPair>

using namespace PlacementIpcTest;

namespace {

using PhosphorEngineRuntime::Settings;
using PhosphorEngineRuntime::SettingsService;

using CD = PhosphorEngineRuntime::ConfigDefaults;

const QString kShowOsd = QStringLiteral("showOsdOnLayoutSwitch");
const QString kGap = QStringLiteral("innerGap");
const QString kLists = QStringLiteral("snappingDisabledMonitors");
const QString kTree = QStringLiteral("shaderProfileTree");

class TestPlacementIpcSettings : public Fixture
{
    Q_OBJECT

private Q_SLOTS:
    void locked()
    {
        QStringList allowed;
        const QList<PhosphorIpc::IpcFunctionInfo> functions = m_router->functionInfo(QString(Target::Settings));
        for (const PhosphorIpc::IpcFunctionInfo& function : functions) {
            QVERIFY(function.lockClass);
            if (function.lockClass != PhosphorIpc::IpcLockClass::Refused) {
                allowed.append(function.name);
            }
        }
        allowed.sort();
        QCOMPARE(allowed, QStringList({QStringLiteral("get"), QStringLiteral("schema"), QStringLiteral("status")}));
        QVERIFY(values().contains(kTree));

        m_host->setSessionLocked(true);
        const QString code = QStringLiteral("SESSION_LOCKED");
        QCOMPARE(settings("set", {QJsonObject()}).errorCode, code);
        QCOMPARE(settings("preview", {QJsonObject()}).errorCode, code);
        QCOMPARE(settings("endPreview").errorCode, code);
        QCOMPARE(settings("runningWindows").errorCode, code);
    }

    /// A client gets the names of what a locked session left out.
    void unlock()
    {
        subscribe(Target::Settings, Event::Changed);
        m_host->setSessionLocked(true);
        const QJsonObject reduced = values();
        QVERIFY(reduced.contains(kGap));
        for (const QString& name :
             {kTree, QStringLiteral("animationShaderSearchPaths"), QStringLiteral("motionProfileTree"),
              QStringLiteral("decorationProfileTree"), QStringLiteral("overlayShaderTree")}) {
            QVERIFY2(!reduced.contains(name), qPrintable(name));
        }
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);
        m_host->setSessionLocked(false);
        QTRY_COMPARE(m_events.size(), 1);
        const QStringList keys = changedKeys(0);
        const QJsonObject all = values();
        QCOMPARE(keys.size(), all.size() - reduced.size());
        for (const QString& key : keys) {
            QVERIFY2(all.contains(key) && !reduced.contains(key), qPrintable(key));
        }
        // Only once.
        m_host->setSessionLocked(true);
        m_host->setSessionLocked(false);
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 1);
    }

    void names()
    {
        const IpcReply wrong = settings("get", {QJsonValue(QJsonArray{kGap, QStringLiteral("noSuch")})});
        QCOMPARE(wrong.errorCode, QString(Error::NoKey));
        QCOMPARE(wrong.errorDetail.value(QLatin1StringView("key")).toString(), QStringLiteral("noSuch"));
        QCOMPARE(settings("schema", {QJsonValue(QJsonArray{QStringLiteral("noSuch")})}).errorCode,
                 QString(Error::NoKey));
        QCOMPARE(faultOf(settings("get", {QJsonValue(QJsonArray{kGap, 3})})), QStringLiteral("INVALID_ARG keys 1"));
        QCOMPARE(settings("set", {QJsonObject{{QStringLiteral("noSuch"), 3}}}).errorCode, QString(Error::NoKey));
        QCOMPARE(settings("preview", {QJsonObject{{QStringLiteral("noSuch"), 3}}}).errorCode, QString(Error::NoKey));
        QCOMPARE(settings("get", {QJsonValue(QJsonArray{kGap})}).result.toObject().keys(), QStringList{kGap});
        // The file has no color, so it is the one of the theme.
        QVERIFY(values().value(QLatin1StringView("highlightColorRaw")).toString().isEmpty());
        QVERIFY(!values().value(QLatin1StringView("highlightColor")).toString().isEmpty());
    }

    /// The defaults of the schema are the values in effect of a new engine.
    void schema()
    {
        const QJsonObject schema = settings("schema").result.toObject();
        const QJsonObject now = values();
        QCOMPARE(schema.keys(), now.keys());
        for (auto it = schema.constBegin(); it != schema.constEnd(); ++it) {
            const QJsonObject entry = it.value().toObject();
            const QString type = entry.value(QLatin1StringView("type")).toString();
            QVERIFY2(!type.isEmpty(), qPrintable(it.key()));
            const bool isReadOnly = entry.value(QLatin1StringView("readOnly")).toBool();
            QCOMPARE(entry.contains(QLatin1StringView("default")), !isReadOnly);
            // An empty color follows the theme.
            if (!isReadOnly && !type.contains(QLatin1StringView("olor"))) {
                const QJsonValue value = entry.value(QLatin1StringView("default"));
                QVERIFY2(value == now.value(it.key()), qPrintable(it.key()));
            }
        }
        const QJsonObject gap = schema.value(kGap).toObject();
        QVERIFY(gap.value(QLatin1StringView("max")).toInt() > gap.value(QLatin1StringView("min")).toInt());
        QVERIFY(gap.value(QLatin1StringView("preview")).toBool());
        const QJsonObject duration = schema.value(QLatin1StringView("animationDuration")).toObject();
        QVERIFY(duration.contains(QLatin1StringView("max")));
        QVERIFY(!duration.value(QLatin1StringView("preview")).toBool());
        QVERIFY(
            !schema.value(QLatin1StringView("lockedScreens")).toObject().value(QLatin1StringView("preview")).toBool());
        QVERIFY(!schema.value(kLists).toObject().value(QLatin1StringView("preview")).toBool());
    }

    /// Each setting takes the value that it has, and nothing moves.
    void setWhatIsThere()
    {
        const QJsonObject schema = settings("schema").result.toObject();
        QJsonObject all = values();
        for (auto it = schema.constBegin(); it != schema.constEnd(); ++it) {
            if (it.value().toObject().value(QLatin1StringView("readOnly")).toBool()) {
                all.remove(it.key());
            }
        }
        subscribe(Target::Settings, Event::Changed);
        const IpcReply reply = settings("set", {all});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject(), all);
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);
        QVERIFY(errors().isEmpty());
    }

    void set()
    {
        subscribe(Target::Settings, Event::Changed);
        const int gap = values().value(kGap).toInt() + 3;
        const QJsonObject change{{kGap, gap},
                                 {kLists, QJsonArray{kScreenB}},
                                 {QStringLiteral("animationDuration"), 321}};
        const IpcReply reply = settings("set", {change});
        QCOMPARE(faultOf(reply), kNoFault);
        QCOMPARE(reply.result.toObject(), change);
        QCOMPARE(m_runtime->settings()->innerGap(), gap);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedKeys(0), change.keys());
        // The files have them.
        const Settings other;
        QCOMPARE(other.innerGap(), gap);
        QCOMPARE(other.animationDuration(), 321);
        QCOMPARE(other.disabledMonitors(PhosphorZones::AssignmentEntry::Snapping), QStringList{kScreenB});
        QCOMPARE(settings("set", {QJsonObject()}).result.toObject(), QJsonObject());
    }

    /// All 12 Editor.* settings round-trip over settings.get/set, reject invalid
    /// values without mutating prior state, and emit settings.changed only on change.
    void editorSettings()
    {
        const QJsonArray editorKeys{
            QStringLiteral("editorGridSnappingEnabled"),
            QStringLiteral("editorEdgeSnappingEnabled"),
            QStringLiteral("editorSnapIntervalX"),
            QStringLiteral("editorSnapIntervalY"),
            QStringLiteral("editorSnapOverrideModifier"),
            QStringLiteral("editorDuplicateShortcut"),
            QStringLiteral("editorSplitHorizontalShortcut"),
            QStringLiteral("editorSplitVerticalShortcut"),
            QStringLiteral("editorFillShortcut"),
            QStringLiteral("editorFillOnDropEnabled"),
            QStringLiteral("editorFillOnDropModifier"),
            QStringLiteral("editorBackgroundOpacity"),
        };

        // Defaults match ConfigDefaults via settings.get.
        const IpcReply initialReply = settings("get", {QJsonValue(editorKeys)});
        QCOMPARE(faultOf(initialReply), kNoFault);
        const QJsonObject initial = initialReply.result.toObject();
        QCOMPARE(initial.size(), 12);
        QCOMPARE(initial.value(QLatin1StringView("editorGridSnappingEnabled")).toBool(),
                 CD::editorGridSnappingEnabled());
        QCOMPARE(initial.value(QLatin1StringView("editorEdgeSnappingEnabled")).toBool(),
                 CD::editorEdgeSnappingEnabled());
        QCOMPARE(initial.value(QLatin1StringView("editorSnapIntervalX")).toDouble(), CD::editorSnapIntervalX());
        QCOMPARE(initial.value(QLatin1StringView("editorSnapIntervalY")).toDouble(), CD::editorSnapIntervalY());
        QCOMPARE(initial.value(QLatin1StringView("editorSnapOverrideModifier")).toInt(),
                 CD::editorSnapOverrideModifier());
        QCOMPARE(initial.value(QLatin1StringView("editorDuplicateShortcut")).toString(), CD::editorDuplicateShortcut());
        QCOMPARE(initial.value(QLatin1StringView("editorSplitHorizontalShortcut")).toString(),
                 CD::editorSplitHorizontalShortcut());
        QCOMPARE(initial.value(QLatin1StringView("editorSplitVerticalShortcut")).toString(),
                 CD::editorSplitVerticalShortcut());
        QCOMPARE(initial.value(QLatin1StringView("editorFillShortcut")).toString(), CD::editorFillShortcut());
        QCOMPARE(initial.value(QLatin1StringView("editorFillOnDropEnabled")).toBool(), CD::fillOnDropEnabled());
        QCOMPARE(initial.value(QLatin1StringView("editorFillOnDropModifier")).toInt(), CD::fillOnDropModifier());
        QCOMPARE(initial.value(QLatin1StringView("editorBackgroundOpacity")).toDouble(), CD::editorBackgroundOpacity());

        // Round-trip all 12 keys and confirm settings.changed fires with every changed key.
        subscribe(Target::Settings, Event::Changed);
        const QJsonObject updated{
            {QStringLiteral("editorGridSnappingEnabled"), false},
            {QStringLiteral("editorEdgeSnappingEnabled"), false},
            {QStringLiteral("editorSnapIntervalX"), 0.25},
            {QStringLiteral("editorSnapIntervalY"), 0.05},
            {QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::AltModifier | Qt::ControlModifier)},
            {QStringLiteral("editorDuplicateShortcut"), QStringLiteral("Ctrl+Shift+D")},
            {QStringLiteral("editorSplitHorizontalShortcut"), QStringLiteral("Ctrl+Alt+H")},
            {QStringLiteral("editorSplitVerticalShortcut"), QStringLiteral("Ctrl+Shift+V")},
            {QStringLiteral("editorFillShortcut"), QStringLiteral("Ctrl+Alt+F")},
            {QStringLiteral("editorFillOnDropEnabled"), false},
            {QStringLiteral("editorFillOnDropModifier"), static_cast<int>(Qt::NoModifier)},
            {QStringLiteral("editorBackgroundOpacity"), 0.35},
        };
        const IpcReply setReply = settings("set", {updated});
        QCOMPARE(faultOf(setReply), kNoFault);
        QCOMPARE(setReply.result.toObject(), updated);
        QCOMPARE(settings("get", {QJsonValue(editorKeys)}).result.toObject(), updated);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedKeys(0), updated.keys());

        // Persisted to disk.
        const Settings persisted;
        QCOMPARE(persisted.editorGridSnappingEnabled(), false);
        QCOMPARE(persisted.editorEdgeSnappingEnabled(), false);
        QCOMPARE(persisted.editorSnapIntervalX(), 0.25);
        QCOMPARE(persisted.editorSnapIntervalY(), 0.05);
        QCOMPARE(persisted.editorSnapOverrideModifier(), static_cast<int>(Qt::AltModifier | Qt::ControlModifier));
        QCOMPARE(persisted.editorDuplicateShortcut(), QStringLiteral("Ctrl+Shift+D"));
        QCOMPARE(persisted.editorSplitHorizontalShortcut(), QStringLiteral("Ctrl+Alt+H"));
        QCOMPARE(persisted.editorSplitVerticalShortcut(), QStringLiteral("Ctrl+Shift+V"));
        QCOMPARE(persisted.editorFillShortcut(), QStringLiteral("Ctrl+Alt+F"));
        QCOMPARE(persisted.fillOnDropEnabled(), false);
        QCOMPARE(persisted.fillOnDropModifier(), static_cast<int>(Qt::NoModifier));
        QCOMPARE(persisted.editorBackgroundOpacity(), 0.35);

        // No-op set emits no settings.changed notification.
        m_events.clear();
        QCOMPARE(faultOf(settings("set", {updated})), kNoFault);
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);

        // Invalid types and out-of-range values are rejected without mutating prior state or emitting changed.
        const QByteArray fileBefore = content();
        const QList<QPair<QString, QJsonValue>> badValues{
            {QStringLiteral("editorGridSnappingEnabled"), QStringLiteral("true")},
            {QStringLiteral("editorEdgeSnappingEnabled"), 1},
            {QStringLiteral("editorFillOnDropEnabled"), QJsonValue()},
            {QStringLiteral("editorSnapIntervalX"), 0.005},
            {QStringLiteral("editorSnapIntervalX"), 0.75},
            {QStringLiteral("editorSnapIntervalY"), -0.1},
            {QStringLiteral("editorSnapIntervalY"), QStringLiteral("0.2")},
            {QStringLiteral("editorBackgroundOpacity"), -0.01},
            {QStringLiteral("editorBackgroundOpacity"), 1.05},
            {QStringLiteral("editorBackgroundOpacity"), true},
            {QStringLiteral("editorSnapOverrideModifier"), -1},
            {QStringLiteral("editorSnapOverrideModifier"), 1},
            {QStringLiteral("editorSnapOverrideModifier"), 0x100},
            {QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::KeypadModifier)},
            {QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::GroupSwitchModifier)},
            {QStringLiteral("editorSnapOverrideModifier"), static_cast<int>(Qt::ShiftModifier | Qt::KeypadModifier)},
            {QStringLiteral("editorFillOnDropModifier"), static_cast<int>(Qt::AltModifier | 1)},
            {QStringLiteral("editorFillOnDropModifier"), 42},
            {QStringLiteral("editorFillOnDropModifier"), QStringLiteral("Shift")},
            {QStringLiteral("editorDuplicateShortcut"), QString()},
            {QStringLiteral("editorDuplicateShortcut"), QStringLiteral(" ")},
            {QStringLiteral("editorDuplicateShortcut"), QStringLiteral("   ")},
            {QStringLiteral("editorDuplicateShortcut"), QStringLiteral("\t")},
            {QStringLiteral("editorDuplicateShortcut"), QStringLiteral("\n")},
            {QStringLiteral("editorDuplicateShortcut"), QStringLiteral("NotAKey")},
            {QStringLiteral("editorSplitHorizontalShortcut"), QString()},
            {QStringLiteral("editorSplitHorizontalShortcut"), QStringLiteral("Ctrl+D, ")},
            {QStringLiteral("editorSplitVerticalShortcut"), QStringLiteral("Bogus+Key")},
            {QStringLiteral("editorSplitVerticalShortcut"), QStringLiteral("Ctrl+A, Ctrl+B, Ctrl+C, Ctrl+D, Ctrl+E")},
            {QStringLiteral("editorFillShortcut"), 123},
        };
        for (const auto& [key, bad] : badValues) {
            QJsonObject attempt{{QStringLiteral("editorBackgroundOpacity"), 0.9},
                                {QStringLiteral("editorGridSnappingEnabled"), true}};
            attempt.insert(key, bad);
            QCOMPARE(faultOf(settings("set", {attempt})), QStringLiteral("INVALID_ARG values ") + key);
        }
        QCOMPARE(settings("get", {QJsonValue(editorKeys)}).result.toObject(), updated);
        QCOMPARE(content(), fileBefore);
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 0);
    }

    void wrongValue_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QJsonValue>("value");
        QTest::newRow("type") << kGap << QJsonValue(QStringLiteral("8"));
        QTest::newRow("fraction") << kGap << QJsonValue(8.5);
        QTest::newRow("range") << kGap << QJsonValue(100000);
        QTest::newRow("null") << kGap << QJsonValue();
        QTest::newRow("animation") << QStringLiteral("animationDuration") << QJsonValue(-5);
        QTest::newRow("read-only") << QStringLiteral("motionProfileTree") << QJsonValue(QStringLiteral("{}"));
        QTest::newRow("list") << kLists << QJsonValue(QJsonArray{3});
        QTest::newRow("desktop") << QStringLiteral("snappingDisabledDesktops")
                                 << QJsonValue(QJsonArray{QStringLiteral("DP-1/none")});
        QTest::newRow("insert position") << QStringLiteral("autotileInsertPosition") << QJsonValue(77);
        QTest::newRow("color") << QStringLiteral("highlightColor") << QJsonValue(QStringLiteral("no color"));
    }

    /// One wrong value, and nothing changes.
    void wrongValue()
    {
        QFETCH(QString, name);
        QFETCH(QJsonValue, value);
        const QJsonObject before = values();
        QVERIFY2(before.contains(name), qPrintable(before.keys().join(QLatin1Char(' '))));
        const QByteArray file = content();
        const QList<PhosphorRules::Rule> rules = m_runtime->ruleService()->rulesForEdit();
        QSignalSpy changed(m_runtime->settings(), &Settings::settingsChanged);
        QJsonObject change{{kShowOsd, !before.value(kShowOsd).toBool()},
                           {QStringLiteral("autotileDisabledMonitors"), QJsonArray{kScreenA}},
                           {QStringLiteral("outerGap"), before.value(QLatin1StringView("outerGap")).toInt() + 1}};
        change.insert(name, value);
        QCOMPARE(faultOf(settings("set", {change})), QStringLiteral("INVALID_ARG values ") + name);
        QCOMPARE(values(), before);
        QCOMPARE(content(), file);
        QVERIFY(m_runtime->ruleService()->rulesForEdit() == rules);
        QCOMPARE(changed.size(), 0);
        QVERIFY(!m_runtime->settings()->hasModifiedKeys());
    }

    void refusedWrite_data()
    {
        QTest::addColumn<bool>("isRules");
        QTest::newRow("config.json") << false;
        QTest::newRow("rules.json") << true;
    }

    void refusedWrite()
    {
        QFETCH(bool, isRules);
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kShowOsd, false}, {kLists, QJsonArray{kScreenA}}}})), kNoFault);
        const QJsonObject before = values();
        const QByteArray file = content();
        const QJsonObject change{{kShowOsd, true}, {kLists, QJsonArray{kScreenB}}};
        {
            const RefusedWrites refused(isRules ? m_runtime->settings()->rulesFilePath() : path());
            QVERIFY(refused.isReady());
            QCOMPARE(faultOf(settings("set", {change})), QStringLiteral("WRITE_FAILED"));
            QCOMPARE(values(), before);
        }
        QCOMPARE(content(), file);
        QVERIFY(!m_runtime->settings()->hasModifiedKeys());
        const Settings other;
        QCOMPARE(other.disabledMonitors(PhosphorZones::AssignmentEntry::Snapping), QStringList{kScreenA});
        QCOMPARE(faultOf(settings("set", {change})), kNoFault);
        QCOMPARE(values().value(kShowOsd).toBool(), true);
    }

    /// The user repaired rules.json, and the engine did not read it again yet.
    void refusedWriteKeepsRepairedRules()
    {
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kLists, QJsonArray{kScreenA}}}})), kNoFault);
        QFile file(m_runtime->settings()->rulesFilePath());
        const auto write = [&file](const QByteArray& bytes) {
            const bool isWritten = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
            file.close();
            return isWritten;
        };
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray good = file.readAll();
        file.close();
        QVERIFY(write("{ broken"));
        m_runtime->reloadChangedFiles();
        m_runtime->setFileReloadEnabled(false);
        QVERIFY(write(good));
        {
            const RefusedWrites refused(path());
            QVERIFY(refused.isReady());
            const QJsonObject change{{kShowOsd, !values().value(kShowOsd).toBool()}, {kLists, QJsonArray{kScreenB}}};
            QCOMPARE(faultOf(settings("set", {change})), QStringLiteral("WRITE_FAILED"));
        }
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), good);
        file.close();
        QCOMPARE(values().value(kLists).toArray(), QJsonArray{kScreenA});
    }

    /// The change that reads repaired rules also tells which lists they move.
    void setTellsOfRepairedRules()
    {
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kLists, QJsonArray{kScreenA}}}})), kNoFault);
        QFile file(m_runtime->settings()->rulesFilePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray listed = file.readAll();
        file.close();
        const auto write = [&file](const QByteArray& bytes) {
            const bool isWritten = file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
            file.close();
            return isWritten;
        };
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kLists, QJsonArray()}}})), kNoFault);
        QVERIFY(write("{ broken"));
        m_runtime->reloadChangedFiles();
        m_runtime->setFileReloadEnabled(false);
        QVERIFY(write(listed));
        QSignalSpy moved(m_runtime->settings(), &Settings::disabledMonitorsChanged);
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kGap, values().value(kGap).toInt() + 1}}})), kNoFault);
        QCOMPARE(values().value(kLists).toArray(), QJsonArray{kScreenA});
        QCOMPARE(moved.size(), 1);
    }

    void preview()
    {
        const int gap = values().value(kGap).toInt();
        subscribe(Target::Settings, Event::Changed);
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, gap + 5}}})), kNoFault);
        QCOMPARE(m_runtime->settings()->innerGap(), gap + 5);
        QCOMPARE(values().value(kGap).toInt(), gap + 5);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedKeys(0), QStringList{kGap});
        // The next one replaces it.
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{QStringLiteral("outerGap"), gap + 6}}})), kNoFault);
        QCOMPARE(values().value(kGap).toInt(), gap);
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, gap + 5}}})), kNoFault);
        // A refused one leaves it.
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, -100}}})),
                 QStringLiteral("INVALID_ARG values innerGap"));
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kLists, QJsonArray()}}})),
                 QStringLiteral("INVALID_ARG values snappingDisabledMonitors"));
        QCOMPARE(values().value(kGap).toInt(), gap + 5);

        // Another change does not write it.
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kShowOsd, !values().value(kShowOsd).toBool()}}})), kNoFault);
        QCOMPARE(values().value(kGap).toInt(), gap + 5);
        QCOMPARE(Settings().innerGap(), gap);
        QVERIFY(m_runtime->settings()->save());
        QCOMPARE(Settings().innerGap(), gap);
        QVERIFY(!m_runtime->settings()->hasModifiedKeys());

        QCOMPARE(faultOf(settings("endPreview")), kNoFault);
        QCOMPARE(values().value(kGap).toInt(), gap);
        QCOMPARE(faultOf(settings("endPreview")), kNoFault);
    }

    /// A listener of these writes a file, or changes more than the look.
    void noPreview()
    {
        const QJsonObject schema = settings("schema").result.toObject();
        for (const char* const name :
             {"snappingEnabled", "autotileEnabled", "scrollingEnabled", "autotileSplitRatio", "autotileMasterCount",
              "defaultAutotileAlgorithm", "lockedScreens", "toggleCheatsheetShortcut"}) {
            const QJsonObject entry = schema.value(QLatin1StringView(name)).toObject();
            QVERIFY2(entry.contains(QLatin1StringView("default")), name);
            QVERIFY2(!entry.value(QLatin1StringView("preview")).toBool(), name);
            const QJsonObject change{{QLatin1String(name), entry.value(QLatin1StringView("default"))}};
            QCOMPARE(faultOf(settings("preview", {change})),
                     QStringLiteral("INVALID_ARG values ") + QLatin1String(name));
        }
    }

    /// The engine that tiles saves its own settings a moment after a change.
    void previewWhileTiling()
    {
        useMode(kScreenA, PhosphorZones::AssignmentEntry::Autotile);
        QVERIFY(m_runtime->settings()->save());
        QTest::qWait(700);
        const QByteArray before = content();
        QFile rules(m_runtime->settings()->rulesFilePath());
        QVERIFY(rules.open(QIODevice::ReadOnly));
        const QByteArray rulesBefore = rules.readAll();
        rules.close();
        const int gap = values().value(kGap).toInt() + 5;
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, gap}}})), kNoFault);
        QTest::qWait(700);
        QCOMPARE(content(), before);
        QCOMPARE(m_runtime->settings()->innerGap(), gap);
        QSignalSpy changed(m_runtime->settings(), &Settings::settingsChanged);
        m_runtime->stop();
        QCOMPARE(changed.size(), 0);
        QCOMPARE(content(), before);
        QVERIFY(rules.open(QIODevice::ReadOnly));
        QCOMPARE(rules.readAll(), rulesBefore);
    }

    /// The setter of the style also shows other numbers for the width and the radius.
    void previewOfAStyle()
    {
        const QString style = QStringLiteral("scrollingTabIndicatorStyle");
        const QString width = QStringLiteral("scrollingTabIndicatorWidth");
        const QJsonObject before = values();
        const int other = before.value(style).toInt() == 0 ? 1 : 0;
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{style, other}}})), kNoFault);
        // All of it ends with one of its settings.
        QCOMPARE(faultOf(settings("set", {QJsonObject{{style, before.value(style)}}})), kNoFault);
        QCOMPARE(values().value(width), before.value(width));
        QVERIFY(!m_runtime->settings()->hasPreview());
    }

    /// Two settings, and the file moves one.
    void previewEndsAsAWhole()
    {
        const QJsonObject before = values();
        const QString outer = QStringLiteral("outerGap");
        const int gap = before.value(kGap).toInt();
        const QJsonObject both{{kGap, gap + 5}, {outer, before.value(outer).toInt() + 5}};
        for (const bool isSetter : {true, false}) {
            QCOMPARE(faultOf(settings("preview", {both})), kNoFault);
            if (isSetter) {
                m_runtime->settings()->setInnerGap(gap + 2);
            } else {
                QCOMPARE(faultOf(settings("set", {QJsonObject{{kGap, gap + 1}}})), kNoFault);
            }
            QCOMPARE(values().value(outer), before.value(outer));
            QCOMPARE(values().value(kGap).toInt(), isSetter ? gap + 2 : gap + 1);
        }
    }

    void texts_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("isGood");
        const QString widths = QStringLiteral("scrollingPresetColumnWidths");
        QTest::newRow("spaces") << widths << QStringLiteral("0.25, 0.50") << true;
        QTest::newRow("thirds") << widths << QStringLiteral("0.33333333, 0.66666666") << true;
        QTest::newRow("no list") << widths << QStringLiteral("abc") << false;
        QTest::newRow("too large") << widths << QStringLiteral("0.4,7") << false;
        QTest::newRow("curve") << QStringLiteral("animationEasingCurve") << QStringLiteral("0.30, 1.0, 0.6, 1.00")
                               << true;
        QTest::newRow("twice") << widths << QStringLiteral("0.5,0.5") << true;
        QTest::newRow("almost twice") << widths << QStringLiteral("0.5,0.500001,0.5") << true;
        QTest::newRow("no curve") << QStringLiteral("animationEasingCurve") << QStringLiteral("no-curve") << false;
        QTest::newRow("tree") << kTree << QStringLiteral("no tree") << false;
        QTest::newRow("too long") << QStringLiteral("labelFontFamily") << QString(300, QLatin1Char('x')) << false;
    }

    /// The second time, the setting has the value already.
    void texts()
    {
        QFETCH(QString, name);
        QFETCH(QString, text);
        QFETCH(bool, isGood);
        QCOMPARE(faultOf(settings(
                     "set", {QJsonObject{{QStringLiteral("scrollingPresetColumnWidths"), QStringLiteral("0.4,0.6")}}})),
                 kNoFault);
        for (int i = 0; i < 2; ++i) {
            QCOMPARE(faultOf(settings("set", {QJsonObject{{name, text}}})),
                     isGood ? kNoFault : QStringLiteral("INVALID_ARG values ") + name);
        }
    }

    /// Other forms of a good value are no errors.
    void otherForms()
    {
        QJsonObject root = QJsonDocument::fromJson(content()).object();
        insertAt(root, CD::snappingEffectsGroup().split(QLatin1Char('.')), {{CD::osdOnLayoutSwitchKey(), 1}});
        insertAt(root, CD::scrollingGroup().split(QLatin1Char('.')),
                 {{CD::presetColumnWidthsKey(), QStringLiteral("0.25, 0.50, 0.5, ")}});
        insertAt(root, CD::orderingGroup().split(QLatin1Char('.')),
                 {{CD::snappingLayoutOrderKey(), QStringLiteral(" , ")}});
        insertAt(root, CD::tilingAlgorithmGroup().split(QLatin1Char('.')),
                 {{CD::perAlgorithmSettingsKey(),
                   QJsonObject{{QStringLiteral("bsp"), QJsonObject{{QStringLiteral("masterCount"), 2}}}}}});
        replaceGap(root, 7);
        QVERIFY(write(QJsonDocument(root).toJson()));
        m_runtime->reloadChangedFiles();
        QCOMPARE(errors(), QStringList());
    }

    /// The range of a member of an object, and an entry of a list
    void wrongMember()
    {
        QJsonObject root = QJsonDocument::fromJson(content()).object();
        insertAt(root, CD::tilingAlgorithmGroup().split(QLatin1Char('.')),
                 {{CD::perAlgorithmSettingsKey(),
                   QJsonObject{{QStringLiteral("bsp"), QJsonObject{{QStringLiteral("masterCount"), 9999}}}}}});
        insertAt(
            root, CD::animationsGroup().split(QLatin1Char('.')),
            {{CD::animationProfileKey(),
              QJsonObject{{QStringLiteral("duration"), -5}, {QStringLiteral("minDistance"), QStringLiteral("far")}}}});
        const auto trigger = [](double modifier) {
            return QJsonObject{{QStringLiteral("modifier"), modifier}, {QStringLiteral("mouseButton"), 0}};
        };
        // The setting rounds a number. A modifier that does not exist makes the whole list wrong.
        insertAt(root, CD::snappingBehaviorZoneSpanGroup().split(QLatin1Char('.')),
                 {{CD::triggersKey(), QJsonArray{trigger(1), trigger(2.7)}}});
        insertAt(root, CD::snappingBehaviorGroup().split(QLatin1Char('.')),
                 {{CD::triggersKey(), QJsonArray{trigger(1), trigger(999)}}});
        QVERIFY(write(QJsonDocument(root).toJson()));
        m_runtime->reloadChangedFiles();
        QCOMPARE(errors(),
                 QStringList(
                     {QStringLiteral("animationDuration changed"), QStringLiteral("animationMinDistance refused"),
                      QStringLiteral("autotilePerAlgorithmSettings changed"),
                      QStringLiteral("dragActivationTriggers refused"), QStringLiteral("zoneSpanTriggers changed")}));
    }

    /// A member that is no object
    void wrongObject()
    {
        QJsonObject root = QJsonDocument::fromJson(content()).object();
        insertAt(root, CD::tilingAlgorithmGroup().split(QLatin1Char('.')),
                 {{CD::perAlgorithmSettingsKey(), QJsonObject{{QStringLiteral("bsp"), 5}}}});
        QVERIFY(write(QJsonDocument(root).toJson()));
        m_runtime->reloadChangedFiles();
        QCOMPARE(errors(), QStringList{QStringLiteral("autotilePerAlgorithmSettings changed")});
    }

    /// A curve that only the registry of the engine has
    void curveOfTheUser()
    {
        static PhosphorAnimation::CurveRegistry registry;
        registry.registerFactory(QStringLiteral("my-curve"), [](const QString&, const QString&) {
            return PhosphorAnimation::CurveRegistry().tryCreate(QStringLiteral("0.30,1.00,0.60,1.00"));
        });
        m_runtime->settings()->setCurveRegistry(&registry);
        const QString curve = QStringLiteral("animationEasingCurve");
        QCOMPARE(faultOf(settings("set", {QJsonObject{{curve, QStringLiteral("my-curve")}}})), kNoFault);
        // The setting keeps the name of one that is gone.
        m_runtime->settings()->setAnimationEasingCurve(QStringLiteral("gone"));
        QCOMPARE(faultOf(settings("set", {QJsonObject{{curve, QStringLiteral("gone")}}})), kNoFault);
        QCOMPARE(faultOf(settings("set", {QJsonObject{{curve, QStringLiteral("other")}}})),
                 QStringLiteral("INVALID_ARG values ") + curve);
    }

    /// The text counts, so a client can give back all that it got, with one change.
    void bothNamesOfAColor()
    {
        const QString color = QStringLiteral("highlightColor");
        const QString raw = QStringLiteral("highlightColorRaw");
        const QString border = QStringLiteral("windowBorderColorActive");
        const QString borderRaw = QStringLiteral("windowBorderColorActiveRaw");
        const QString red = QStringLiteral("#80ff0000");
        const QJsonObject before = values();
        QVERIFY(before.contains(borderRaw));
        QCOMPARE(faultOf(settings("set", {QJsonObject{{color, before.value(color)}, {raw, red}}})), kNoFault);
        QCOMPARE(values().value(raw).toString(), red);
        QCOMPARE(faultOf(settings("set", {QJsonObject{{color, QStringLiteral("no color")}, {raw, red}}})),
                 QStringLiteral("INVALID_ARG values ") + color);
        // The border has no color of its own, so it follows the other one.
        QCOMPARE(faultOf(settings("set",
                                  {QJsonObject{{color, QStringLiteral("#ff00ff00")},
                                               {border, before.value(border)},
                                               {borderRaw, before.value(borderRaw)}}})),
                 kNoFault);
        QCOMPARE(values().value(borderRaw), before.value(borderRaw));
        QCOMPARE(values().value(border), values().value(color));
        QCOMPARE(faultOf(settings("set", {QJsonObject{{color, QStringLiteral("#123412341234")}}})), kNoFault);
    }

    /// The lists of what is off are in rules.json, and another target can change them.
    void listsOfTheRules()
    {
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kLists, QJsonArray{kScreenA}}}})), kNoFault);
        subscribe(Target::Settings, Event::Changed);
        int removed = 0;
        const QList<PhosphorRules::Rule> rules = m_runtime->ruleService()->rulesForEdit();
        for (const PhosphorRules::Rule& rule : rules) {
            const bool isDisabling = std::any_of(rule.actions.cbegin(), rule.actions.cend(), [](const auto& action) {
                return action.type == PhosphorEngineRules::ActionType::DisableEngine;
            });
            if (isDisabling) {
                QCOMPARE(faultOf(call(Target::Rules, QStringLiteral("remove"), {rule.id.toString()})), kNoFault);
                ++removed;
            }
        }
        QCOMPARE(removed, 1);
        QTRY_COMPARE(m_events.size(), 1);
        QCOMPARE(changedKeys(0), QStringList{kLists});
        QCOMPARE(values().value(kLists).toArray(), QJsonArray());
    }

    void previewEnds_data()
    {
        QTest::addColumn<int>("way");
        QTest::newRow("set") << 0;
        QTest::newRow("file") << 1;
        QTest::newRow("setter") << 2;
        QTest::newRow("batch") << 3;
    }

    /// A change of the same setting ends its preview.
    void previewEnds()
    {
        QFETCH(int, way);
        const int gap = values().value(kGap).toInt();
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, gap + 5}}})), kNoFault);
        switch (way) {
        case 0:
            QCOMPARE(faultOf(settings("set", {QJsonObject{{kGap, gap + 2}}})), kNoFault);
            break;
        case 1: {
            Settings other;
            other.setInnerGap(gap + 2);
            QVERIFY(other.save());
            m_runtime->reloadChangedFiles();
            break;
        }
        case 2:
            m_runtime->settings()->setInnerGap(gap + 2);
            break;
        default:
            QVERIFY(m_runtime->settingsService()->setSettings({{kGap, gap + 2}}));
            break;
        }
        QCOMPARE(m_runtime->settings()->innerGap(), gap + 2);
        QCOMPARE(faultOf(settings("endPreview")), kNoFault);
        QCOMPARE(m_runtime->settings()->innerGap(), gap + 2);
    }

    /// Setting the value that the file has ends the preview too.
    void setOfTheFileValueEndsThePreview()
    {
        const int gap = values().value(kGap).toInt();
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, gap + 5}}})), kNoFault);
        const IpcReply reply = settings("set", {QJsonObject{{kGap, gap}}});
        QCOMPARE(reply.result.toObject().value(kGap).toInt(), gap);
        QVERIFY(!m_runtime->settings()->hasPreview());
    }

    void previewOfAnotherClient()
    {
        const int gap = values().value(kGap).toInt();
        auto other = std::make_unique<IpcClient>();
        QVERIFY(other->connectToServer(m_dir->filePath(QStringLiteral("a.sock"))));
        std::optional<IpcReply> answer;
        other->call(QString(Target::Settings), QStringLiteral("preview"), {QJsonObject{{kGap, gap + 5}}},
                    [&answer](const IpcReply& reply) {
                        answer = reply;
                    });
        QTRY_VERIFY(answer);
        QCOMPARE(faultOf(*answer), kNoFault);
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, gap + 6}}})), QStringLiteral("BUSY"));
        QCOMPARE(faultOf(settings("endPreview")), QStringLiteral("BUSY"));
        QCOMPARE(m_runtime->settings()->innerGap(), gap + 5);
        other->close();
        QTRY_COMPARE(m_runtime->settings()->innerGap(), gap);
        QCOMPARE(faultOf(settings("preview", {QJsonObject{{kGap, gap + 6}}})), kNoFault);
        m_host->unregister();
        QCOMPARE(m_runtime->settings()->innerGap(), gap);
    }

    void applied()
    {
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kGap, 7}}})), kNoFault);
        m_runtime->reloadChangedFiles();
        subscribe(Target::Settings, Event::Applied);
        QCOMPARE(file().value(QLatin1StringView("file")).toString(), QStringLiteral("config.json"));
        QCOMPARE(file().value(QLatin1StringView("hash")).toString(), hashOf(content()));

        // A gap that is too large, and a switch that is a text.
        QByteArray changed = content();
        QVERIFY(changed.contains("7"));
        QJsonObject root = QJsonDocument::fromJson(changed).object();
        replaceGap(root, 100000);
        insertAt(root, CD::snappingEffectsGroup().split(QLatin1Char('.')),
                 {{CD::osdOnLayoutSwitchKey(), QStringLiteral("perhaps")}});
        changed = QJsonDocument(root).toJson();
        QVERIFY(write(changed));
        m_runtime->reloadChangedFiles();
        QTRY_COMPARE(m_events.size(), 1);
        const QJsonObject event = m_events.at(0).second;
        QCOMPARE(event, file());
        QCOMPARE(event.value(QLatin1StringView("hash")).toString(), hashOf(changed));
        QCOMPARE(errors(), QStringList({QStringLiteral("innerGap changed"), kShowOsd + QStringLiteral(" refused")}));

        // The same file again is no news.
        m_runtime->reloadChangedFiles();
        QTest::qWait(20);
        QCOMPARE(m_events.size(), 1);

        const QJsonObject before = values();
        QVERIFY(write("{ broken"));
        m_runtime->reloadChangedFiles();
        QTRY_COMPARE(m_events.size(), 2);
        QCOMPARE(errors(), QStringList{QStringLiteral(" unreadable")});
        QCOMPARE(file().value(QLatin1StringView("hash")).toString(), hashOf("{ broken"));
        QCOMPARE(values(), before);
        QCOMPARE(faultOf(settings("set", {QJsonObject{{kGap, 9}}})), QStringLiteral("WRITE_FAILED"));
    }

    /// All the defaults, written out, are no errors.
    void writtenDefaults()
    {
        const Settings& engine = *m_runtime->settings();
        QJsonObject root;
        const auto& groups = engine.schema().groups;
        for (auto group = groups.constBegin(); group != groups.constEnd(); ++group) {
            QJsonObject keys;
            for (const PhosphorConfig::KeyDef& def : group.value()) {
                keys.insert(def.key, QJsonValue::fromVariant(engine.value(group.key(), def.key)));
            }
            insertAt(root, group.key().split(QLatin1Char('.')), keys);
        }
        const QJsonObject now = QJsonDocument::fromJson(content()).object();
        for (auto it = now.constBegin(); it != now.constEnd(); ++it) {
            if (!it.value().isObject()) {
                root.insert(it.key(), it.value());
            }
        }
        QVERIFY(write(QJsonDocument(root).toJson()));
        m_runtime->reloadChangedFiles();
        QCOMPARE(errors(), QStringList());
    }

    void readsNothingWithoutAClient()
    {
        ReadCounter counter;
        const auto taken = [&counter] {
            QStringList parts = std::exchange(counter.parts(), {});
            parts.removeIf([](const QString& part) {
                return !part.startsWith(QLatin1StringView("settings"));
            });
            return parts;
        };
        const auto change = [this] {
            m_runtime->settings()->setInnerGap(m_runtime->settings()->innerGap() + 1);
            m_runtime->reloadChangedFiles();
            QTest::qWait(20);
        };
        change();
        QCOMPARE(taken(), QStringList());
        values();
        QCOMPARE(taken(), QStringList{QStringLiteral("settings")});
        values();
        QCOMPARE(taken(), QStringList());
        m_client->subscribe(QString(Target::Settings), QString(Event::Changed), {});
        QTest::qWait(20);
        taken();
        change();
        const QStringList parts = taken();
        QVERIFY(!parts.isEmpty());
        QVERIFY(!parts.contains(QStringLiteral("settings file")));
    }

    void runningWindows()
    {
        QCOMPARE(faultOf(settings("runningWindows")), QString(Error::NoCompositor));
        m_runtime->compositorConnected(QStringLiteral("test"));
        SettingsService* const service = m_runtime->settingsService();
        const QMetaObject::Connection answer =
            connect(service, &SettingsService::runningWindowsRequested, service, [service] {
                service->provideRunningWindows(QStringLiteral(
                    R"([{"windowClass":"editor","rawWindowClass":"x","appName":"Editor","caption":"Text",
                        "desktopFile":"org.example.editor"}])"));
            });
        const QJsonObject window{{QStringLiteral("appId"), QStringLiteral("org.example.editor")},
                                 {QStringLiteral("title"), QStringLiteral("Text")},
                                 {QStringLiteral("windowClass"), QStringLiteral("editor")}};
        QCOMPARE(settings("runningWindows").result.toArray(), QJsonArray{window});
        // One that is gone does not answer.
        disconnect(answer);
        QCOMPARE(faultOf(settings("runningWindows")), QString(Error::NoCompositor));
    }

private:
    IpcReply settings(const char* function, const QJsonArray& args = {})
    {
        return call(Target::Settings, QString::fromLatin1(function), args);
    }
    QJsonObject values()
    {
        return settings("get").result.toObject();
    }
    QStringList changedKeys(int event) const
    {
        return m_events.at(event).second.value(QLatin1StringView("keys")).toVariant().toStringList();
    }
    QJsonObject file()
    {
        return settings("status").result.toObject().value(QLatin1StringView("applied")).toArray().at(0).toObject();
    }
    /// The key and the reason of each error
    QStringList errors()
    {
        QStringList result;
        const QJsonArray list = file().value(QLatin1StringView("errors")).toArray();
        for (const QJsonValue& error : list) {
            result.append(error[QLatin1StringView("key")].toString() + QLatin1Char(' ')
                          + error[QLatin1StringView("reason")].toString());
        }
        result.sort();
        return result;
    }
    QString path() const
    {
        return m_runtime->settings()->configFilePath();
    }
    QByteArray content() const
    {
        QFile file(path());
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    bool write(const QByteArray& bytes) const
    {
        QFile file(path());
        return QDir().mkpath(QFileInfo(path()).path()) && file.open(QIODevice::WriteOnly)
            && file.write(bytes) == bytes.size();
    }
    static QString hashOf(const QByteArray& bytes)
    {
        return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    }
    static void insertAt(QJsonObject& object, QStringList path, const QJsonObject& keys)
    {
        const QString name = path.takeFirst();
        QJsonObject inner = object.value(name).toObject();
        if (path.isEmpty()) {
            for (auto it = keys.constBegin(); it != keys.constEnd(); ++it) {
                inner.insert(it.key(), it.value());
            }
        } else {
            insertAt(inner, path, keys);
        }
        object.insert(name, inner);
    }
    static void replaceGap(QJsonObject& root, int gap)
    {
        insertAt(root, CD::gapsGroup().split(QLatin1Char('.')), {{CD::innerGapKey(), gap}});
    }
};

} // namespace

QTEST_MAIN(TestPlacementIpcSettings)
#include "test_placement_ipc_settings.moc"
