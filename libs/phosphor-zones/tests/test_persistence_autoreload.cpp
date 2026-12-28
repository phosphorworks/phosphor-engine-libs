// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorEngineRules/MatchFields.h>
#include <PhosphorEngineRules/Registration.h>
#include <PhosphorFsLoader/FileLock.h>
#include <PhosphorLayoutApi/AspectRatioClass.h>
#include <PhosphorRules/FieldRegistry.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutSettingsStore.h>
#include <PhosphorZones/ScrollingTemplate.h>
#include <PhosphorZones/ScrollingTemplateStore.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include <chrono>
#include <optional>
#include <unistd.h>

namespace {

using PhosphorZones::AssignmentEntry;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;
using PhosphorZones::LayoutSettingsStore;
using PhosphorZones::ScrollingTemplate;
using PhosphorZones::ScrollingTemplateStore;
using PhosphorZones::WrongSetting;
using PhosphorZones::Zone;

bool writeAtomicBytes(const QString& path, const QByteArray& bytes)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

bool writeAtomicJson(const QString& path, const QJsonObject& obj)
{
    return writeAtomicBytes(path, QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

QJsonObject makeLayoutJson(const QUuid& id, const QString& name)
{
    QJsonObject relGeo;
    relGeo.insert(PhosphorZones::ZoneJsonKeys::X, 0.0);
    relGeo.insert(PhosphorZones::ZoneJsonKeys::Y, 0.0);
    relGeo.insert(PhosphorZones::ZoneJsonKeys::Width, 1.0);
    relGeo.insert(PhosphorZones::ZoneJsonKeys::Height, 1.0);

    QJsonObject zone;
    zone.insert(PhosphorZones::ZoneJsonKeys::Id, QUuid::createUuid().toString());
    zone.insert(PhosphorZones::ZoneJsonKeys::ZoneNumber, 1);
    zone.insert(PhosphorZones::ZoneJsonKeys::RelativeGeometry, relGeo);

    QJsonObject layout;
    layout.insert(PhosphorZones::ZoneJsonKeys::Id, id.toString());
    layout.insert(PhosphorZones::ZoneJsonKeys::Name, name);
    layout.insert(PhosphorZones::ZoneJsonKeys::Zones, QJsonArray{zone});
    return layout;
}

ScrollingTemplate makeTemplate(const QUuid& id, const QString& name)
{
    ScrollingTemplate templ;
    templ.id = id;
    templ.name = name;
    templ.presetColumnWidths = {0.5, 1.0};
    templ.presetWindowHeights = {0.5, 1.0};
    return templ;
}

} // namespace

class TestPersistenceAutoReload : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        PhosphorEngineRules::registerAllActions(PhosphorRules::ActionRegistry::instance());
        PhosphorEngineRules::registerPlacementFields(PhosphorRules::FieldRegistry::instance());
    }

    /// Another program holds the lock of the layout file or of the file with the settings. The change stays in memory,
    /// also through a reload, and reaches the files by itself.
    void layouts_changeWaitsForTheLock_data()
    {
        QTest::addColumn<bool>("isSettingsFile");
        QTest::newRow("layout file") << false;
        QTest::newRow("settings file") << true;
    }
    void layouts_changeWaitsForTheLock()
    {
        using namespace std::chrono_literals;
        using PhosphorFsLoader::FileLock;
        QFETCH(const bool, isSettingsFile);
        QTemporaryDir tempDir;
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const auto pathOf = [&layoutDir](const QUuid& id) {
            return QStringLiteral("%1/%2.json").arg(layoutDir, id.toString(QUuid::WithoutBraces));
        };
        const QUuid id = QUuid::createUuid();
        const QUuid other = QUuid::createUuid();
        QVERIFY(writeAtomicJson(pathOf(id), makeLayoutJson(id, QStringLiteral("Mine"))));
        QVERIFY(writeAtomicJson(pathOf(other), makeLayoutJson(other, QStringLiteral("Other"))));
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLiveReload(false);
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        // The files are as the registry writes them.
        registry.layoutById(id)->setShowZoneNumbers(!registry.layoutById(id)->showZoneNumbers());
        registry.setRetryInterval(20ms);
        FileLock::setDefaultTimeout(0ms);
        const auto restore = qScopeGuard([] {
            FileLock::setDefaultTimeout(std::chrono::milliseconds(FileLock::DefaultTimeoutMs));
        });
        const bool shown = !registry.layoutById(id)->showZoneNumbers();
        const auto isInFiles = [&] {
            PhosphorRules::RuleStore rules(tempDir.filePath(QStringLiteral("rules.json")));
            LayoutRegistry reader(&rules, QStringLiteral("phosphor-test/layouts"));
            reader.setLiveReload(false);
            reader.setLayoutDirectory(layoutDir);
            reader.loadLayouts();
            const Layout* const layout = reader.layoutById(id);
            return layout && layout->name() == QLatin1String("Changed") && layout->showZoneNumbers() == shown;
        };

        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        std::optional<FileLock> lock(FileLock::acquire(isSettingsFile ? settingsPath : pathOf(id)));
        QVERIFY(lock->isLocked());
        registry.layoutById(id)->setShowZoneNumbers(shown);
        registry.layoutById(id)->setName(QStringLiteral("Changed"));
        QVERIFY(registry.layoutById(id)->isDirty());
        QVERIFY(!registry.savePending());

        QVERIFY(writeAtomicJson(pathOf(other), makeLayoutJson(other, QStringLiteral("Other 2"))));
        registry.reloadChangedFiles();
        QCOMPARE(registry.layoutById(other)->name(), QStringLiteral("Other 2"));
        QCOMPARE(registry.layoutById(id)->name(), QStringLiteral("Changed"));
        registry.loadLayouts();
        QCOMPARE(registry.layouts().size(), 2);
        QCOMPARE(registry.layoutById(id)->name(), QStringLiteral("Changed"));
        QTest::qWait(60);
        QVERIFY(!isInFiles());

        // The host keeps all saves back for a while.
        bool maySave = false;
        ruleStore.setSaveCondition([&maySave] {
            return maySave;
        });
        lock.reset();
        QTest::qWait(60);
        registry.reloadChangedFiles();
        QCOMPARE(registry.layoutById(id)->name(), QStringLiteral("Changed"));
        QVERIFY(!isInFiles());
        maySave = true;
        registry.reloadChangedFiles();
        QVERIFY(!registry.layoutById(id)->isDirty());
        QVERIFY(isInFiles());
        QVERIFY(registry.savePending());
        ruleStore.setSaveCondition({});

        // An explicit command reports the failure and changes nothing, now or later.
        lock.emplace(FileLock::acquire(pathOf(id)));
        QVERIFY(!registry.changeLayout(id, [](Layout& layout) {
            layout.setName(QStringLiteral("Refused"));
        }));
        lock.reset();
        QTest::qWait(60);
        QCOMPARE(registry.layoutById(id)->name(), QStringLiteral("Changed"));
        QVERIFY(isInFiles());
    }

    /// A setting that the user cleared waits for the file of the layout. A reload with another setting of another
    /// program does not bring it back.
    void layouts_waitingSettingStaysCleared()
    {
        using namespace std::chrono_literals;
        using PhosphorFsLoader::FileLock;
        QTemporaryDir tempDir;
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QUuid id = QUuid::createUuid();
        const QString path = QStringLiteral("%1/%2.json").arg(layoutDir, id.toString(QUuid::WithoutBraces));
        QVERIFY(writeAtomicJson(path, makeLayoutJson(id, QStringLiteral("Main"))));
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLiveReload(false);
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        registry.layoutById(id)->setHiddenFromSelector(true);
        QVERIFY(!registry.layoutById(id)->isDirty());
        registry.setRetryInterval(20ms);
        FileLock::setDefaultTimeout(0ms);
        const auto restore = qScopeGuard([] {
            FileLock::setDefaultTimeout(std::chrono::milliseconds(FileLock::DefaultTimeoutMs));
        });

        std::optional<FileLock> lock(FileLock::acquire(path));
        QVERIFY(lock->isLocked());
        registry.layoutById(id)->setHiddenFromSelector(false);
        QVERIFY(registry.layoutById(id)->isDirty());
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        LayoutSettingsStore theirs;
        QVERIFY(theirs.loadFromFile(settingsPath));
        QJsonObject settings = theirs.settingsFor(id.toString());
        QVERIFY(settings.value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool());
        settings.insert(PhosphorZones::ZoneJsonKeys::ZonePadding, 7);
        theirs.setSettingsFor(id.toString(), settings);
        QVERIFY(theirs.saveToFile(settingsPath));
        registry.reloadChangedFiles();
        QCOMPARE(registry.layoutById(id)->zonePadding(), 7);
        QVERIFY(!registry.layoutById(id)->hiddenFromSelector());

        lock.reset();
        QTRY_VERIFY(!registry.layoutById(id)->isDirty());
        LayoutSettingsStore stored;
        QVERIFY(stored.loadFromFile(settingsPath));
        const QJsonObject after = stored.settingsFor(id.toString());
        QCOMPARE(after.value(PhosphorZones::ZoneJsonKeys::ZonePadding).toInt(), 7);
        QVERIFY(!after.value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool());
    }

    /// Two layouts wait. One gets its file, and then takes the change of another program. The other one stays gone when
    /// that program deletes it.
    void layouts_waitingLayoutsFollowOtherPrograms()
    {
        using namespace std::chrono_literals;
        using PhosphorFsLoader::FileLock;
        QTemporaryDir tempDir;
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const auto pathOf = [&layoutDir](const QUuid& id) {
            return QStringLiteral("%1/%2.json").arg(layoutDir, id.toString(QUuid::WithoutBraces));
        };
        const QUuid saved = QUuid::createUuid();
        const QUuid deleted = QUuid::createUuid();
        QVERIFY(writeAtomicJson(pathOf(saved), makeLayoutJson(saved, QStringLiteral("Saved"))));
        QVERIFY(writeAtomicJson(pathOf(deleted), makeLayoutJson(deleted, QStringLiteral("Deleted"))));
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLiveReload(false);
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        registry.setRetryInterval(20ms);
        FileLock::setDefaultTimeout(0ms);
        const auto restore = qScopeGuard([] {
            FileLock::setDefaultTimeout(std::chrono::milliseconds(FileLock::DefaultTimeoutMs));
        });

        std::optional<FileLock> savedLock(FileLock::acquire(pathOf(saved)));
        std::optional<FileLock> deletedLock(FileLock::acquire(pathOf(deleted)));
        QVERIFY(savedLock->isLocked() && deletedLock->isLocked());
        registry.layoutById(saved)->setName(QStringLiteral("Saved 2"));
        registry.layoutById(deleted)->setName(QStringLiteral("Deleted 2"));
        savedLock.reset();
        QTRY_VERIFY(!registry.layoutById(saved)->isDirty());
        QVERIFY(registry.layoutById(deleted)->isDirty());

        QVERIFY(writeAtomicJson(pathOf(saved), makeLayoutJson(saved, QStringLiteral("Theirs"))));
        registry.reloadChangedFiles();
        QCOMPARE(registry.layoutById(saved)->name(), QStringLiteral("Theirs"));
        QCOMPARE(registry.layoutById(deleted)->name(), QStringLiteral("Deleted 2"));

        QVERIFY(QFile::remove(pathOf(deleted)));
        deletedLock.reset();
        QTest::qWait(60);
        QVERIFY(!QFile::exists(pathOf(deleted)));
        registry.saveLayouts();
        QVERIFY(!QFile::exists(pathOf(deleted)));
        registry.reloadChangedFiles();
        QVERIFY(!registry.layoutById(deleted));
        QVERIFY(!QFile::exists(pathOf(deleted)));
        QCOMPARE(registry.layouts().size(), 1);
    }

    void quickLayouts_missingBlankCorruptPreservesPrior()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString quickPath = tempDir.filePath(QStringLiteral("quicklayouts.json"));

        const QUuid layoutId = QUuid::createUuid();
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutId.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutId, QStringLiteral("Main"))));

        PhosphorRules::RuleStore ruleStore(rulesPath);
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLiveReload(false);
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        registry.loadAssignments();

        registry.setQuickLayoutSlot(AssignmentEntry::Snapping, 1, layoutId.toString());
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Snapping).value(1), layoutId.toString());
        QVERIFY(!registry.quickLayoutsLoadFailed());

        // Missing file on reload keeps prior slots intact.
        QVERIFY(QFile::remove(quickPath));
        registry.loadAssignments();
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Snapping).value(1), layoutId.toString());

        // 0-byte truncated file keeps prior slots and refuses writes until repaired.
        QVERIFY(writeAtomicBytes(quickPath, QByteArray{}));
        registry.loadAssignments();
        QVERIFY(registry.quickLayoutsLoadFailed());
        QVERIFY(registry.quickLayoutsBlankFile());
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Snapping).value(1), layoutId.toString());
        QVERIFY(!registry.applyQuickLayoutSlotEdits({{AssignmentEntry::Snapping, 2, layoutId.toString()}}));

        // Corrupt JSON keeps prior slots and refuses writes.
        QVERIFY(writeAtomicBytes(quickPath, QByteArrayLiteral("{corrupt")));
        registry.loadAssignments();
        QVERIFY(registry.quickLayoutsLoadFailed());
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Snapping).value(1), layoutId.toString());
        QVERIFY(!registry.applyQuickLayoutSlotEdits({{AssignmentEntry::Snapping, 2, layoutId.toString()}}));

        // Repair restores normal reads and writes.
        const QJsonObject repaired{
            {QStringLiteral("snapping"), QJsonObject{{QStringLiteral("1"), layoutId.toString()}}},
            {QStringLiteral("autotile"), QJsonObject{}},
            {QStringLiteral("scrolling"), QJsonObject{}},
        };
        QVERIFY(writeAtomicJson(quickPath, repaired));
        registry.loadAssignments();
        QVERIFY(!registry.quickLayoutsLoadFailed());
        QVERIFY(registry.applyQuickLayoutSlotEdits({{AssignmentEntry::Autotile, 3, QStringLiteral("autotile:bsp")}}));
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Autotile).value(3), QStringLiteral("autotile:bsp"));
    }

    void quickLayouts_threeWayMergePreservesConcurrentWriter()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));

        const QUuid layoutA = QUuid::createUuid();
        const QUuid layoutB = QUuid::createUuid();
        const QUuid layoutC = QUuid::createUuid();
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutA.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutA, QStringLiteral("A"))));
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutB.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutB, QStringLiteral("B"))));
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutC.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutC, QStringLiteral("C"))));

        // Seed base state: snapping slot 1 = A, snapping slot 4 = B.
        PhosphorRules::RuleStore seedRules(rulesPath);
        LayoutRegistry seed(&seedRules, QStringLiteral("phosphor-test/layouts"));
        seed.setLiveReload(false);
        seed.setLayoutDirectory(layoutDir);
        seed.loadLayouts();
        seed.loadAssignments();
        QVERIFY(seed.applyQuickLayoutSlotEdits({
            {AssignmentEntry::Snapping, 1, layoutA.toString()},
            {AssignmentEntry::Snapping, 4, layoutB.toString()},
        }));

        // Two independent registries load the same base.
        PhosphorRules::RuleStore rules1(rulesPath);
        LayoutRegistry reg1(&rules1, QStringLiteral("phosphor-test/layouts"));
        reg1.setLiveReload(false);
        reg1.setLayoutDirectory(layoutDir);
        reg1.loadLayouts();
        reg1.loadAssignments();

        PhosphorRules::RuleStore rules2(rulesPath);
        LayoutRegistry reg2(&rules2, QStringLiteral("phosphor-test/layouts"));
        reg2.setLiveReload(false);
        reg2.setLayoutDirectory(layoutDir);
        reg2.loadLayouts();
        reg2.loadAssignments();

        // Writer 2 adds snapping slot 2 = C and tiling slot 1 = "autotile:bsp".
        QVERIFY(reg2.applyQuickLayoutSlotEdits({
            {AssignmentEntry::Snapping, 2, layoutC.toString()},
            {AssignmentEntry::Autotile, 1, QStringLiteral("autotile:bsp")},
        }));

        // Writer 1 (still on the old base) deletes snapping slot 4 and adds snapping slot 3 = B.
        QVERIFY(reg1.applyQuickLayoutSlotEdits({
            {AssignmentEntry::Snapping, 4, QString()},
            {AssignmentEntry::Snapping, 3, layoutB.toString()},
        }));

        // Reload in a third reader: writer 1's delete & add AND writer 2's additions all survive.
        PhosphorRules::RuleStore rules3(rulesPath);
        LayoutRegistry reg3(&rules3, QStringLiteral("phosphor-test/layouts"));
        reg3.setLiveReload(false);
        reg3.setLayoutDirectory(layoutDir);
        reg3.loadLayouts();
        reg3.loadAssignments();

        const auto snap = reg3.quickLayoutSlots(AssignmentEntry::Snapping);
        const auto tile = reg3.quickLayoutSlots(AssignmentEntry::Autotile);
        QCOMPARE(snap.value(1), layoutA.toString());
        QCOMPARE(snap.value(2), layoutC.toString());
        QCOMPARE(snap.value(3), layoutB.toString());
        QVERIFY(!snap.contains(4));
        QCOMPARE(tile.value(1), QStringLiteral("autotile:bsp"));
    }

    void quickLayouts_watcherReloadsExternallyAndSuppressesSelfWrite()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString quickPath = tempDir.filePath(QStringLiteral("quicklayouts.json"));

        const QUuid layoutA = QUuid::createUuid();
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutA.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutA, QStringLiteral("A"))));

        PhosphorRules::RuleStore ruleStore(rulesPath);
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setWatchDebounceForTest(20);
        registry.loadLayouts();
        registry.loadAssignments();
        registry.startWatching();

        // Self-write emits once directly, and watcher echo must emit 0 additional signals.
        QSignalSpy spy(&registry, &LayoutRegistry::quickLayoutSlotsChanged);
        QVERIFY(registry.applyQuickLayoutSlotEdits({{AssignmentEntry::Snapping, 1, layoutA.toString()}}));
        QCOMPARE(spy.count(), 1);
        QTest::qWait(80);
        QCOMPARE(spy.count(), 1);

        // External write reloads live and emits once.
        const QJsonObject external{
            {QStringLiteral("snapping"), QJsonObject{{QStringLiteral("1"), layoutA.toString()}}},
            {QStringLiteral("autotile"), QJsonObject{{QStringLiteral("2"), QStringLiteral("autotile:master-stack")}}},
            {QStringLiteral("scrolling"), QJsonObject{}},
        };
        QVERIFY(writeAtomicJson(quickPath, external));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 2000);
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Autotile).value(2),
                 QStringLiteral("autotile:master-stack"));
    }

    void layoutSettings_missingBlankCorruptAndThreeWayMerge()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        const QString idA = QUuid::createUuid().toString();
        const QString idB = QUuid::createUuid().toString();

        // Seed initial state.
        LayoutSettingsStore seed;
        seed.setSettingsFor(idA,
                            QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, false},
                                        {PhosphorZones::ZoneJsonKeys::AutoAssign, false}});
        QVERIFY(seed.saveToFile(settingsPath));

        // Missing/blank/corrupt preserves prior state and refuses writes.
        LayoutSettingsStore store1;
        store1.loadFromFile(settingsPath);
        QVERIFY(!store1.loadFailed());

        QVERIFY(QFile::remove(settingsPath));
        store1.loadFromFile(settingsPath);
        QVERIFY(!store1.settingsFor(idA).isEmpty());

        QVERIFY(writeAtomicBytes(settingsPath, QByteArray{}));
        store1.loadFromFile(settingsPath);
        QVERIFY(store1.loadFailed());
        QVERIFY(store1.blankFile());
        QVERIFY(!store1.settingsFor(idA).isEmpty());
        QVERIFY(!store1.saveToFile(settingsPath));

        // A store that starts on the empty file refuses too: another process still runs with the settings.
        for (const QByteArray& blank : {QByteArray(), QByteArrayLiteral(" \n\t\n")}) {
            QVERIFY(writeAtomicBytes(settingsPath, blank));
            LayoutSettingsStore started;
            started.loadFromFile(settingsPath);
            QVERIFY(started.loadFailed());
            QVERIFY(started.blankFile());
            started.setSettingsFor(idB, QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}});
            QVERIFY(!started.saveToFile(settingsPath));
            // Also when the file became empty after the start.
            LayoutSettingsStore unread;
            unread.setSettingsFor(idB, QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}});
            QVERIFY(!unread.saveToFile(settingsPath));
            QFile file(settingsPath);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), blank);
        }

        QVERIFY(writeAtomicBytes(settingsPath, QByteArrayLiteral("{bad")));
        store1.loadFromFile(settingsPath);
        QVERIFY(store1.loadFailed());
        QVERIFY(!store1.saveToFile(settingsPath));

        // Repair file and test 3-way merge across two stores on individual fields and layout IDs.
        QVERIFY(QFile::remove(settingsPath));
        QVERIFY(seed.saveToFile(settingsPath));
        LayoutSettingsStore writerA;
        LayoutSettingsStore writerB;
        writerA.loadFromFile(settingsPath);
        writerB.loadFromFile(settingsPath);

        // Writer B flips autoAssign on idA and hides idB.
        QJsonObject bObjA = writerB.settingsFor(idA);
        bObjA.insert(PhosphorZones::ZoneJsonKeys::AutoAssign, true);
        writerB.setSettingsFor(idA, bObjA);
        writerB.setSettingsFor(idB, QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}});
        QVERIFY(writerB.saveToFile(settingsPath));

        // Writer A (on old base) flips hiddenFromSelector on idA only.
        QJsonObject aObjA = writerA.settingsFor(idA);
        aObjA.insert(PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true);
        writerA.setSettingsFor(idA, aObjA);
        QVERIFY(writerA.saveToFile(settingsPath));

        // Verify merged disk holds BOTH fields on idA AND idB's entry.
        LayoutSettingsStore reader;
        reader.loadFromFile(settingsPath);
        QVERIFY(!reader.loadFailed());
        QCOMPARE(reader.settingsFor(idA).value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool(), true);
        QCOMPARE(reader.settingsFor(idA).value(PhosphorZones::ZoneJsonKeys::AutoAssign).toBool(), true);
        QCOMPARE(reader.settingsFor(idB).value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool(), true);
    }

    void layouts_watcherAddEditDeleteAndTransientBadRead()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        QVERIFY(QDir().mkpath(layoutDir));

        const QUuid layoutId = QUuid::createUuid();
        const QString filePath =
            layoutDir + QLatin1Char('/') + layoutId.toString(QUuid::WithoutBraces) + QLatin1String(".json");

        PhosphorRules::RuleStore ruleStore(rulesPath);
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setWatchDebounceForTest(20);
        registry.loadLayouts();
        registry.startWatching();

        QSignalSpy layoutsChangedSpy(&registry, &LayoutRegistry::layoutsChanged);

        // 1. External addition reloads live.
        QVERIFY(writeAtomicJson(filePath, makeLayoutJson(layoutId, QStringLiteral("First Name"))));
        QTRY_VERIFY_WITH_TIMEOUT(registry.layoutById(layoutId) != nullptr, 2000);
        QCOMPARE(registry.layoutById(layoutId)->name(), QStringLiteral("First Name"));
        QVERIFY(layoutsChangedSpy.count() >= 1);

        // 2. External edit reloads live.
        const int beforeEdit = layoutsChangedSpy.count();
        QVERIFY(writeAtomicJson(filePath, makeLayoutJson(layoutId, QStringLiteral("Edited Name"))));
        QTRY_VERIFY_WITH_TIMEOUT(registry.layoutById(layoutId) != nullptr
                                     && registry.layoutById(layoutId)->name() == QStringLiteral("Edited Name"),
                                 2000);
        QVERIFY(layoutsChangedSpy.count() > beforeEdit);

        // 3. Transient corrupt/blank write keeps the previously loaded layout intact!
        QVERIFY(writeAtomicBytes(filePath, QByteArrayLiteral("{truncated")));
        QTest::qWait(80);
        QVERIFY(registry.layoutById(layoutId) != nullptr);
        QCOMPARE(registry.layoutById(layoutId)->name(), QStringLiteral("Edited Name"));

        // 4. External valid rewrite recovers cleanly.
        QVERIFY(writeAtomicJson(filePath, makeLayoutJson(layoutId, QStringLiteral("Recovered"))));
        QTRY_VERIFY_WITH_TIMEOUT(registry.layoutById(layoutId) != nullptr
                                     && registry.layoutById(layoutId)->name() == QStringLiteral("Recovered"),
                                 2000);

        // 5. External layout-settings.json edit updates layout hidden flag live.
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        QSignalSpy settingsSpy(&registry, &LayoutRegistry::layoutSettingsChanged);
        QVERIFY(writeAtomicJson(
            settingsPath,
            QJsonObject{{layoutId.toString(), QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}}}}));
        QTRY_VERIFY_WITH_TIMEOUT(settingsSpy.count() >= 1, 2000);
        QVERIFY(registry.layoutById(layoutId) != nullptr);
        QVERIFY(registry.layoutById(layoutId)->hiddenFromSelector());

        // 6. Self-write echo suppression.
        const int beforeSelfSave = layoutsChangedSpy.count();
        QVERIFY(registry.setLayoutAutoAssign(layoutId, true));
        QCOMPARE(layoutsChangedSpy.count(), beforeSelfSave + 1);
        QTest::qWait(80);
        QCOMPARE(layoutsChangedSpy.count(), beforeSelfSave + 1);

        // 7. External deletion removes the layout live.
        QVERIFY(QFile::remove(filePath));
        QTRY_VERIFY_WITH_TIMEOUT(registry.layoutById(layoutId) == nullptr, 2000);
    }

    // The files come in the order of the IDs. A new layout with a lower ID is the first one there, and the last one in
    // memory. The read after the save must keep the objects, because others hold pointers to them.
    void layouts_newLayoutBeforeAnOlderOneKeepsTheObjects()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        QVERIFY(QDir().mkpath(layoutDir));
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setWatchDebounceForTest(20);
        registry.loadLayouts();
        registry.startWatching();

        QPointer<Layout> high = Layout::fromJson(
            makeLayoutJson(QUuid(QStringLiteral("{ffffffff-0000-4000-8000-000000000000}")), QStringLiteral("High")),
            &registry);
        QPointer<Layout> low = Layout::fromJson(
            makeLayoutJson(QUuid(QStringLiteral("{00000000-0000-4000-8000-000000000001}")), QStringLiteral("Low")),
            &registry);
        QVERIFY(high && low);
        registry.addLayout(high);
        registry.setActiveLayout(high);
        registry.addLayout(low);
        QCOMPARE(registry.layouts().last(), low.data());

        QSignalSpy activeSpy(&registry, &LayoutRegistry::activeLayoutChanged);
        QSignalSpy layoutsSpy(&registry, &LayoutRegistry::layoutsChanged);
        QTRY_COMPARE_WITH_TIMEOUT(registry.layouts().first()->name(), QStringLiteral("Low"), 2000);
        QCOMPARE(layoutsSpy.count(), 1);
        QCOMPARE(activeSpy.count(), 0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(high && low);
        QCOMPARE(registry.layouts().first(), low.data());
        QCOMPARE(registry.layouts().last(), high.data());
        QCOMPARE(registry.activeLayout(), high.data());
    }

    // Another program changes one layout file. Others hold pointers to the layouts that stay as they are.
    void layouts_changeOfOneFileKeepsTheOtherObjects()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const auto filePath = [&layoutDir](const QUuid& id) {
            return layoutDir + QLatin1Char('/') + id.toString(QUuid::WithoutBraces) + QLatin1String(".json");
        };
        const QUuid sameId = QUuid::createUuid();
        const QUuid changedId = QUuid::createUuid();
        QVERIFY(writeAtomicJson(filePath(sameId), makeLayoutJson(sameId, QStringLiteral("Same"))));
        QVERIFY(writeAtomicJson(filePath(changedId), makeLayoutJson(changedId, QStringLiteral("Before"))));
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        const QPointer<Layout> same = registry.layoutById(sameId);
        const QPointer<Layout> changed = registry.layoutById(changedId);
        QVERIFY(same && changed);
        registry.setActiveLayout(same);
        // The relative geometry of a fixed zone depends on the screen of the last recalculation.
        const QPointer<Layout> fixed = new Layout(QStringLiteral("Fixed"), &registry);
        auto* const half = new Zone(fixed);
        half->setGeometryMode(PhosphorZones::ZoneGeometryMode::Fixed);
        half->setFixedGeometry(QRectF(0, 0, 960, 1080));
        half->setZoneNumber(1);
        fixed->addZone(half);
        registry.addLayout(fixed);
        fixed->recalculateZoneGeometries(QRectF(0, 0, 1920, 1080));
        QSignalSpy layoutsSpy(&registry, &LayoutRegistry::layoutsChanged);
        QSignalSpy activeSpy(&registry, &LayoutRegistry::activeLayoutChanged);
        registry.reloadChangedFiles();
        const int orderChanges = layoutsSpy.count(); // The new layout can get another place.
        QVERIFY(orderChanges <= 1);
        registry.reloadChangedFiles();
        QCOMPARE(layoutsSpy.count(), orderChanges);

        QVERIFY(writeAtomicJson(filePath(changedId), makeLayoutJson(changedId, QStringLiteral("After"))));
        registry.reloadChangedFiles();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QCOMPARE(registry.layouts().size(), 3);
        QCOMPARE(layoutsSpy.count(), orderChanges + 1);
        QCOMPARE(activeSpy.count(), 0);
        QVERIFY(fixed);
        QCOMPARE(registry.layoutById(fixed->id()), fixed.data());
        QVERIFY(!changed);
        QCOMPARE(registry.layoutById(changedId)->name(), QStringLiteral("After"));
        QVERIFY(same);
        QCOMPARE(registry.layoutById(sameId), same.data());
        QCOMPARE(registry.activeLayout(), same.data());

        // The registry still saves an edit of the layout that it kept.
        same->setName(QStringLiteral("Edited"));
        QTRY_VERIFY(!same->isDirty());
        LayoutRegistry reader(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        reader.setLayoutDirectory(layoutDir);
        reader.loadLayouts();
        QCOMPARE(reader.layoutById(sameId)->name(), QStringLiteral("Edited"));
    }

    // Another program puts a copied file back that has the zone IDs of another layout. The memory has the corrected IDs
    // already, and the file needs them too.
    void layouts_takenZoneIdsAreCorrectedInTheFileAgain()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        // Only a layout below the data directory of the user is written back.
        const QByteArray prevDataHome = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", tempDir.path().toUtf8());
        const auto restoreEnv = qScopeGuard([&prevDataHome]() {
            if (prevDataHome.isNull()) {
                qunsetenv("XDG_DATA_HOME");
            } else {
                qputenv("XDG_DATA_HOME", prevDataHome);
            }
        });
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QUuid firstId(QStringLiteral("{00000000-0000-4000-8000-000000000001}"));
        const QUuid copyId(QStringLiteral("{ffffffff-0000-4000-8000-000000000000}"));
        const auto filePath = [&layoutDir](const QUuid& id) {
            return layoutDir + QLatin1Char('/') + id.toString(QUuid::WithoutBraces) + QLatin1String(".json");
        };
        const auto zoneIdInFile = [&filePath](const QUuid& id) {
            QFile file(filePath(id));
            const QByteArray bytes = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
            return QUuid::fromString(QJsonDocument::fromJson(bytes)
                                         .object()
                                         .value(PhosphorZones::ZoneJsonKeys::Zones)
                                         .toArray()
                                         .first()
                                         .toObject()
                                         .value(PhosphorZones::ZoneJsonKeys::Id)
                                         .toString());
        };
        const QJsonObject first = makeLayoutJson(firstId, QStringLiteral("First"));
        QJsonObject copy = first;
        copy.insert(PhosphorZones::ZoneJsonKeys::Id, copyId.toString());
        copy.insert(PhosphorZones::ZoneJsonKeys::Name, QStringLiteral("Copy"));
        QVERIFY(writeAtomicJson(filePath(firstId), first));
        QVERIFY(writeAtomicJson(filePath(copyId), copy));
        const QUuid taken = zoneIdInFile(firstId);
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        const QPointer<Layout> known = registry.layoutById(copyId);
        QVERIFY(known);
        const QUuid corrected = known->zones().constFirst()->id();
        QVERIFY(corrected != taken);
        QCOMPARE(zoneIdInFile(copyId), corrected);

        QVERIFY(writeAtomicJson(filePath(copyId), copy));
        QCOMPARE(zoneIdInFile(copyId), taken);
        registry.reloadChangedFiles();
        QCOMPARE(zoneIdInFile(copyId), corrected);
        QCOMPARE(registry.layoutById(copyId), known.data());

        // The same, together with a change of another layout.
        QVERIFY(writeAtomicJson(filePath(copyId), copy));
        const QUuid otherId = QUuid::createUuid();
        QVERIFY(writeAtomicJson(filePath(otherId), makeLayoutJson(otherId, QStringLiteral("Other"))));
        registry.reloadChangedFiles();
        QVERIFY(registry.layoutById(otherId));
        QCOMPARE(zoneIdInFile(copyId), corrected);
        QCOMPARE(registry.layoutById(copyId), known.data());
    }

    // A new layout has no file before it gets its first zone. A read of the files must not drop it.
    void layouts_layoutWithoutAFileStays()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const auto filePath = [&layoutDir](const QUuid& id) {
            return layoutDir + QLatin1Char('/') + id.toString(QUuid::WithoutBraces) + QLatin1String(".json");
        };
        QVERIFY(QDir().mkpath(layoutDir));
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.loadLayouts();
        QPointer<Layout> fresh = registry.addSavedLayout(std::make_unique<Layout>(QStringLiteral("New")));
        QVERIFY(fresh);
        const QUuid freshId = fresh->id();
        QVERIFY(!QFile::exists(filePath(freshId)));

        // No file changed.
        QSignalSpy layoutsSpy(&registry, &LayoutRegistry::layoutsChanged);
        QSignalSpy removedSpy(&registry, &LayoutRegistry::layoutRemoved);
        registry.reloadChangedFiles();
        QCOMPARE(layoutsSpy.count(), 0);

        const QUuid otherId = QUuid::createUuid();
        QVERIFY(writeAtomicJson(filePath(otherId), makeLayoutJson(otherId, QStringLiteral("Other"))));
        registry.reloadChangedFiles();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(registry.layoutById(otherId));
        QVERIFY(fresh);
        QCOMPARE(registry.layoutById(freshId), fresh.data());
        registry.loadLayouts();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(fresh);
        QCOMPARE(registry.layoutById(freshId), fresh.data());

        // Another program changes a setting of it.
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        const auto writeHidden = [&](bool hidden) {
            return writeAtomicJson(
                settingsPath,
                QJsonObject{
                    {freshId.toString(), QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, hidden}}}});
        };
        QVERIFY(writeHidden(true));
        registry.reloadChangedFiles();
        fresh = registry.layoutById(freshId);
        QVERIFY(fresh);
        QVERIFY(fresh->hiddenFromSelector());
        QVERIFY(writeHidden(false));
        registry.loadLayouts();
        fresh = registry.layoutById(freshId);
        QVERIFY(fresh);
        QVERIFY(!fresh->hiddenFromSelector());
        QCOMPARE(removedSpy.count(), 0);

        // With its first zone it gets a file, and it goes when the file goes.
        auto* const zone = new Zone(fresh);
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        zone->setZoneNumber(1);
        fresh->addZone(zone);
        QTRY_VERIFY(QFile::exists(filePath(freshId)));
        QVERIFY(QFile::remove(filePath(freshId)));
        registry.reloadChangedFiles();
        QCOMPARE(registry.layoutById(freshId), nullptr);
        QCOMPARE(removedSpy.count(), 1);
    }

    void scrollingTemplates_watcherAddEditDeleteAndTransientBadRead()
    {
        QTemporaryDir dataHome;
        QVERIFY(dataHome.isValid());
        const QByteArray prevDataHome = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_HOME", dataHome.path().toUtf8());
        const auto restoreEnv = qScopeGuard([&prevDataHome]() {
            if (prevDataHome.isNull()) {
                qunsetenv("XDG_DATA_HOME");
            } else {
                qputenv("XDG_DATA_HOME", prevDataHome);
            }
        });

        ScrollingTemplateStore store(QStringLiteral("phosphor-test/scrolling-templates"));
        store.setWatchDebounceForTest(20);
        const QString userDir = store.userTemplateDirectory();
        QVERIFY(QDir().mkpath(userDir));
        store.loadTemplates();
        store.startWatching();

        QSignalSpy changedSpy(&store, &ScrollingTemplateStore::templatesChanged);

        const QUuid templateId = QUuid::createUuid();
        const QString filePath =
            userDir + QLatin1Char('/') + templateId.toString(QUuid::WithoutBraces) + QLatin1String(".json");

        // 1. External add reloads live.
        QVERIFY(writeAtomicJson(filePath, makeTemplate(templateId, QStringLiteral("Column Pair")).toJson()));
        QTRY_VERIFY_WITH_TIMEOUT(store.contains(templateId), 2000);
        QCOMPARE(store.templateById(templateId).name, QStringLiteral("Column Pair"));
        QVERIFY(changedSpy.count() >= 1);

        // 2. External edit reloads live.
        QVERIFY(writeAtomicJson(filePath, makeTemplate(templateId, QStringLiteral("Wide Columns")).toJson()));
        QTRY_COMPARE_WITH_TIMEOUT(store.templateById(templateId).name, QStringLiteral("Wide Columns"), 2000);

        // 3. Transient corrupt read keeps previously loaded template intact.
        QVERIFY(writeAtomicBytes(filePath, QByteArrayLiteral("{broken")));
        QTest::qWait(80);
        QVERIFY(store.contains(templateId));
        QCOMPARE(store.templateById(templateId).name, QStringLiteral("Wide Columns"));

        // 4. External deletion removes template live.
        QVERIFY(QFile::remove(filePath));
        QTRY_VERIFY_WITH_TIMEOUT(!store.contains(templateId), 2000);
    }

    void layoutSettings_clearingLastKeyAndNestedZoneAppearancePreservesConcurrentSibling()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        const QString idA = QUuid::createUuid().toString();
        const QString idB = QUuid::createUuid().toString();
        const QString zone1 = QUuid::createUuid().toString();
        const QString zone2 = QUuid::createUuid().toString();

        // Seed idA with hidden + zoneAppearance.zone1, and idB with hidden only.
        LayoutSettingsStore seed;
        seed.setSettingsFor(idA,
                            QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true},
                                        {QStringLiteral("zoneAppearance"),
                                         QJsonObject{{zone1, QJsonObject{{QStringLiteral("opacity"), 0.5}}}}}});
        seed.setSettingsFor(idB, QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}});
        QVERIFY(seed.saveToFile(settingsPath));

        LayoutSettingsStore writerA;
        LayoutSettingsStore writerB;
        QVERIFY(writerA.loadFromFile(settingsPath));
        QVERIFY(writerB.loadFromFile(settingsPath));

        // 1. Writer B concurrently adds autoAssign on idB and zone2 under idA.zoneAppearance.
        QJsonObject bObjB = writerB.settingsFor(idB);
        bObjB.insert(PhosphorZones::ZoneJsonKeys::AutoAssign, true);
        writerB.setSettingsFor(idB, bObjB);

        QJsonObject bObjA = writerB.settingsFor(idA);
        QJsonObject bZoneApp = bObjA.value(QStringLiteral("zoneAppearance")).toObject();
        bZoneApp.insert(zone2, QJsonObject{{QStringLiteral("opacity"), 0.9}});
        bObjA.insert(QStringLiteral("zoneAppearance"), bZoneApp);
        writerB.setSettingsFor(idA, bObjA);
        QVERIFY(writerB.saveToFile(settingsPath));

        // 2. Writer A (on old base) clears the ONLY setting on idB (erasing idB
        // from m_byLayout) and clears zoneAppearance on idA.
        writerA.setSettingsFor(idB, QJsonObject{});
        QJsonObject aObjA = writerA.settingsFor(idA);
        aObjA.remove(QStringLiteral("zoneAppearance"));
        writerA.setSettingsFor(idA, aObjA);
        QVERIFY(writerA.saveToFile(settingsPath));

        // Verify disk kept writer B's concurrent sibling keys on BOTH idB and idA!
        LayoutSettingsStore verify;
        QVERIFY(verify.loadFromFile(settingsPath));
        const QJsonObject mergedB = verify.settingsFor(idB);
        QVERIFY(!mergedB.contains(PhosphorZones::ZoneJsonKeys::HiddenFromSelector));
        QCOMPARE(mergedB.value(PhosphorZones::ZoneJsonKeys::AutoAssign).toBool(), true);

        const QJsonObject mergedA = verify.settingsFor(idA);
        QCOMPARE(mergedA.value(PhosphorZones::ZoneJsonKeys::HiddenFromSelector).toBool(), true);
        const QJsonObject mergedZoneApp = mergedA.value(QStringLiteral("zoneAppearance")).toObject();
        QVERIFY(!mergedZoneApp.contains(zone1));
        QCOMPARE(mergedZoneApp.value(zone2).toObject().value(QStringLiteral("opacity")).toDouble(), 0.9);

        // 3. Explicit removeLayout() still purges the whole layout entry even
        // when another writer concurrently added a key for that layout.
        QVERIFY(writerA.loadFromFile(settingsPath));
        QVERIFY(writerB.loadFromFile(settingsPath));
        QJsonObject bExtra = writerB.settingsFor(idA);
        bExtra.insert(PhosphorZones::ZoneJsonKeys::AutoAssign, true);
        writerB.setSettingsFor(idA, bExtra);
        QVERIFY(writerB.saveToFile(settingsPath));

        writerA.removeLayout(idA);
        QVERIFY(writerA.saveToFile(settingsPath));

        LayoutSettingsStore verifyPurge;
        QVERIFY(verifyPurge.loadFromFile(settingsPath));
        QVERIFY(verifyPurge.settingsFor(idA).isEmpty());
        QCOMPARE(verifyPurge.settingsFor(idB).value(PhosphorZones::ZoneJsonKeys::AutoAssign).toBool(), true);
    }

    void layouts_transientBadReadOnUserOverrideKeepsUserLayoutOverSystem()
    {
        QTemporaryDir systemData;
        QTemporaryDir userData;
        QTemporaryDir configDir;
        QVERIFY(systemData.isValid());
        QVERIFY(userData.isValid());
        QVERIFY(configDir.isValid());

        const QByteArray prevDataDirs = qgetenv("XDG_DATA_DIRS");
        const QByteArray prevDataHome = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_DIRS", systemData.path().toUtf8());
        qputenv("XDG_DATA_HOME", userData.path().toUtf8());
        const auto restoreEnv = qScopeGuard([&prevDataDirs, &prevDataHome]() {
            if (prevDataDirs.isNull()) {
                qunsetenv("XDG_DATA_DIRS");
            } else {
                qputenv("XDG_DATA_DIRS", prevDataDirs);
            }
            if (prevDataHome.isNull()) {
                qunsetenv("XDG_DATA_HOME");
            } else {
                qputenv("XDG_DATA_HOME", prevDataHome);
            }
        });

        const QString subDir = QStringLiteral("phosphor-shadow-test/layouts");
        const QString sysDir = systemData.filePath(subDir);
        const QString usrDir = userData.filePath(subDir);
        QVERIFY(QDir().mkpath(sysDir));
        QVERIFY(QDir().mkpath(usrDir));

        const QUuid sharedId = QUuid::createUuid();
        const QString fileName = sharedId.toString(QUuid::WithoutBraces) + QLatin1String(".json");
        QVERIFY(writeAtomicJson(sysDir + QLatin1Char('/') + fileName,
                                makeLayoutJson(sharedId, QStringLiteral("System Default"))));
        const QString userFile = usrDir + QLatin1Char('/') + fileName;
        QVERIFY(writeAtomicJson(userFile, makeLayoutJson(sharedId, QStringLiteral("User Override"))));

        PhosphorRules::RuleStore ruleStore(configDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, subDir);
        registry.setLiveReload(false);
        registry.loadLayouts();

        Layout* initial = registry.layoutById(sharedId);
        QVERIFY(initial != nullptr);
        QCOMPARE(initial->name(), QStringLiteral("User Override"));
        QVERIFY(initial->hasSystemOrigin());
        QVERIFY(!initial->isSystemLayout());

        // Transient corruption on the user override file must keep the prior
        // user override instead of reverting to the system layout.
        QVERIFY(writeAtomicBytes(userFile, QByteArrayLiteral("{truncated")));
        registry.loadLayouts();

        Layout* afterBadRead = registry.layoutById(sharedId);
        QVERIFY(afterBadRead != nullptr);
        QCOMPARE(afterBadRead->name(), QStringLiteral("User Override"));
        QVERIFY(!afterBadRead->isSystemLayout());
    }

    /// The flags go to the settings file, so a bundled layout gets no copy for them.
    void flags_makeNoCopyOfABundledLayout()
    {
        QTemporaryDir systemData;
        QTemporaryDir userData;
        QVERIFY(systemData.isValid());
        QVERIFY(userData.isValid());
        const QByteArray prevDataDirs = qgetenv("XDG_DATA_DIRS");
        const QByteArray prevDataHome = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_DIRS", systemData.path().toUtf8());
        qputenv("XDG_DATA_HOME", userData.path().toUtf8());
        const auto restoreEnv = qScopeGuard([&prevDataDirs, &prevDataHome]() {
            if (prevDataDirs.isNull()) {
                qunsetenv("XDG_DATA_DIRS");
            } else {
                qputenv("XDG_DATA_DIRS", prevDataDirs);
            }
            if (prevDataHome.isNull()) {
                qunsetenv("XDG_DATA_HOME");
            } else {
                qputenv("XDG_DATA_HOME", prevDataHome);
            }
        });
        const QString subDir = QStringLiteral("phosphor-flags-test/layouts");
        const QUuid id = QUuid::createUuid();
        const QString fileName = id.toString(QUuid::WithoutBraces) + QLatin1String(".json");
        QVERIFY(QDir().mkpath(systemData.filePath(subDir)));
        QVERIFY(writeAtomicJson(systemData.filePath(subDir) + QLatin1Char('/') + fileName,
                                makeLayoutJson(id, QStringLiteral("Bundled"))));

        PhosphorRules::RuleStore ruleStore(userData.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, subDir);
        registry.setLiveReload(false);
        registry.loadLayouts();
        QVERIFY(registry.layoutById(id));
        QVERIFY(registry.layoutById(id)->isSystemLayout());
        QVERIFY(registry.setLayoutHidden(id, true));
        QVERIFY(registry.setLayoutAutoAssign(id, true));
        QVERIFY(registry.layoutById(id)->isSystemLayout());
        QVERIFY(QDir(userData.filePath(subDir)).entryList({QStringLiteral("*.json")}).isEmpty());

        LayoutRegistry again(&ruleStore, subDir);
        again.setLiveReload(false);
        again.loadLayouts();
        QVERIFY(again.layoutById(id));
        QVERIFY(again.layoutById(id)->hiddenFromSelector());
        QVERIFY(again.layoutById(id)->autoAssign());
    }

    void scrollingTemplates_transientBadReadOnUserOverrideKeepsUserTemplateOverSystem()
    {
        QTemporaryDir systemData;
        QTemporaryDir userData;
        QVERIFY(systemData.isValid());
        QVERIFY(userData.isValid());

        const QByteArray prevDataDirs = qgetenv("XDG_DATA_DIRS");
        const QByteArray prevDataHome = qgetenv("XDG_DATA_HOME");
        qputenv("XDG_DATA_DIRS", systemData.path().toUtf8());
        qputenv("XDG_DATA_HOME", userData.path().toUtf8());
        const auto restoreEnv = qScopeGuard([&prevDataDirs, &prevDataHome]() {
            if (prevDataDirs.isNull()) {
                qunsetenv("XDG_DATA_DIRS");
            } else {
                qputenv("XDG_DATA_DIRS", prevDataDirs);
            }
            if (prevDataHome.isNull()) {
                qunsetenv("XDG_DATA_HOME");
            } else {
                qputenv("XDG_DATA_HOME", prevDataHome);
            }
        });

        const QString subDir = QStringLiteral("phosphor-shadow-test/scrolling-templates");
        const QString sysDir = systemData.filePath(subDir);
        const QString usrDir = userData.filePath(subDir);
        QVERIFY(QDir().mkpath(sysDir));
        QVERIFY(QDir().mkpath(usrDir));

        const QUuid sharedId = QUuid::createUuid();
        const QString fileName = sharedId.toString(QUuid::WithoutBraces) + QLatin1String(".json");
        QVERIFY(writeAtomicJson(sysDir + QLatin1Char('/') + fileName,
                                makeTemplate(sharedId, QStringLiteral("System Template")).toJson()));
        const QString userFile = usrDir + QLatin1Char('/') + fileName;
        QVERIFY(writeAtomicJson(userFile, makeTemplate(sharedId, QStringLiteral("User Template")).toJson()));

        ScrollingTemplateStore store(subDir);
        store.setLiveReload(false);
        store.loadTemplates();

        const ScrollingTemplate initial = store.templateById(sharedId);
        QVERIFY(initial.isValid());
        QCOMPARE(initial.name, QStringLiteral("User Template"));
        QVERIFY(initial.hasSystemOrigin);
        QVERIFY(!initial.isSystem);

        // Transient corruption on the user template must keep the user override.
        QVERIFY(writeAtomicBytes(userFile, QByteArrayLiteral("{broken")));
        store.loadTemplates();

        const ScrollingTemplate afterBadRead = store.templateById(sharedId);
        QVERIFY(afterBadRead.isValid());
        QCOMPARE(afterBadRead.name, QStringLiteral("User Template"));
        QVERIFY(!afterBadRead.isSystem);
    }

    void quickLayouts_noOpGuardAndRollbackOnFailedWrite()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString quickPath = tempDir.filePath(QStringLiteral("quicklayouts.json"));

        const QUuid layoutA = QUuid::createUuid();
        const QUuid layoutB = QUuid::createUuid();
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutA.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutA, QStringLiteral("A"))));
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutB.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutB, QStringLiteral("B"))));

        PhosphorRules::RuleStore ruleStore(rulesPath);
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.loadLayouts();
        registry.loadAssignments();

        QSignalSpy spy(&registry, &LayoutRegistry::quickLayoutSlotsChanged);

        // Clearing an already-empty slot is a no-op.
        registry.setQuickLayoutSlot(AssignmentEntry::Snapping, 1, QString());
        QCOMPARE(spy.count(), 0);

        // Setting slot 1 emits once. Repeating the same value is a no-op.
        registry.setQuickLayoutSlot(AssignmentEntry::Snapping, 1, layoutA.toString());
        QCOMPARE(spy.count(), 1);
        registry.setQuickLayoutSlot(AssignmentEntry::Snapping, 1, layoutA.toString());
        QCOMPARE(spy.count(), 1);

        // setAllQuickLayoutSlots with the identical map is a no-op.
        registry.setAllQuickLayoutSlots(AssignmentEntry::Snapping, {{1, layoutA.toString()}});
        QCOMPARE(spy.count(), 1);

        // Corrupt quicklayouts.json so writes fail. All three mutators must
        // roll back in-memory state and emit zero signals.
        QVERIFY(writeAtomicBytes(quickPath, QByteArrayLiteral("{corrupt")));

        registry.setQuickLayoutSlot(AssignmentEntry::Snapping, 1, layoutB.toString());
        QCOMPARE(spy.count(), 1);
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Snapping).value(1), layoutA.toString());

        registry.setAllQuickLayoutSlots(AssignmentEntry::Snapping, {{2, layoutB.toString()}});
        QCOMPARE(spy.count(), 1);
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Snapping).value(1), layoutA.toString());
        QVERIFY(!registry.quickLayoutSlots(AssignmentEntry::Snapping).contains(2));

        QVERIFY(!registry.purgeLayoutIdFromAssignments(layoutA.toString()));
        QCOMPARE(spy.count(), 1);
        QCOMPARE(registry.quickLayoutSlots(AssignmentEntry::Snapping).value(1), layoutA.toString());
    }

    void aspectRatioRollbackAndActiveLayoutClearedOnEmptyReload()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        QVERIFY(QDir().mkpath(layoutDir));

        const QUuid layoutId = QUuid::createUuid();
        const QString filePath =
            layoutDir + QLatin1Char('/') + layoutId.toString(QUuid::WithoutBraces) + QLatin1String(".json");
        QVERIFY(writeAtomicJson(filePath, makeLayoutJson(layoutId, QStringLiteral("Solo"))));

        PhosphorRules::RuleStore ruleStore(rulesPath);
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.loadLayouts();

        Layout* solo = registry.layoutById(layoutId);
        QVERIFY(solo != nullptr);
        QCOMPARE(registry.activeLayout(), solo);
        const int origClass = static_cast<int>(solo->aspectRatioClass());
        const int targetClass = (origClass == 2) ? 1 : 2;

        // Make layoutDir read-only so saveLayout() fails.
        // setLayoutAspectRatioClass() must return false, roll back
        // aspectRatioClass, and clear dirty.
        QFile dirFile(layoutDir);
        const QFileDevice::Permissions origPerms = dirFile.permissions();
        const auto restorePerms = qScopeGuard([&layoutDir, origPerms]() {
            QFile::setPermissions(layoutDir, origPerms);
        });
        QVERIFY(QFile::setPermissions(layoutDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));

        if (::geteuid() != 0) {
            QVERIFY(!registry.setLayoutAspectRatioClass(layoutId, targetClass));
            QCOMPARE(static_cast<int>(solo->aspectRatioClass()), origClass);
            QVERIFY(!solo->isDirty());
        }

        // Restore permissions, delete the sole layout file, and reload:
        // activeLayoutChanged(nullptr) must fire.
        QVERIFY(QFile::setPermissions(layoutDir, origPerms));
        QVERIFY(QFile::remove(filePath));
        QSignalSpy activeSpy(&registry, &LayoutRegistry::activeLayoutChanged);
        registry.loadLayouts();
        QVERIFY(registry.activeLayout() == nullptr);
        QCOMPARE(activeSpy.count(), 1);
        QCOMPARE(activeSpy.first().first().value<Layout*>(), nullptr);
    }

    void layoutSettings_absorbedConcurrentEditsRefreshInMemoryLayouts()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString rulesPath = tempDir.filePath(QStringLiteral("rules.json"));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        QVERIFY(QDir().mkpath(layoutDir));

        const QUuid layoutA = QUuid::createUuid();
        const QUuid layoutB = QUuid::createUuid();
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutA.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutA, QStringLiteral("Alpha"))));
        QVERIFY(writeAtomicJson(layoutDir + QLatin1Char('/') + layoutB.toString(QUuid::WithoutBraces)
                                    + QLatin1String(".json"),
                                makeLayoutJson(layoutB, QStringLiteral("Beta"))));

        PhosphorRules::RuleStore ruleStore(rulesPath);
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.loadLayouts();

        QVERIFY(registry.layoutById(layoutA) != nullptr);
        QVERIFY(registry.layoutById(layoutB) != nullptr);
        QVERIFY(!registry.layoutById(layoutA)->hiddenFromSelector());
        QVERIFY(!registry.layoutById(layoutB)->hiddenFromSelector());
        QVERIFY(!registry.layoutById(layoutB)->autoAssign());

        // 1. Concurrent writer hides layoutB on disk before this process hides layoutA.
        {
            LayoutSettingsStore ext;
            ext.loadFromFile(settingsPath);
            ext.setSettingsFor(layoutB.toString(),
                               QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}});
            QVERIFY(ext.saveToFile(settingsPath));
        }

        QSignalSpy settingsSpy(&registry, &LayoutRegistry::layoutSettingsChanged);
        QSignalSpy layoutsSpy(&registry, &LayoutRegistry::layoutsChanged);
        QVERIFY(registry.setLayoutHidden(layoutA, true));
        QCOMPARE(settingsSpy.count(), 1);
        QCOMPARE(layoutsSpy.count(), 1);

        QVERIFY(registry.layoutById(layoutA) != nullptr);
        QVERIFY(registry.layoutById(layoutB) != nullptr);
        QVERIFY(registry.layoutById(layoutA)->hiddenFromSelector());
        QVERIFY(registry.layoutById(layoutB)->hiddenFromSelector());

        // 2. Concurrent writer enables autoAssign on layoutB before this process
        // saves an autotile override.
        {
            LayoutSettingsStore ext;
            ext.loadFromFile(settingsPath);
            QJsonObject bObj = ext.settingsFor(layoutB.toString());
            bObj.insert(PhosphorZones::ZoneJsonKeys::AutoAssign, true);
            ext.setSettingsFor(layoutB.toString(), bObj);
            QVERIFY(ext.saveToFile(settingsPath));
        }

        QVERIFY(registry.saveAutotileOverrides(QStringLiteral("bsp"),
                                               QJsonObject{{PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}}));
        QVERIFY(registry.layoutById(layoutB) != nullptr);
        QVERIFY(registry.layoutById(layoutB)->autoAssign());

        // 3. Concurrent writer sets autoAssign on layoutA before this process
        // saves layoutB via saveLayout(). The deferred reload refreshes layoutA.
        {
            LayoutSettingsStore ext;
            ext.loadFromFile(settingsPath);
            QJsonObject aObj = ext.settingsFor(layoutA.toString());
            aObj.insert(PhosphorZones::ZoneJsonKeys::AutoAssign, true);
            ext.setSettingsFor(layoutA.toString(), aObj);
            QVERIFY(ext.saveToFile(settingsPath));
        }

        Layout* beta = registry.layoutById(layoutB);
        QVERIFY(beta != nullptr);
        beta->setZonePadding(12);
        if (beta->isDirty()) {
            registry.saveLayout(beta);
        }
        QTRY_VERIFY_WITH_TIMEOUT(registry.layoutById(layoutA) != nullptr && registry.layoutById(layoutA)->autoAssign(),
                                 2000);
    }

    /// The host can keep an entry of an older version there until its migration takes it.
    void layoutSettings_saveKeepsTheKeysOfTheHost()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        QVERIFY(QDir().mkpath(layoutDir));
        const QUuid id = QUuid::createUuid();
        QVERIFY(
            writeAtomicJson(layoutDir + QLatin1Char('/') + id.toString(QUuid::WithoutBraces) + QLatin1String(".json"),
                            makeLayoutJson(id, QStringLiteral("Alpha"))));
        const QString hostKey = QStringLiteral("oldKey");
        const QJsonObject hostValue{{QStringLiteral("a"), 1}};
        QVERIFY(writeAtomicJson(
            settingsPath,
            QJsonObject{{QStringLiteral("_version"), 1},
                        {id.toString(),
                         QJsonObject{{hostKey, hostValue}, {PhosphorZones::ZoneJsonKeys::HiddenFromSelector, true}}}}));

        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.loadLayouts();
        Layout* const layout = registry.layoutById(id);
        QVERIFY(layout);
        QVERIFY(layout->hiddenFromSelector());

        // Each change is saved at once.
        layout->setZonePadding(12);
        layout->setHiddenFromSelector(false);
        QVERIFY(!layout->isDirty());
        LayoutSettingsStore saved;
        QVERIFY(saved.loadFromFile(settingsPath));
        const QJsonObject settings = saved.settingsFor(id.toString());
        QCOMPARE(settings.value(hostKey).toObject(), hostValue);
        QCOMPARE(settings.value(PhosphorZones::ZoneJsonKeys::ZonePadding).toInt(), 12);
        // A setting of the layout that is gone goes away.
        QVERIFY(!settings.contains(PhosphorZones::ZoneJsonKeys::HiddenFromSelector));
    }

    /// The store keeps the value from before, and a save leaves the wrong one in the file until the program changes the
    /// same setting.
    void layoutSettings_aWrongValueKeepsTheOneFromBefore_data()
    {
        QTest::addColumn<QByteArray>("wrong");
        QTest::addColumn<QStringList>("path");
        const QString id = QStringLiteral("autotile:deck");
        QTest::newRow("layout") << QByteArray(R"("autotile:deck": 5)") << QStringList{id};
        QTest::newRow("flag") << QByteArray(R"("autotile:deck": {"hiddenFromSelector": "yes"})")
                              << QStringList{id, QStringLiteral("hiddenFromSelector")};
        QTest::newRow("part of a pixel") << QByteArray(
            R"("autotile:deck": {"hiddenFromSelector": true, "zonePadding": 1.5})")
                                         << QStringList{id, QStringLiteral("zonePadding")};
        QTest::newRow("entry of a list") << QByteArray(
            R"("autotile:deck": {"hiddenFromSelector": true, "allowedScreens": [5]})")
                                         << QStringList{id, QStringLiteral("allowedScreens")};
        QTest::newRow("color") << QByteArray(
            R"("autotile:deck": {"hiddenFromSelector": true, "zoneAppearance": {"z": {"borderColor": "redd"}}})")
                               << QStringList{id, QStringLiteral("zoneAppearance"), QStringLiteral("z"),
                                              QStringLiteral("borderColor")};
    }
    void layoutSettings_aWrongValueKeepsTheOneFromBefore()
    {
        QFETCH(const QByteArray, wrong);
        QFETCH(const QStringList, path);
        const QString id = path.constFirst();
        const QString other = QStringLiteral("autotile:bsp");
        const QString hidden = QStringLiteral("hiddenFromSelector");
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("layout-settings.json"));
        QVERIFY(writeAtomicBytes(file, R"({"_version": 1, "autotile:deck": {"hiddenFromSelector": true}})"));
        LayoutSettingsStore store;
        QVERIFY(store.loadFromFile(file));
        QVERIFY(store.wrongSettings().isEmpty());

        QVERIFY(writeAtomicBytes(file, R"({"_version": 1, )" + wrong + "}"));
        QVERIFY(store.loadFromFile(file));
        QCOMPARE(store.wrongSettings().size(), 1);
        QCOMPARE(store.wrongSettings().constFirst().path, path);
        QVERIFY(store.settingsFor(id).value(hidden).toBool());

        const auto wrongOnDisk = [&file] {
            QFile json(file);
            return json.open(QIODevice::ReadOnly)
                ? WrongSetting::inLayoutSettings(QJsonDocument::fromJson(json.readAll()).object())
                : QList<WrongSetting>();
        };
        store.setSettingsFor(other, {{hidden, true}});
        QVERIFY(store.saveToFile(file));
        QCOMPARE(wrongOnDisk().size(), 1);
        QCOMPARE(wrongOnDisk().constFirst().path, path);
        QVERIFY(store.settingsFor(id).value(hidden).toBool());

        // An empty entry clears the settings, and with them a wrong value in place of all of them.
        LayoutSettingsStore cleared = store;
        cleared.setSettingsFor(id, {});
        QVERIFY(cleared.saveToFile(file));
        QVERIFY(path.size() > 1 || wrongOnDisk().isEmpty());

        QVERIFY(writeAtomicBytes(file, R"({"_version": 1, )" + wrong + "}"));
        QVERIFY(store.loadFromFile(file));
        QFile raw(file);
        QVERIFY(raw.open(QIODevice::ReadOnly));
        const QJsonValue entry = QJsonDocument::fromJson(raw.readAll()).object().value(id);
        LayoutSettingsStore restored = store;
        const QJsonObject inUse = restored.settingsFor(id);
        restored.removeLayout(id);
        QVERIFY(restored.saveToFile(file));
        QVERIFY(wrongOnDisk().isEmpty());
        restored.restoreLayout(id, inUse);
        QVERIFY(restored.hasWrongSettings(id));
        // Neither the restore nor a second removal gets the lock. The entry waits for the next save.
        {
            const auto lock = PhosphorFsLoader::FileLock::acquire(file);
            QVERIFY(lock.isLocked());
            const PhosphorFsLoader::FileLock::ScopedTimeout noWait(std::chrono::milliseconds::zero());
            QVERIFY(!restored.saveToFile(file));
            restored.removeLayout(id);
            QVERIFY(!restored.saveToFile(file));
            restored.setSettingsFor(id, inUse);
            // The watcher sees the first removal.
            QVERIFY(restored.loadFromFile(file));
            QCOMPARE(restored.settingsFor(id), inUse);
            QVERIFY(restored.hasEntriesToRestore());
        }
        QVERIFY(restored.saveToFile(file));
        QCOMPARE(restored.settingsFor(id), inUse);
        QFile back(file);
        QVERIFY(back.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(back.readAll()).object().value(id), entry);

        store.removeLayout(id);
        QVERIFY(store.saveToFile(file));
        QVERIFY(wrongOnDisk().isEmpty());
        QVERIFY(store.settingsFor(id).isEmpty());
    }

    /// The entry of a zone goes with the zone.
    void layoutSettings_aRemovedZoneTakesItsWrongValuesAlong_data()
    {
        QTest::addColumn<QByteArray>("first");
        QTest::addColumn<QByteArray>("wrong");
        QTest::newRow("no value from before") << QByteArray() << QByteArray(R"({"borderColor": "redd"})");
        QTest::newRow("a value from before")
            << QByteArray("{\"borderColor\": \"#ff112233\"}") << QByteArray(R"({"borderColor": "redd"})");
        QTest::newRow("no object") << QByteArray() << QByteArray("5");
    }
    void layoutSettings_aRemovedZoneTakesItsWrongValuesAlong()
    {
        QFETCH(const QByteArray, first);
        QFETCH(const QByteArray, wrong);
        QTemporaryDir tempDir;
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        const QUuid id = QUuid::createUuid();
        QJsonObject json = makeLayoutJson(id, QStringLiteral("Mine"));
        QJsonArray zones = json.value(PhosphorZones::ZoneJsonKeys::Zones).toArray();
        zones.append(makeLayoutJson(id, QString()).value(PhosphorZones::ZoneJsonKeys::Zones).toArray().first());
        json.insert(PhosphorZones::ZoneJsonKeys::Zones, zones);
        const QUuid zone(zones.last().toObject().value(PhosphorZones::ZoneJsonKeys::Id).toString());
        QVERIFY(writeAtomicJson(QStringLiteral("%1/%2.json").arg(layoutDir, id.toString(QUuid::WithoutBraces)), json));
        const auto write = [&](const QByteArray& entry) {
            const QByteArray layoutKey = '"' + id.toString().toUtf8() + '"';
            const QByteArray zoneKey = '"' + zone.toString().toUtf8() + '"';
            return writeAtomicBytes(settingsPath,
                                    '{' + layoutKey + ": {\"zoneAppearance\": {" + zoneKey + ": " + entry + "}}}");
        };
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        if (!first.isEmpty()) {
            QVERIFY(write(first));
            registry.loadLayouts();
        }
        QVERIFY(write(wrong));
        registry.loadLayouts();
        Layout* const layout = registry.layoutById(id);
        QVERIFY(layout);
        Zone* const removed = layout->zoneById(zone);
        QVERIFY(removed);

        layout->setName(QStringLiteral("Other"));
        layout->removeZone(removed);
        QVERIFY(!layout->isDirty());
        QFile file(settingsPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray saved = file.readAll();
        QVERIFY2(!saved.contains(zone.toString().toUtf8()), saved.constData());
    }

    /// The program leaves the side gaps alone while it cannot read the flag for them.
    void layoutSettings_aWrongFlagKeepsTheSideGaps()
    {
        QTemporaryDir tempDir;
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        const QUuid id = QUuid::createUuid();
        QVERIFY(writeAtomicJson(QStringLiteral("%1/%2.json").arg(layoutDir, id.toString(QUuid::WithoutBraces)),
                                makeLayoutJson(id, QStringLiteral("Mine"))));
        const QJsonObject entry{{QStringLiteral("usePerSideOuterGap"), QStringLiteral("yes")},
                                {QStringLiteral("outerGapTop"), 10},
                                {QStringLiteral("outerGapLeft"), 8}};
        QVERIFY(writeAtomicJson(settingsPath, {{id.toString(), entry}}));
        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.loadLayouts();
        Layout* const layout = registry.layoutById(id);
        QVERIFY(layout);
        layout->setName(QStringLiteral("Other"));
        QVERIFY(!layout->isDirty());
        QFile file(settingsPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object().value(id.toString()).toObject();
        for (auto it = entry.constBegin(); it != entry.constEnd(); ++it) {
            QCOMPARE(saved.value(it.key()), QJsonValue(it.value()));
        }
    }

    /// With the flag from before, the layout does have side gaps, and the user can clear one.
    void layoutSettings_aSideGapCanGoWithAWrongFlag()
    {
        const QString id = QStringLiteral("{00000000-0000-4000-8000-000000000001}");
        const QString flag = QStringLiteral("usePerSideOuterGap");
        const QString top = QStringLiteral("outerGapTop");
        const QJsonObject stored{{flag, true}, {top, 10}};
        const QList<WrongSetting> wrong{{.path = {id, flag}, .expected = WrongSetting::Expected::Bool}};
        QCOMPARE(WrongSetting::withoutUnchanged({{flag, true}}, wrong, id, stored, stored),
                 (QJsonObject{{flag, true}}));
        QCOMPARE(WrongSetting::withoutUnchanged({}, wrong, id, {}, {{top, 10}}), (QJsonObject{{top, 10}}));
    }

    /// A layout writes its defaults with each save. They do not go over a wrong value that had none from before.
    void layoutSettings_aSaveOfTheLayoutLeavesTheWrongValue_data()
    {
        QTest::addColumn<QByteArray>("wrong");
        QTest::addColumn<bool>("isGoneAfterItsOwnChange");
        QTest::newRow("flag") << QByteArray(R"({"showZoneNumbers": "yes"})") << true;
        QTest::newRow("all settings") << QByteArray("5") << true;
        QTest::newRow("color") << QByteArray(R"({"zoneAppearance": {"%1": {"borderColor": "redd"}}})") << false;
        QTest::newRow("zone") << QByteArray(R"({"zoneAppearance": {"%1": 5}})") << false;
        QTest::newRow("a number that the schema refuses")
            << QByteArray(R"({"zoneAppearance": {"%1": {"activeOpacity": 1e30}}})") << false;
        QTest::newRow("the same with an unknown name")
            << QByteArray(R"({"zoneAppearance": {"%1": {"glow": [1e30]}}})") << false;
    }
    void layoutSettings_aSaveOfTheLayoutLeavesTheWrongValue()
    {
        QFETCH(QByteArray, wrong);
        QFETCH(const bool, isGoneAfterItsOwnChange);
        QTemporaryDir tempDir;
        // A layout outside of this directory is one of the system, and nobody can remove it.
        const QByteArray dataHomeBefore = qgetenv("XDG_DATA_HOME");
        const auto restoreDataHome = qScopeGuard([&dataHomeBefore] {
            dataHomeBefore.isNull() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", dataHomeBefore);
        });
        qputenv("XDG_DATA_HOME", QFile::encodeName(tempDir.path()));
        const QString layoutDir = tempDir.filePath(QStringLiteral("layouts"));
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        const QUuid id = QUuid::createUuid();
        const QJsonObject json = makeLayoutJson(id, QStringLiteral("Mine"));
        const QString zone = json.value(PhosphorZones::ZoneJsonKeys::Zones)
                                 .toArray()
                                 .first()
                                 .toObject()
                                 .value(PhosphorZones::ZoneJsonKeys::Id)
                                 .toString();
        QVERIFY(writeAtomicJson(QStringLiteral("%1/%2.json").arg(layoutDir, id.toString(QUuid::WithoutBraces)), json));
        wrong.replace("%1", zone.toUtf8());
        QVERIFY(
            writeAtomicBytes(settingsPath, R"({"_version": 1, ")" + id.toString().toUtf8() + R"(": )" + wrong + "}"));
        const auto entry = [&settingsPath, &id] {
            QFile file(settingsPath);
            return file.open(QIODevice::ReadOnly)
                ? QJsonDocument::fromJson(file.readAll()).object().value(id.toString())
                : QJsonValue(QJsonValue::Undefined);
        };
        const auto mistakes = [&entry, &id] {
            return WrongSetting::inLayoutSettings({{id.toString(), entry()}}).size();
        };

        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        registry.setLayoutDirectory(layoutDir);
        registry.setLiveReload(false);
        registry.loadLayouts();
        Layout* const layout = registry.layoutById(id);
        QVERIFY(layout);

        // Each change is saved at once.
        layout->setName(QStringLiteral("Other"));
        QVERIFY(!layout->isDirty());
        QCOMPARE(mistakes(), 1);
        layout->setShowZoneNumbers(!layout->showZoneNumbers());
        QVERIFY(!layout->isDirty());
        QCOMPARE(mistakes(), isGoneAfterItsOwnChange ? 0 : 1);
        QCOMPARE(entry().toObject().value(PhosphorZones::ZoneJsonKeys::ShowZoneNumbers),
                 QJsonValue(layout->showZoneNumbers()));

        // The entry goes with the layout, also when the program could use nothing of it.
        QVERIFY(
            writeAtomicBytes(settingsPath, R"({"_version": 1, ")" + id.toString().toUtf8() + R"(": )" + wrong + "}"));
        LayoutRegistry again(&ruleStore, QStringLiteral("phosphor-test/layouts"));
        again.setLayoutDirectory(layoutDir);
        again.setLiveReload(false);
        again.loadLayouts();
        QVERIFY(again.removeLayoutById(id));
        QVERIFY(entry().isUndefined());
    }
};

QTEST_GUILESS_MAIN(TestPersistenceAutoReload)
#include "test_persistence_autoreload.moc"
