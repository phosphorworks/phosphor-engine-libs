// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/// The runtime starts while older settings wait for their conversion, for example because the disk is full. Another
/// program converts them later. The runtime must not write the state from its start over the converted files.

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/EngineRuntime.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/WindowTracker.h>
#include <PhosphorLayer/ILayerShellTransport.h>
#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorScreens/IPhysicalScreenSource.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutSettingsStore.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>

#include <memory>

namespace ConversionElsewhereTest {

using namespace PhosphorEngineRuntime;
using PhosphorScreens::PhysicalScreen;
using PhosphorZones::AssignmentEntry;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;
using PhosphorZones::LayoutSettingsStore;

bool s_isDue = false;

class OneScreenSource final : public PhosphorScreens::IPhysicalScreenSource
{
    Q_OBJECT
public:
    QVector<PhysicalScreen> screens() const override
    {
        return {primaryScreen()};
    }
    PhysicalScreen primaryScreen() const override
    {
        return PhysicalScreen{
            .name = QStringLiteral("DP-1"),
            .identifier = QStringLiteral("Acme:DisplayA:1001"),
            .geometry = QRect(0, 0, 2560, 1440),
            .qscreen = nullptr,
        };
    }
};

class StubLayerShellTransport final : public PhosphorLayer::ILayerShellTransport
{
public:
    bool isSupported() const override
    {
        return false;
    }
    std::unique_ptr<PhosphorLayer::ITransportHandle> attach(QQuickWindow*,
                                                            const PhosphorLayer::TransportAttachArgs&) override
    {
        return nullptr;
    }
    CompositorLostCookie addCompositorLostCallback(CompositorLostCallback) override
    {
        return 1;
    }
    void removeCompositorLostCallback(CompositorLostCookie) override
    {
    }
};

QString configFile(const QString& name)
{
    return QFileInfo(ConfigDefaults::configFilePath()).absolutePath() + QLatin1Char('/') + name;
}

QJsonObject readObject(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool writeObject(const QString& path, const QJsonObject& object)
{
    const QByteArray bytes = QJsonDocument(object).toJson();
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
        && file.write(bytes) == bytes.size();
}

std::unique_ptr<Layout> makeLayout(const QString& name)
{
    auto layout = std::make_unique<Layout>(name);
    auto* const zone = new PhosphorZones::Zone(layout.get());
    zone->setRelativeGeometry(QRectF(0, 0, 0.5, 1));
    zone->setZoneNumber(1);
    layout->addZone(zone);
    return layout;
}

} // namespace ConversionElsewhereTest

using namespace ConversionElsewhereTest;

class TestConversionElsewhere : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("XDG_DATA_DIRS", m_dir.path().toUtf8());
        PhosphorPaths::setAppDirectoryName(QStringLiteral("test-conversion-elsewhere"));
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
        ConfigMigrationHost host = configMigrationHost();
        host.conversionIsDue = [](const QJsonObject&) {
            return s_isDue;
        };
        setConfigMigrationHost(host);
    }

    void theConvertedFilesStay_data()
    {
        QTest::addColumn<bool>("isSeen");
        QTest::addColumn<bool>("isReadAfterStop");
        QTest::newRow("the runtime reads them") << true << false;
        // The save at the stop finds the converted files and queues a read. It comes while the services go away.
        QTest::newRow("the runtime stops at once") << false << false;
        QTest::newRow("the runtime reads them after its stop") << false << true;
    }

    void theConvertedFilesStay()
    {
        QFETCH(bool, isSeen);
        QFETCH(bool, isReadAfterStop);
        const QString root = m_dir.path() + QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces);
        for (const char* name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString dir = root + QLatin1Char('/') + QLatin1String(name);
            QVERIFY(QDir().mkpath(dir));
            qputenv(name, dir.toUtf8());
        }
        s_isDue = true;
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<OneScreenSource>();
        platform.useGeometrySensors = false;
        EngineRuntime runtime(std::move(platform));
        QVERIFY(runtime.init());
        runtime.start();
        QVERIFY(runtime.settings()->configWaitsForConversion());
        LayoutRegistry* const layouts = runtime.layoutManager();
        // A change of the session, which the runtime saves after a moment and at its stop.
        const auto change = [layouts](const QString& name) {
            Layout* const layout = makeLayout(name).release();
            layout->setParent(layouts);
            layouts->addLayout(layout);
            layouts->setActiveLayout(layout);
        };
        change(QStringLiteral("While it waits"));
        QTest::qWait(700);
        QVERIFY(!QFile::exists(ConfigDefaults::sessionFilePath()));
        QVERIFY(!QFile::exists(configFile(QStringLiteral("quicklayouts.json"))));
        QVERIFY(!QFile::exists(configFile(QStringLiteral("layout-settings.json"))));

        // The other program. It writes the rules last.
        const auto converted = makeLayout(QStringLiteral("Converted"));
        const QString id = converted->id().toString();
        QVERIFY(writeObject(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QLatin1Char('/')
                                + ConfigDefaults::layoutsSubdir() + QLatin1Char('/')
                                + converted->id().toString(QUuid::WithoutBraces) + QStringLiteral(".json"),
                            converted->toJson()));
        const QJsonObject hidden{{QString(PhosphorZones::ZoneJsonKeys::HiddenFromSelector), true}};
        LayoutSettingsStore settings;
        settings.setSettingsFor(id, hidden);
        QVERIFY(settings.saveToFile(configFile(QStringLiteral("layout-settings.json"))));
        const QJsonObject snapping{{QStringLiteral("1"), id}};
        const QJsonObject quick{{QStringLiteral("snapping"), snapping},
                                {QStringLiteral("autotile"), QJsonObject()},
                                {QStringLiteral("scrolling"), QJsonObject()}};
        QVERIFY(writeObject(configFile(QStringLiteral("quicklayouts.json")), quick));
        const QJsonObject session{
            {ConfigDefaults::windowTrackingGroup(),
             QJsonObject{{ConfigDefaults::lastUsedZoneIdKey(), QStringLiteral("the zone of the last session")}}}};
        QVERIFY(writeObject(ConfigDefaults::sessionFilePath(), session));
        const int threshold = ConfigDefaults::adjacentThreshold() + 1;
        const auto writeConfig = [](int value) {
            const QJsonObject gaps{{ConfigDefaults::adjacentThresholdKey(), value}};
            return writeObject(ConfigDefaults::configFilePath(),
                               {{ConfigDefaults::versionKey(), configSchemaVersion()},
                                {QStringLiteral("Snapping"), QJsonObject{{QStringLiteral("Gaps"), gaps}}},
                                {QStringLiteral("Foreign"), QJsonObject{{QStringLiteral("a"), 1}}}});
        };
        QVERIFY(writeConfig(threshold));
        s_isDue = false;
        QVERIFY(PhosphorRules::RuleStore(ConfigDefaults::rulesFilePath())
                    .setAllRules({PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                        QStringLiteral("Converted"), QStringLiteral("Acme:DisplayA:1001"), 1, QString(),
                        QStringLiteral("snapping"), id, QString(), 100, QString())}));

        if (isSeen) {
            QTRY_VERIFY(!runtime.settings()->configUnreadable());
            QCOMPARE(runtime.settings()->adjacentThreshold(), threshold);
            QTRY_VERIFY(layouts->layoutById(converted->id()));
            QTRY_VERIFY(layouts->layoutById(converted->id())->hiddenFromSelector());
            QTRY_COMPARE(layouts->quickLayoutSlots(AssignmentEntry::Snapping).value(1), id);
            // The registry saves again, and keeps what it did not change.
            Layout* const mine = makeLayout(QStringLiteral("Mine")).release();
            mine->setParent(layouts);
            layouts->addLayout(mine);
            mine->setHiddenFromSelector(true);
            QTRY_VERIFY(!mine->isDirty());
            layouts->setQuickLayoutSlot(AssignmentEntry::Snapping, 2, mine->id().toString());
            change(QStringLiteral("After the conversion"));
            QTest::qWait(700);
            QCOMPARE(readObject(ConfigDefaults::sessionFilePath()), session);
        }
        // The stop saves this one.
        change(QStringLiteral("Before the stop"));
        QSignalSpy follows(runtime.settings(), &Settings::configUnreadableChanged);
        runtime.stop();
        QCOMPARE(runtime.settings()->adjacentThreshold(), threshold);
        QCOMPARE(follows.count(), 0);
        if (isReadAfterStop) {
            QTRY_COMPARE(follows.count(), 1);
            QVERIFY(!runtime.settings()->configUnreadable());
        }

        const QJsonObject after =
            readObject(configFile(QStringLiteral("quicklayouts.json"))).value(QStringLiteral("snapping")).toObject();
        QCOMPARE(after.value(QStringLiteral("1")).toString(), id);
        QCOMPARE(after.size(), isSeen ? 2 : 1);
        // The runtime never read the window places in that file, so it leaves them for the next start.
        QCOMPARE(readObject(ConfigDefaults::sessionFilePath()), session);
        LayoutSettingsStore saved;
        saved.loadFromFile(configFile(QStringLiteral("layout-settings.json")));
        QCOMPARE(saved.settingsFor(id), hidden);
        QCOMPARE(PhosphorRules::RuleStore(ConfigDefaults::rulesFilePath()).count(), 1);

        // The other program saves again. The read that still waits then finds a change while the runtime goes away.
        QVERIFY(writeConfig(threshold + 1));
    }

    void theSessionIsSavedAgain_data()
    {
        QTest::addColumn<QString>("convertedIds");
        QTest::addColumn<QStringList>("idsAfter");
        QTest::addColumn<bool>("isFileDeleted");
        const QStringList same{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")};
        QTest::newRow("the conversion leaves the session file alone") << QString() << same << false;
        // The rules get the numbers of now, so the next start must not move them by the ids of before.
        QTest::newRow("a desktop goes after the conversion") << QStringLiteral("a,b,c") << same.mid(1) << false;
        QTest::newRow("a desktop less than in the converted file") << QStringLiteral("x,a,b,c") << same << false;
        QTest::newRow("a reset deletes the converted file") << QStringLiteral("a,b,c") << same << true;
    }

    void theSessionIsSavedAgain()
    {
        QFETCH(QString, convertedIds);
        QFETCH(QStringList, idsAfter);
        QFETCH(bool, isFileDeleted);
        const QString root = m_dir.path() + QLatin1Char('/') + QUuid::createUuid().toString(QUuid::WithoutBraces);
        for (const char* name : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString dir = root + QLatin1Char('/') + QLatin1String(name);
            QVERIFY(QDir().mkpath(dir));
            qputenv(name, dir.toUtf8());
        }
        const auto sessionWith = [](const QString& ids) {
            return QJsonObject{
                {ConfigDefaults::windowTrackingGroup(), QJsonObject{{ConfigDefaults::knownDesktopIdsKey(), ids}}}};
        };
        const auto savedIds = [] {
            return readObject(ConfigDefaults::sessionFilePath())
                .value(ConfigDefaults::windowTrackingGroup())
                .toObject()
                .value(ConfigDefaults::knownDesktopIdsKey())
                .toString();
        };
        QVERIFY(writeObject(ConfigDefaults::sessionFilePath(), sessionWith(QStringLiteral("a,b"))));
        s_isDue = true;
        EngineRuntime::Platform platform;
        platform.layerShell = std::make_unique<StubLayerShellTransport>();
        platform.physicalScreens = std::make_unique<OneScreenSource>();
        platform.useGeometrySensors = false;
        EngineRuntime runtime(std::move(platform));
        QVERIFY(runtime.init());
        runtime.start();
        QVERIFY(runtime.settings()->configWaitsForConversion());
        runtime.windowTracker()->setKnownDesktopIds({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")});
        QTest::qWait(700);
        QCOMPARE(savedIds(), QStringLiteral("a,b"));

        if (!convertedIds.isEmpty()) {
            QVERIFY(writeObject(ConfigDefaults::sessionFilePath(), sessionWith(convertedIds)));
        }
        s_isDue = false;
        QVERIFY(writeObject(ConfigDefaults::configFilePath(), {{ConfigDefaults::versionKey(), configSchemaVersion()}}));
        QTRY_VERIFY(!runtime.settings()->configUnreadable());
        if (isFileDeleted) {
            QVERIFY(QFile::remove(ConfigDefaults::sessionFilePath()));
        }
        // The last one marks a change also when no desktop number moves.
        runtime.windowTracker()->setKnownDesktopIds(idsAfter);
        runtime.windowTracker()->setKnownDesktopIds(idsAfter + QStringList{QStringLiteral("d")});
        QTRY_COMPARE(savedIds(), (idsAfter + QStringList{QStringLiteral("d")}).join(QLatin1Char(',')));
        runtime.stop();
    }
};

QTEST_MAIN(TestConversionElsewhere)
#include "test_conversion_elsewhere.moc"
