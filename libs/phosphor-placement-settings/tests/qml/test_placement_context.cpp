// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// PlacementContext: the settings that the composition installs reach every
// QML engine, and settings that go leave null. The zone colors of
// Phosphor.Components follow the same settings.

#include "qml/placementcontext.h"

#include "helpers/IsolatedConfigGuard.h"
#include "helpers/KirigamiGuard.h"

#include <PhosphorConfig/HostDirectory.h>
#include <PhosphorConfig/IBackend.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorPlacementControlCore/PlacementControlSession.h>
#include <PhosphorPlacementControlCore/PlacementHostResolver.h>

#include <QDir>
#include <QFileInfo>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using PhosphorEngineRuntime::Settings;
using PhosphorPlacementControlCore::PlacementControlSession;
using PhosphorPlacementControlCore::ResolvedPlacementHost;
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

// A QML object that reads the settings of the context and the settings that
// the zone colors of Phosphor.Components read.
std::unique_ptr<QObject> createZoneColorReader(QQmlEngine& engine)
{
    QQmlComponent component(&engine);
    component.setData(
        QByteArrayLiteral("import QtQuick\n"
                          "import org.phosphor.placementsettings\n"
                          "import Phosphor.Components as Components\n"
                          "QtObject {\n"
                          "    readonly property QtObject settings: PlacementContext.settings\n"
                          "    readonly property QtObject source: Components.ZoneColorDefaults.settingsSource\n"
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
        PlacementContext::setSession(nullptr);
    }

    /// The zone colors follow the settings also when the first file that
    /// reads PlacementContext does not import Phosphor.Components: the
    /// singleton looks ZoneColorDefaults up by its module, which loads the
    /// module. First in the class, because the types of a QML module are
    /// registered for the whole process once a file imports it.
    void zoneColorDefaults_followWithoutAnImportOfTheComponents()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        PlacementContext::setSettings(&settings);
        QQmlComponent first(&engine);
        first.setData(QByteArrayLiteral("import QtQuick\n"
                                        "import org.phosphor.placementsettings\n"
                                        "QtObject {\n"
                                        "    readonly property QtObject settings: PlacementContext.settings\n"
                                        "}\n"),
                      QUrl());
        const std::unique_ptr<QObject> settingsReader(first.create());
        QVERIFY2(settingsReader, qPrintable(first.errorString()));
        QCOMPARE(settingsReader->property("settings").value<QObject*>(), &settings);

        const std::unique_ptr<QObject> reader = createZoneColorReader(engine);
        QVERIFY(reader);
        QCOMPARE(reader->property("source").value<QObject*>(), &settings);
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
        PlacementContext context(nullptr);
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

    /// The zone colors of Phosphor.Components read the installed settings in
    /// every engine that reads the context, so a zone preview of a page
    /// shows the colors of the user, and no host has to set them.
    void zoneColorDefaults_followTheSettings()
    {
        IsolatedConfigGuard guard;
        auto settings = std::make_unique<Settings>();
        QQmlEngine engine;
        REQUIRE_KIRIGAMI(engine);
        PlacementContext::setSettings(settings.get());
        const std::unique_ptr<QObject> reader = createZoneColorReader(engine);
        QVERIFY(reader);
        QCOMPARE(reader->property("source").value<QObject*>(), settings.get());

        Settings other;
        PlacementContext::setSettings(&other);
        QCOMPARE(reader->property("source").value<QObject*>(), &other);

        // QML reads a destroyed object as null by itself, so the step after
        // it shows that the context still follows the settings.
        PlacementContext::setSettings(settings.get());
        settings.reset();
        QCOMPARE(reader->property("source").value<QObject*>(), nullptr);
        PlacementContext::setSettings(&other);
        QCOMPARE(reader->property("source").value<QObject*>(), &other);
        PlacementContext::setSettings(nullptr);
        QCOMPARE(reader->property("source").value<QObject*>(), nullptr);
    }

    void session_exposesHostMetadataDeduplicatesAndClearsOnDestroy()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString configPath = dir.filePath(QStringLiteral("ctx/config.json"));
        QVERIFY(QDir().mkpath(QFileInfo(configPath).absolutePath()));

        std::unique_ptr<PhosphorConfig::IBackend> backend =
            PhosphorEngineRuntime::createConfigBackend(configPath, std::nullopt);
        QVERIFY(backend != nullptr);

        PhosphorConfig::HostDescriptor desc;
        desc.id = QStringLiteral("host-ctx");
        desc.name = QStringLiteral("Host Context");
        desc.backend = QStringLiteral("json");
        desc.configPath = configPath;
        desc.capabilities = {QStringLiteral("dynamic-workspaces"), QStringLiteral("kwin-effects")};

        ResolvedPlacementHost host;
        host.source = ResolvedPlacementHost::Source::HostDirectory;
        host.configPath = configPath;
        host.descriptor = desc;

        auto session = PlacementControlSession::create(nullptr, host, backend.get());
        QVERIFY(session != nullptr);

        PlacementContext ctx(nullptr);
        QCOMPARE(ctx.session(), nullptr);
        QVERIFY(ctx.hostId().isEmpty());
        QVERIFY(ctx.hostName().isEmpty());
        QVERIFY(ctx.hostCapabilities().isEmpty());
        QVERIFY(!ctx.hasHostCapability(QStringLiteral("dynamic-workspaces")));

        QSignalSpy spy(&ctx, &PlacementContext::sessionChanged);
        PlacementContext::setSession(session.get());
        PlacementContext::setSession(session.get()); // duplicate must not notify again
        QCOMPARE(spy.count(), 1);
        QCOMPARE(PlacementContext::installedSession(), session.get());
        QCOMPARE(ctx.session(), session.get());
        QCOMPARE(ctx.hostId(), QStringLiteral("host-ctx"));
        QCOMPARE(ctx.hostName(), QStringLiteral("Host Context"));
        QCOMPARE(ctx.hostCapabilities(), desc.capabilities);
        QVERIFY(ctx.hasHostCapability(QStringLiteral("dynamic-workspaces")));
        QVERIFY(!ctx.hasHostCapability(QStringLiteral("compositor-outputs")));

        // QML engine sees session properties and updates when destroyed.
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(
            QByteArrayLiteral(
                "import QtQuick\n"
                "import org.phosphor.placementsettings\n"
                "QtObject {\n"
                "    readonly property QtObject session: PlacementContext.session\n"
                "    readonly property string hostId: PlacementContext.hostId\n"
                "    readonly property string hostName: PlacementContext.hostName\n"
                "    readonly property var caps: PlacementContext.hostCapabilities\n"
                "    readonly property bool hasDyn: PlacementContext.hasHostCapability('dynamic-workspaces')\n"
                "}\n"),
            QUrl());
        const std::unique_ptr<QObject> reader(component.create());
        QVERIFY2(reader, qPrintable(component.errorString()));
        QCOMPARE(reader->property("session").value<QObject*>(), session.get());
        QCOMPARE(reader->property("hostId").toString(), QStringLiteral("host-ctx"));
        QCOMPARE(reader->property("hostName").toString(), QStringLiteral("Host Context"));
        QCOMPARE(reader->property("caps").toStringList(), desc.capabilities);
        QCOMPARE(reader->property("hasDyn").toBool(), true);

        spy.clear();
        session.reset();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(PlacementContext::installedSession(), nullptr);
        QCOMPARE(ctx.session(), nullptr);
        QVERIFY(ctx.hostId().isEmpty());
        QVERIFY(ctx.hostName().isEmpty());
        QVERIFY(ctx.hostCapabilities().isEmpty());
        QVERIFY(!ctx.hasHostCapability(QStringLiteral("dynamic-workspaces")));
        QCOMPARE(reader->property("session").value<QObject*>(), nullptr);
        QVERIFY(reader->property("hostId").toString().isEmpty());
    }
};

QTEST_MAIN(TestPlacementContext)
#include "test_placement_context.moc"
