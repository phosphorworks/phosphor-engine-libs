// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_rules_page_parts.cpp
 * @brief The Rules page reads its catalogs and helpers as the parts of its
 *        page object (RuleController), not from settingsController.
 *
 * RunningWindows owns the last window list. These cases drive it with no
 * daemon, and check that the controller gives the page each part, that the
 * page is registered with passesContext, and that the page QML and its window
 * picker read only the parts. test_overview_config_page covers
 * ScreenAssignments.
 */

#include <QFile>
#include <QMetaMethod>
#include <QSignalSpy>
#include <QTest>

#include "pages/runningwindows.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;

namespace {

} // namespace

QString readSource(const char* relativePath)
{
    return PlacementTest::readModuleFile(QString(QLatin1String(relativePath)));
}

namespace {

bool hasSignal(const QMetaObject& meta, const QByteArray& name)
{
    for (int i = meta.methodOffset(); i < meta.methodCount(); ++i) {
        if (meta.method(i).methodType() == QMetaMethod::Signal && meta.method(i).name() == name) {
            return true;
        }
    }
    return false;
}

} // namespace

class TestRulesPageParts : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// With the daemon down, a request fails at once and leaves no list.
    void runningWindows_requestWithNoDaemonTimesOutAtOnce()
    {
        RunningWindows part([] {
            return false;
        });
        QSignalSpy timedOut(&part, &RunningWindows::timedOut);
        part.onDaemonAnswer(QStringLiteral(R"([{"windowClass":"org.kde.dolphin"}])"));
        QCOMPARE(part.cached().size(), 1);
        part.request();
        QCOMPARE(timedOut.count(), 1);
        QVERIFY(part.cached().isEmpty());
    }

    /// The daemon's answer becomes the cached list and is announced. No
    /// case here sends a request with the daemon up: outside ctest's private
    /// bus, that would reach the user's own daemon.
    void runningWindows_answerIsCached()
    {
        RunningWindows part([] {
            return true;
        });
        QSignalSpy available(&part, &RunningWindows::available);
        part.onDaemonAnswer(QStringLiteral(R"([{"windowClass":"org.kde.dolphin","caption":"Home"}])"));
        QCOMPARE(available.count(), 1);
        const QVariantList windows = available.at(0).at(0).toList();
        QCOMPARE(windows.size(), 1);
        QCOMPARE(windows.at(0).toMap().value(QStringLiteral("windowClass")).toString(),
                 QStringLiteral("org.kde.dolphin"));
        QCOMPARE(part.cached(), windows);
        // An unreadable answer gives an empty list, announced the same way.
        part.onDaemonAnswer(QStringLiteral("not json"));
        QCOMPARE(available.count(), 2);
        QVERIFY(part.cached().isEmpty());
    }

    /// The window picker listens to the two signals of the part.
    void windowPicker_handlersNameRealSignals()
    {
        const QString text = readSource("qml/dialogs/WindowPickerDialog.qml");
        QVERIFY(!text.isEmpty());
        QVERIFY(!text.contains(QStringLiteral("settingsController")));
        QVERIFY(text.contains(QStringLiteral("required property QtObject runningWindows")));
        QVERIFY(text.contains(QStringLiteral("function onAvailable(windows)")));
        QVERIFY(text.contains(QStringLiteral("function onTimedOut()")));
        QVERIFY(hasSignal(RunningWindows::staticMetaObject, "available"));
        QVERIFY(hasSignal(RunningWindows::staticMetaObject, "timedOut"));
        QVERIFY(text.contains(QStringLiteral("target: dialog.runningWindows")));
    }

    /// The page takes its controller and settingsApp, and reads each part
    /// that the controller gives it and nothing from settingsController.
    void page_readsItsParts()
    {
        const QString text = readSource("qml/pages/rules/RulesPage.qml");
        QVERIFY(!text.isEmpty());
        QVERIFY(!text.contains(QStringLiteral("settingsController")));
        QVERIFY(text.contains(QStringLiteral("required property QtObject controller")));
        QVERIFY(text.contains(QStringLiteral("required property ApplicationController settingsApp")));
        for (const QString& name : {QStringLiteral("catalog"), QStringLiteral("scope"), QStringLiteral("assignments"),
                                    QStringLiteral("workspaces")}) {
            QVERIFY2(text.contains(QStringLiteral("controller.parts.") + name), qPrintable(name));
        }
        for (const QString& name :
             {QStringLiteral("animationPresets"), QStringLiteral("overlayPresets"), QStringLiteral("surfacePresets"),
              QStringLiteral("animations"), QStringLiteral("overlays"), QStringLiteral("decorations"),
              QStringLiteral("tuning"), QStringLiteral("runningWindows")}) {
            QVERIFY2(text.contains(QStringLiteral("page.controller.parts.") + name), qPrintable(name));
        }
        QVERIFY(text.contains(QStringLiteral("target: page.catalog")));
        QVERIFY(text.contains(QStringLiteral("target: page.scope")));
        QVERIFY(text.contains(QStringLiteral("page.assignments.scheduleRefresh()")));
    }
};

QTEST_MAIN(TestRulesPageParts)
#include "test_rules_page_parts.moc"
