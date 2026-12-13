// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// When the held settings signals of a screen rename go. The rename handler of
// the runtime, the workspace controller and the workspace wiring are slots of
// one signal, in that order. The held signals must reach the controller only
// after it has re-keyed, and a release that the wiring misses must still come.

#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ScreenRenameHold.h>
#include <PhosphorEngineRuntime/ScreenRenameRelease.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorEngineRuntime/SettingsInterfaces.h>

#include <PhosphorPaths/SuiteDirectories.h>
#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using PhosphorEngineRuntime::ScreenRenameRelease;
using PhosphorEngineRuntime::Settings;

namespace ScreenRenameReleaseTest {

const QString Bare = QStringLiteral("TST:Twin:1");
const QString Qualified = QStringLiteral("TST:Twin:1/DP-2");

/// The screen manager's screenIdentifierChanged, for the slots under test.
class ScreenSource : public QObject
{
    Q_OBJECT
Q_SIGNALS:
    void screenIdentifierChanged();
};

/// A settings model with a per-screen value on Bare, so that a rename to
/// Qualified sends perScreenAutotileSettingsChanged. The default backend
/// reads config.json in a fresh XDG home in the temporary directory.
struct World
{
    World()
        : store(dir.filePath(QStringLiteral("rules.json")))
    {
        valid = dir.isValid();
        for (const char* variable : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME", "XDG_CACHE_HOME"}) {
            const QString root = dir.filePath(QString::fromLatin1(variable));
            valid = valid && QDir().mkpath(root);
            qputenv(variable, QFile::encodeName(root));
        }
        backend = PhosphorEngineRuntime::createDefaultConfigBackend();
        store.load();
        settings = std::make_unique<Settings>(backend.get(), nullptr, &store, nullptr);
        settings->setPerScreenAutotileSetting(
            Bare, QString::fromLatin1(PhosphorEngineRuntime::PerScreenAutotileKey::InnerGap), 12);
    }

    QTemporaryDir dir;
    PhosphorRules::RuleStore store;
    std::unique_ptr<PhosphorConfig::IBackend> backend;
    std::unique_ptr<Settings> settings;
    bool valid = false;
};

} // namespace ScreenRenameReleaseTest

using namespace ScreenRenameReleaseTest;

class TestScreenRenameRelease : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorPaths::setAppDirectoryName(QStringLiteral("phosphor-engine-runtime-test"));
    }

    /// With a wiring, the held signals go from the wiring's slot, after the
    /// controller's slot. The backstop then finds nothing owed.
    void wiringReleasesAfterTheController()
    {
        World world;
        QVERIFY(world.valid);
        QSignalSpy autotile(world.settings.get(), &Settings::perScreenAutotileSettingsChanged);
        ScreenRenameRelease release;
        ScreenSource source;
        QObject wiring;

        connect(&source, &ScreenSource::screenIdentifierChanged, &release, [&]() {
            release.begin(world.settings.get(), &wiring);
            PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Bare, Qualified);
            release.finish(&wiring);
        });
        int seenByController = -1;
        connect(&source, &ScreenSource::screenIdentifierChanged, &wiring, [&]() {
            seenByController = int(autotile.size());
        });
        connect(&source, &ScreenSource::screenIdentifierChanged, &wiring, [&]() {
            release.releaseFromWiring();
        });

        Q_EMIT source.screenIdentifierChanged();
        QCOMPARE(seenByController, 0);
        QCOMPARE(autotile.size(), 1);
        QCOMPARE(release.owed(), 0);

        // The backstop finds nothing owed, so it does not close a hold that
        // it does not own.
        PhosphorEngineRuntime::ScreenRenameHold::begin(*world.settings);
        QCoreApplication::processEvents();
        QCOMPARE(release.owed(), 0);
        PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Qualified, Bare);
        QCOMPARE(autotile.size(), 1);
        PhosphorEngineRuntime::ScreenRenameHold::end(*world.settings);
        QCOMPARE(autotile.size(), 2);
    }

    /// A release that the wiring does not make comes at the next pass of the
    /// event loop.
    void backstopReleasesAMissedRelease()
    {
        World world;
        QVERIFY(world.valid);
        QSignalSpy autotile(world.settings.get(), &Settings::perScreenAutotileSettingsChanged);
        ScreenRenameRelease release;
        ScreenSource source;
        QObject wiring;

        connect(&source, &ScreenSource::screenIdentifierChanged, &release, [&]() {
            release.begin(world.settings.get(), &wiring);
            PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Bare, Qualified);
            release.finish(&wiring);
        });

        Q_EMIT source.screenIdentifierChanged();
        QCOMPARE(autotile.size(), 0);
        QCOMPARE(release.owed(), 1);

        QTRY_COMPARE(autotile.size(), 1);
        QCOMPARE(release.owed(), 0);
    }

    /// With no wiring, or with a wiring that the begin built or dropped, the
    /// release comes when the handler returns. Qt does not call a new
    /// wiring's slot in the current emission.
    void releaseAtOnceWithoutTheSameWiring_data()
    {
        QTest::addColumn<bool>("wiringAtBegin");
        QTest::addColumn<bool>("wiringAtFinish");
        QTest::newRow("no wiring") << false << false;
        QTest::newRow("built during the begin") << false << true;
        QTest::newRow("dropped during the begin") << true << false;
    }

    void releaseAtOnceWithoutTheSameWiring()
    {
        QFETCH(bool, wiringAtBegin);
        QFETCH(bool, wiringAtFinish);
        World world;
        QVERIFY(world.valid);
        QSignalSpy autotile(world.settings.get(), &Settings::perScreenAutotileSettingsChanged);
        ScreenRenameRelease release;
        auto before = wiringAtBegin ? std::make_unique<QObject>() : nullptr;
        auto after = wiringAtFinish ? std::make_unique<QObject>() : nullptr;

        release.begin(world.settings.get(), before.get());
        before.reset();
        PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Bare, Qualified);
        release.finish(after.get());
        QCOMPARE(autotile.size(), 1);
        QCOMPARE(release.owed(), 0);
    }

    /// A wiring destroyed since begin() does not match its old address.
    void aDestroyedWiringDoesNotMatchItsOldAddress()
    {
        World world;
        QVERIFY(world.valid);
        QSignalSpy autotile(world.settings.get(), &Settings::perScreenAutotileSettingsChanged);
        ScreenRenameRelease release;
        auto wiring = std::make_unique<QObject>();
        QObject* const oldAddress = wiring.get();
        release.begin(world.settings.get(), oldAddress);
        wiring.reset();
        PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Bare, Qualified);
        release.finish(oldAddress);
        QCOMPARE(autotile.size(), 1);
        QCOMPARE(release.owed(), 0);
    }

    /// A nested rename closes its own begin(). The inner one has no wiring
    /// and ends its hold at once, but the outer hold still holds the signals.
    void nestedRenamesCloseTheirOwnBegin()
    {
        World world;
        QVERIFY(world.valid);
        QSignalSpy autotile(world.settings.get(), &Settings::perScreenAutotileSettingsChanged);
        ScreenRenameRelease release;
        QObject wiring;

        release.begin(world.settings.get(), &wiring);
        release.begin(world.settings.get(), nullptr);
        PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Bare, Qualified);
        release.finish(nullptr);
        QCOMPARE(autotile.size(), 0);
        release.finish(&wiring);
        QCOMPARE(autotile.size(), 0);
        QCOMPARE(release.owed(), 1);

        release.releaseFromWiring();
        QCOMPARE(autotile.size(), 1);
        QCOMPARE(release.owed(), 0);
    }

    /// The teardown of the wiring releases what is still owed.
    void releaseOwedDrainsEveryRelease()
    {
        World world;
        QVERIFY(world.valid);
        QSignalSpy autotile(world.settings.get(), &Settings::perScreenAutotileSettingsChanged);
        ScreenRenameRelease release;
        QObject wiring;
        release.begin(world.settings.get(), &wiring);
        PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Bare, Qualified);
        release.finish(&wiring);
        release.begin(world.settings.get(), &wiring);
        release.finish(&wiring);
        QCOMPARE(release.owed(), 2);
        QCOMPARE(autotile.size(), 0);

        release.releaseOwed();
        QCOMPARE(release.owed(), 0);
        QCOMPARE(autotile.size(), 1);
    }

    /// of() makes one release as a direct child and finds it again. find()
    /// does not make one and skips a release deeper in the tree.
    void ofFindsTheSameDirectChild()
    {
        World world;
        QVERIFY(world.valid);
        QSignalSpy autotile(world.settings.get(), &Settings::perScreenAutotileSettingsChanged);
        QObject owner;
        auto* const child = new QObject(&owner);
        new ScreenRenameRelease(child);
        QCOMPARE(ScreenRenameRelease::find(owner), nullptr);

        ScreenRenameRelease& release = ScreenRenameRelease::of(owner);
        QCOMPARE(release.parent(), &owner);
        QCOMPARE(&ScreenRenameRelease::of(owner), &release);
        QCOMPARE(ScreenRenameRelease::find(owner), &release);

        // A begin through one call and a finish through another close the
        // same hold.
        ScreenRenameRelease::of(owner).begin(world.settings.get(), nullptr);
        PhosphorEngineRuntime::ScreenRenameHold::renamePerScreenSettings(*world.settings, Bare, Qualified);
        ScreenRenameRelease::of(owner).finish(nullptr);
        QCOMPARE(autotile.size(), 1);
    }

    /// A settings model destroyed while a release is owed is skipped.
    void aDestroyedSettingsIsSkipped()
    {
        auto world = std::make_unique<World>();
        QVERIFY(world->valid);
        ScreenRenameRelease release;
        QObject wiring;
        release.begin(world->settings.get(), &wiring);
        release.finish(&wiring);
        QCOMPARE(release.owed(), 1);
        // The owed release keeps a null pointer and is dropped.
        world.reset();
        release.releaseFromWiring();
        QCOMPARE(release.owed(), 0);

        // With no settings model, there is nothing to hold or release.
        release.begin(nullptr, &wiring);
        release.finish(&wiring);
        QCOMPARE(release.owed(), 0);
        // The wiring's slot runs on every rename, also with nothing owed.
        release.releaseFromWiring();
        QCOMPARE(release.owed(), 0);
    }
};

QTEST_MAIN(TestScreenRenameRelease)
#include "test_screen_rename_release.moc"
