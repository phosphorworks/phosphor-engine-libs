// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// PlacementContext: the settings that the composition installs reach every
// QML engine, and settings that go leave null.

#include "qml/placementcontext.h"

#include "helpers/IsolatedConfigGuard.h"

#include <PhosphorEngineRuntime/Settings.h>

#include <QQmlComponent>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QTest>

#include <memory>

using PhosphorEngineRuntime::Settings;
using PhosphorPlacementSettings::PlacementContext;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

// A QML object that binds to the settings of the context.
std::unique_ptr<QObject> createReader(QQmlEngine& engine)
{
    QQmlComponent component(&engine);
    component.setData(QByteArrayLiteral("import QtQuick\n"
                                        "import org.phosphor.placementsettings\n"
                                        "QtObject {\n"
                                        "    readonly property QtObject settings: PlacementContext.settings\n"
                                        "    readonly property bool present: PlacementContext.settings !== null\n"
                                        "}\n"),
                      QUrl());
    std::unique_ptr<QObject> object(component.create());
    if (!object) {
        qWarning() << component.errorString();
    }
    return object;
}

} // namespace

class TestPlacementContext : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void cleanup()
    {
        PlacementContext::setSettings(nullptr);
    }

    /// Settings installed before or after an engine reads the singleton
    /// reach the bindings of every engine.
    void settings_reachEveryEngine()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        QQmlEngine first;
        const std::unique_ptr<QObject> before = createReader(first);
        QVERIFY(before);
        QCOMPARE(before->property("present").toBool(), false);

        PlacementContext::setSettings(&settings);
        QCOMPARE(PlacementContext::installedSettings(), &settings);
        QCOMPARE(before->property("settings").value<QObject*>(), &settings);

        QQmlEngine second;
        const std::unique_ptr<QObject> after = createReader(second);
        QVERIFY(after);
        QCOMPARE(after->property("settings").value<QObject*>(), &settings);

        PlacementContext::setSettings(nullptr);
        QCOMPARE(before->property("present").toBool(), false);
        QCOMPARE(after->property("present").toBool(), false);
    }

    /// The same settings again do not notify.
    void settings_notifyOnlyOnAChange()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        PlacementContext context;
        QSignalSpy spy(&context, &PlacementContext::settingsChanged);
        PlacementContext::setSettings(&settings);
        PlacementContext::setSettings(&settings);
        QCOMPARE(spy.count(), 1);
    }

    /// Settings that are destroyed while they are installed leave null, and
    /// the bindings read null, not the destroyed object.
    void destroyedSettings_leaveNull()
    {
        IsolatedConfigGuard guard;
        auto settings = std::make_unique<Settings>();
        QQmlEngine engine;
        const std::unique_ptr<QObject> reader = createReader(engine);
        QVERIFY(reader);
        PlacementContext::setSettings(settings.get());
        QCOMPARE(reader->property("present").toBool(), true);

        settings.reset();
        QCOMPARE(PlacementContext::installedSettings(), nullptr);
        QCOMPARE(reader->property("present").toBool(), false);
    }
};

QTEST_MAIN(TestPlacementContext)
#include "test_placement_context.moc"
