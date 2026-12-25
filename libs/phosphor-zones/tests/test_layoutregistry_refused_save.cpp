// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// An assignment takes effect: also when its save is refused, and also when the
// user switched its rule off before.

#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/Zone.h>

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRectF>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

using PhosphorZones::AssignmentEntry;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;

namespace {

const QString kScreen = QStringLiteral("screen-a");

} // namespace

class TestLayoutRegistryRefusedSave : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<PhosphorRules::RuleStore> m_store;
    std::unique_ptr<LayoutRegistry> m_registry;
    Layout* m_first = nullptr;
    Layout* m_second = nullptr;

    Layout* addLayout(const QString& name)
    {
        auto* layout = new Layout(name);
        auto* zone = new PhosphorZones::Zone();
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        m_registry->addLayout(layout);
        return layout;
    }

    /// Break the file, so that each save is refused from now on.
    void breakTheFile()
    {
        QFile file(m_store->filePath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("{ broken user edit") > 0);
    }

    static QUuid assignmentId(int desktop)
    {
        return PhosphorEngineRules::ContextRuleBridge::assignmentRuleIdFor(kScreen, desktop, QString());
    }

    bool switchOff(const QUuid& id)
    {
        std::optional<PhosphorRules::Rule> rule = m_store->ruleSet().ruleById(id);
        if (!rule) {
            return false;
        }
        rule->enabled = false;
        return m_store->updateRule(*rule);
    }

private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        // A layout outside of it is one of the system.
        qputenv("XDG_DATA_HOME", QFile::encodeName(m_dir->path()));
        m_store = std::make_unique<PhosphorRules::RuleStore>(m_dir->filePath(QStringLiteral("rules.json")));
        m_registry = std::make_unique<LayoutRegistry>(m_store.get(), QStringLiteral("phosphor-zones-test/layouts"));
        const QString layouts = m_dir->filePath(QStringLiteral("layouts"));
        QVERIFY(QDir().mkpath(layouts));
        m_registry->setLayoutDirectory(layouts);
        m_registry->setCurrentVirtualDesktop(1);
        m_first = addLayout(QStringLiteral("First"));
        m_second = addLayout(QStringLiteral("Second"));
    }

    void cleanup()
    {
        m_registry.reset();
        m_store.reset();
        m_dir.reset();
        qunsetenv("XDG_DATA_HOME");
    }

    /// An edit whose save was refused is still saved later, also after a flag
    /// that goes to the other file.
    void refusedEdit_survivesAFlag()
    {
        const QUuid id = m_first->id();
        const QString lock = m_first->sourcePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        m_first->setName(QStringLiteral("Edited"));
        QVERIFY(m_first->isDirty());
        QVERIFY(m_registry->setLayoutHidden(id, true));
        QVERIFY(m_registry->setLayoutAutoAssign(id, true));
        QSignalSpy changed(m_registry.get(), &LayoutRegistry::layoutsChanged);
        QVERIFY(!m_registry->setLayoutAspectRatioClass(id, 2));
        QCOMPARE(changed.count(), 1);
        QVERIFY(m_first->isDirty());
        QVERIFY(QDir().rmdir(lock));
        m_registry->saveLayouts();
        QVERIFY(!m_first->isDirty());

        PhosphorRules::RuleStore store(m_store->filePath());
        LayoutRegistry onDisk(&store, QStringLiteral("phosphor-zones-test/layouts"));
        onDisk.setLayoutDirectory(m_dir->filePath(QStringLiteral("layouts")));
        onDisk.loadLayouts();
        const Layout* const saved = onDisk.layoutById(id);
        QVERIFY(saved);
        QCOMPARE(saved->name(), QStringLiteral("Edited"));
        QVERIFY(saved->hiddenFromSelector());
    }

    /// The flag tries the edit again first, because the changes of another
    /// program in the settings file make the registry load the layouts anew.
    void refusedEdit_isSavedWithTheNextFlag()
    {
        const QUuid id = m_first->id();
        const QUuid other = m_second->id();
        const QString lock = m_first->sourcePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        m_first->setName(QStringLiteral("Edited"));
        QVERIFY(QDir().rmdir(lock));
        QVERIFY(m_first->isDirty());
        // The edit of the layout that the flag does not change is kept too.
        const QString otherLock = m_second->sourcePath() + QStringLiteral(".lock");
        QFile::remove(otherLock);
        QVERIFY(QDir().mkpath(otherLock));
        m_second->setName(QStringLiteral("Edited too"));
        QVERIFY(QDir().rmdir(otherLock));
        QVERIFY(m_second->isDirty());
        {
            PhosphorRules::RuleStore store(m_store->filePath());
            LayoutRegistry program(&store, QStringLiteral("phosphor-zones-test/layouts"));
            program.setLayoutDirectory(m_dir->filePath(QStringLiteral("layouts")));
            program.loadLayouts();
            QVERIFY(program.setLayoutAutoAssign(other, true));
        }
        QVERIFY(m_registry->setLayoutHidden(id, true));
        QTRY_VERIFY(m_registry->layoutById(other)->autoAssign());
        QCOMPARE(m_registry->layoutById(id)->name(), QStringLiteral("Edited"));
        QCOMPARE(m_registry->layoutById(other)->name(), QStringLiteral("Edited too"));
        QVERIFY(m_registry->layoutById(id)->hiddenFromSelector());
    }

    /// addSavedLayout() and changeLayout() write first, and a refused write leaves
    /// the memory and the files.
    void savedLayouts()
    {
        const QString settings = m_dir->filePath(QStringLiteral("layout-settings.json"));
        const QString lock = settings + QStringLiteral(".lock");
        const auto padded = [] {
            auto layout = std::make_unique<Layout>(QStringLiteral("New"));
            auto* zone = new PhosphorZones::Zone();
            zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
            layout->addZone(zone);
            layout->setZonePadding(4);
            return layout;
        };
        const auto rename = [](Layout& layout) {
            layout.setName(QStringLiteral("Changed"));
            layout.setZonePadding(7);
        };
        const QUuid id = m_first->id();
        QSignalSpy added(m_registry.get(), &LayoutRegistry::layoutAdded);
        QSignalSpy modified(m_first, &Layout::layoutModified);
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QVERIFY(!m_registry->addSavedLayout(padded()));
        QVERIFY(!m_registry->changeLayout(id, rename));
        QVERIFY(QDir().rmdir(lock));
        QCOMPARE(m_registry->layoutCount(), 2);
        QCOMPARE(m_first->name(), QStringLiteral("First"));
        QVERIFY(!m_first->isDirty());
        QCOMPARE(added.count(), 0);
        QCOMPARE(modified.count(), 0);

        // saveLayout() writes no file for these, and it has no error for them.
        QVERIFY(!m_registry->changeLayout(id, [](Layout& layout) {
            layout.setName(QString());
        }));
        QVERIFY(!m_registry->changeLayout(id, [](Layout& layout) {
            layout.clearZones();
        }));
        QVERIFY(!m_registry->changeLayout(QUuid::createUuid(), rename));
        QCOMPARE(m_first->name(), QStringLiteral("First"));
        QCOMPARE(m_first->zoneCount(), 1);

        const Layout* const layout = m_registry->addSavedLayout(padded());
        QVERIFY(layout);
        QVERIFY(m_registry->changeLayout(id, rename));
        QCOMPARE(added.count(), 1);
        QCOMPARE(modified.count(), 1);
        LayoutRegistry program(m_store.get(), QStringLiteral("phosphor-zones-test/layouts"));
        program.setLayoutDirectory(m_dir->filePath(QStringLiteral("layouts")));
        program.loadLayouts();
        QVERIFY(program.layoutById(layout->id()));
        QCOMPARE(program.layoutById(id)->name(), QStringLiteral("Changed"));
        QCOMPARE(program.layoutById(id)->zonePadding(), 7);
    }

    /// The undo of a failed save needs the old content, so a file that cannot be read
    /// refuses the save.
    void unreadableFile_isKept()
    {
        const QString path = m_first->sourcePath();
        QVERIFY(QFile::setPermissions(path, QFile::WriteOwner));
        const auto clean = qScopeGuard([&path] {
            QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
        });
        if (QFileInfo(path).isReadable()) {
            QSKIP("The user of this test can read each file.");
        }
        QVERIFY(!m_registry->changeLayout(m_first->id(), [](Layout& layout) {
            layout.setZonePadding(9);
        }));
        QVERIFY(QFile::exists(path));
        QVERIFY(m_first->zonePadding() != 9);
    }

    void flagsOfOneLayout_areOneSave()
    {
        const QUuid id = m_first->id();
        QVERIFY(m_registry->setLayoutFlags(id, {.hidden = true, .autoAssign = true, .aspectRatioClass = 2}));
        QVERIFY(m_first->hiddenFromSelector() && m_first->autoAssign());
        QCOMPARE(static_cast<int>(m_first->aspectRatioClass()), 2);
        const QString lock = m_first->sourcePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QVERIFY(!m_registry->setLayoutFlags(id, {.hidden = false, .autoAssign = false, .aspectRatioClass = 1}));
        QVERIFY(m_first->hiddenFromSelector() && m_first->autoAssign());
        QCOMPARE(static_cast<int>(m_first->aspectRatioClass()), 2);
        // The two flags alone do not need the file of the layout.
        QVERIFY(m_registry->setLayoutFlags(id, {.hidden = false, .autoAssign = {}, .aspectRatioClass = 2}));
        QVERIFY(QDir().rmdir(lock));
        QVERIFY(!m_first->hiddenFromSelector() && m_first->autoAssign());
        QVERIFY(!m_registry->setLayoutFlags(QUuid::createUuid(), {}));
    }

    /// The files that went before the one that cannot be deleted come back.
    void removalOfTwoFiles_isAllOrNothing()
    {
        const QUuid id = m_first->id();
        const QString path = m_first->sourcePath();
        const QString copy = m_dir->filePath(QStringLiteral("layouts/zz-copy.json"));
        QVERIFY(QFile::copy(path, copy));
        const auto contentOf = [](const QString& name) {
            QFile file(name);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray content = contentOf(path);
        QVERIFY(!content.isEmpty());
        const QString lock = copy + QStringLiteral(".lock");
        QVERIFY(QDir().mkpath(lock));
        QVERIFY(!m_registry->removeLayoutById(id));
        QVERIFY(QDir().rmdir(lock));
        QCOMPARE(m_registry->layoutById(id), m_first);
        QCOMPARE(contentOf(path), content);
        QCOMPARE(contentOf(copy), content);
        QVERIFY(m_registry->removeLayoutById(id));
        QVERIFY(!QFile::exists(path) && !QFile::exists(copy));
    }

    /// A user changed the ID in the file of the first layout. The layout with the
    /// name of that file gets another file.
    void fileOfAnotherLayout_isKept()
    {
        const QUuid id = QUuid::createUuid();
        const QString layouts = m_dir->filePath(QStringLiteral("layouts"));
        const QString path = layouts + QLatin1Char('/') + id.toString(QUuid::WithoutBraces) + QStringLiteral(".json");
        QVERIFY(QFile::rename(m_first->sourcePath(), path));
        const QUuid first = m_first->id();
        m_registry->loadLayouts();
        QVERIFY(m_registry->layoutById(first));
        QCOMPARE(m_registry->layoutById(first)->sourcePath(), path);
        QJsonObject json = m_registry->layoutById(first)->toJson();
        json.insert(QStringLiteral("id"), id.toString());
        json.insert(QStringLiteral("name"), QStringLiteral("Imported"));
        const auto imported = m_registry->importLayoutJson(json);
        QVERIFY(imported);
        QVERIFY(m_registry->layoutById(id));
        QVERIFY(m_registry->layoutById(id)->sourcePath() != path);
        QVERIFY(m_registry->removeLayoutById(first));
        QVERIFY(!QFile::exists(path));
        QVERIFY(QFile::exists(m_registry->layoutById(id)->sourcePath()));
    }

    /// The load takes the first file with the ID, so a save must reach that one.
    void copyOfAFileWithANewId_isSaved()
    {
        const QUuid first = m_first->id();
        const QString path = m_first->sourcePath();
        const QString copy = m_dir->filePath(QStringLiteral("layouts/!copy.json"));
        QVERIFY(QFile::copy(path, copy));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray content = file.readAll();
        file.close();
        content.replace(first.toString().toUtf8(), QUuid::createUuid().toString().toUtf8());
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(content), content.size());
        file.close();
        const QString name = QStringLiteral("Changed");
        QVERIFY(m_registry->changeLayout(first, [&name](Layout& layout) {
            layout.setName(name);
        }));
        m_registry->loadLayouts();
        QVERIFY(m_registry->layoutById(first));
        QCOMPARE(m_registry->layoutById(first)->name(), name);
    }

    void saveReachesTheFileOfTheLoad_data()
    {
        QTest::addColumn<bool>("isRenamed");
        QTest::newRow("a copy") << false;
        QTest::newRow("a new name") << true;
    }

    /// The user copied or renamed the file, and the registry did not load it yet.
    void saveReachesTheFileOfTheLoad()
    {
        QFETCH(bool, isRenamed);
        const QUuid first = m_first->id();
        const QString path = m_first->sourcePath();
        const QString other = m_dir->filePath(QStringLiteral("layouts/!other.json"));
        QVERIFY(isRenamed ? QFile::rename(path, other) : QFile::copy(path, other));
        const QString name = QStringLiteral("Changed");
        QVERIFY(m_registry->changeLayout(first, [&name](Layout& layout) {
            layout.setName(name);
        }));
        QCOMPARE(QFile::exists(path), !isRenamed);
        m_registry->loadLayouts();
        QVERIFY(m_registry->layoutById(first));
        QCOMPARE(m_registry->layoutById(first)->name(), name);
        // Both files go, also the broken one.
        if (!isRenamed) {
            QFile broken(path);
            QVERIFY(broken.open(QIODevice::WriteOnly) && broken.write("{ broken") > 0);
            broken.close();
            m_registry->layoutById(first)->setSourcePath(path);
        }
        QVERIFY(m_registry->removeLayoutById(first));
        QVERIFY(!QFile::exists(path) && !QFile::exists(other));
    }

    /// The user gave the file of the second layout the ID of the first one. It stays
    /// the file of the second one until the next load.
    void removalKeepsTheFileOfAnother()
    {
        const QString path = m_second->sourcePath();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray content = file.readAll();
        file.close();
        content.replace(m_second->id().toString().toUtf8(), m_first->id().toString().toUtf8());
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(content), content.size());
        file.close();
        QVERIFY(m_registry->removeLayoutById(m_first->id()));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), content);
    }

    void fileWithANewId_isKept_data()
    {
        QTest::addColumn<bool>("isSave");
        QTest::newRow("remove") << false;
        QTest::newRow("save") << true;
    }

    /// A user changed the ID in the file, and the registry did not load it again yet.
    void fileWithANewId_isKept()
    {
        QFETCH(bool, isSave);
        const QUuid first = m_first->id();
        const QString path = m_first->sourcePath();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        json.insert(QStringLiteral("id"), QUuid::createUuid().toString());
        const QByteArray content = QJsonDocument(json).toJson();
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(content), content.size());
        file.close();
        if (isSave) {
            QVERIFY(m_registry->changeLayout(first, [](Layout& layout) {
                layout.setName(QStringLiteral("Changed"));
            }));
            QVERIFY(m_registry->layoutById(first)->sourcePath() != path);
        } else {
            QVERIFY(m_registry->removeLayoutById(first));
        }
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), content);
    }

    /// The layout of the program cannot come back from a broken file, so the
    /// removal takes the ID out of the assignments, or it does not happen.
    void removalWithABrokenSystemFile()
    {
        const QString systemFile = m_dir->filePath(QStringLiteral("system.json"));
        QFile broken(systemFile);
        QVERIFY(broken.open(QIODevice::WriteOnly));
        QVERIFY(broken.write("{ broken") > 0);
        broken.close();
        const QUuid id = m_first->id();
        m_first->setSystemSourcePath(systemFile);
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        const QString lock = m_store->filePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QVERIFY(!m_registry->removeLayoutById(id));
        QVERIFY(QDir().rmdir(lock));
        QCOMPARE(m_registry->layoutById(id), m_first);
        QVERIFY(QFile::exists(m_first->sourcePath()));
        QVERIFY(m_registry->removeLayoutById(id));
        // The rule of the desktop stays. It says that there is no layout, so that the
        // desktop does not get the default one.
        const AssignmentEntry left = m_registry->desktopAssignments().value({kScreen, 1});
        QCOMPARE(left.snappingLayout, QString(PhosphorZones::NoSnappingLayout));
    }

    void clearedAssignment_isAnnounced()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        breakTheFile();
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        m_registry->assignLayout(kScreen, 1, QString(), nullptr);
        QVERIFY(m_store->loadFailed());
        QVERIFY(m_registry->desktopAssignments().isEmpty());
        QCOMPARE(assigned.count(), 1);
    }

    /// The rule keeps its other actions, and the clear is announced too.
    void clearedAssignmentOfAMixedRule_isAnnounced()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        PhosphorRules::Rule rule = m_store->ruleSet().rules().constFirst();
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(QString(PhosphorEngineRules::ActionParam::Value), true);
        rule.actions.append(lock);
        QVERIFY(m_store->updateRule(rule));
        breakTheFile();
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        m_registry->assignLayout(kScreen, 1, QString(), nullptr);
        QVERIFY(m_store->loadFailed());
        QCOMPARE(m_store->ruleSet().rules().constFirst().actions.size(), 1);
        QCOMPARE(assigned.count(), 1);
    }

    /// A scope that undoes a refused save leaves the rules, the session entries and the signals alone.
    void refusedSwitch_isUndone()
    {
        using Scope = LayoutRegistry::LayoutSwitchScope;
        QVERIFY(m_registry->assignLayout(kScreen, 1, QString(), m_first));
        bool isSessionOnly = true;
        m_registry->setSessionOnlyLayoutSwitchProvider([&isSessionOnly] {
            return isSessionOnly;
        });
        {
            const Scope scope(m_registry.get());
            QVERIFY(m_registry->assignLayout(kScreen, 1, QString(), m_second));
        }
        isSessionOnly = false;
        const auto rules = m_store->ruleSet().rules();
        const QString lock = m_store->filePath() + QStringLiteral(".lock");
        QFile::remove(lock);
        QVERIFY(QDir().mkpath(lock));
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        AssignmentEntry tiling;
        tiling.mode = AssignmentEntry::Autotile;
        {
            const Scope scope(m_registry.get(), Scope::RefusedSave::Undo);
            const Scope inner(m_registry.get());
            QVERIFY(!scope.wasSaveRefused());
            QVERIFY(!m_registry->assignLayout(kScreen, 1, QString(), m_second));
            QVERIFY(!m_registry->assignLayoutById(kScreen, 1, QString(), m_second->id().toString()));
            QVERIFY(!m_registry->assignLayoutById(kScreen, 1, QString(), QStringLiteral("autotile:bsp")));
            QVERIFY(!m_registry->assignScrollingTemplate(kScreen, 1, QString(),
                                                         QString(PhosphorZones::NoScrollingTemplate)));
            QVERIFY(!m_registry->setAssignmentEntryDirect(kScreen, 1, QString(), tiling));
            QVERIFY(!m_registry->assignLayout(kScreen, 1, QString(), nullptr));
            QVERIFY(scope.wasSaveRefused());
        }
        QCOMPARE(assigned.count(), 0);
        QVERIFY(m_store->ruleSet().rules() == rules);
        QVERIFY(m_registry->hasSessionAssignment(kScreen, 1, QString()));
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);

        // The file has this layout already, so nothing has to be saved. Only the session entry goes.
        {
            const Scope scope(m_registry.get(), Scope::RefusedSave::Undo);
            QVERIFY(m_registry->assignLayout(kScreen, 1, QString(), m_first));
            QVERIFY(!scope.wasSaveRefused());
        }
        QVERIFY(!m_registry->hasSessionAssignment(kScreen, 1, QString()));
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_first);

        QVERIFY(QDir().rmdir(lock));
        {
            const Scope scope(m_registry.get(), Scope::RefusedSave::Undo);
            QVERIFY(m_registry->setAssignmentEntryDirect(kScreen, 1, QString(), tiling));
            QVERIFY(!scope.wasSaveRefused());
        }
        QVERIFY(!m_registry->hasSessionAssignment(kScreen, 1, QString()));
        QCOMPARE(m_registry->modeForScreen(kScreen, 1, QString()), AssignmentEntry::Autotile);
        {
            const Scope scope(m_registry.get(), Scope::RefusedSave::Undo);
            QVERIFY(m_registry->assignLayout(kScreen, 1, QString(), nullptr));
            // Nothing is left to clear, and that is no refusal.
            QVERIFY(m_registry->assignLayout(kScreen, 1, QString(), nullptr));
            QVERIFY(!scope.wasSaveRefused());
        }
        QVERIFY(m_registry->desktopAssignments().isEmpty());
    }

    /// The same assignment or the same clear again reaches the file, when the
    /// first save was refused for a file that can be read.
    void sameChangeAgain_isWritten()
    {
        const auto layoutInFile = [this] {
            PhosphorRules::RuleStore store(m_store->filePath());
            const LayoutRegistry registry(&store, QStringLiteral("phosphor-zones-test/layouts"));
            return registry.desktopAssignments().value({kScreen, 1}).snappingLayout;
        };
        const QString second = m_second->id().toString();
        // A directory in the place of the lock file refuses each save.
        const QString lock = m_store->filePath() + QStringLiteral(".lock");
        const auto refuse = [this, &lock](Layout* layout) {
            QFile::remove(lock);
            QVERIFY(QDir().mkpath(lock));
            m_registry->assignLayout(kScreen, 1, QString(), layout);
            QVERIFY(QDir().rmdir(lock));
        };
        refuse(m_second);
        QCOMPARE(layoutInFile(), QString());
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        QCOMPARE(layoutInFile(), second);

        refuse(nullptr);
        QCOMPARE(layoutInFile(), second);
        m_registry->assignLayout(kScreen, 1, QString(), nullptr);
        QCOMPARE(layoutInFile(), QString());
    }

    void savedEntries_data()
    {
        QTest::addColumn<bool>("broken");
        QTest::newRow("the file is broken") << true;
        QTest::newRow("the file is locked") << false;
    }

    /// A save of assignment entries that is refused changes nothing, also the
    /// second time. The same save works when the cause is gone.
    void savedEntries()
    {
        QFETCH(bool, broken);
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        m_registry->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(kScreen, 1, QString(), m_second);
        }
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        const auto readAll = [this] {
            QFile file(m_store->filePath());
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray good = readAll();
        const QString lock = m_store->filePath() + QStringLiteral(".lock");
        if (broken) {
            breakTheFile();
        } else {
            QFile::remove(lock);
            QVERIFY(QDir().mkpath(lock));
        }
        const QByteArray before = readAll();
        AssignmentEntry entry;
        entry.mode = AssignmentEntry::Snapping;
        entry.snappingLayout = m_second->id().toString();
        const QList<LayoutRegistry::AssignmentUpdate> updates{{kScreen, 1, QString(), entry}};
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        for (int i = 0; i < 2; ++i) {
            QVERIFY(!m_registry->saveAssignmentEntries(updates));
            QCOMPARE(readAll(), before);
            QCOMPARE(assigned.count(), 0);
            QCOMPARE(m_registry->sessionAssignmentCount(), 1);
            QCOMPARE(m_registry->exactContextEntry(kScreen, 1, QString()).snappingLayout, m_first->id().toString());
        }

        if (broken) {
            QFile file(m_store->filePath());
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(good), good.size());
        } else {
            QVERIFY(QDir().rmdir(lock));
        }
        QVERIFY(m_registry->saveAssignmentEntries(updates));
        QCOMPARE(assigned.count(), 1);
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        PhosphorRules::RuleStore store(m_store->filePath());
        const LayoutRegistry registry(&store, QStringLiteral("phosphor-zones-test/layouts"));
        QCOMPARE(registry.exactContextEntry(kScreen, 1, QString()).snappingLayout, entry.snappingLayout);
    }

    /// A session switch of the whole screen ends with an entry of one desktop,
    /// so every desktop of the screen is announced.
    void savedEntryThatEndsAScreenWideSwitch_isAnnouncedForTheScreen_data()
    {
        QTest::addColumn<bool>("saved");
        QTest::newRow("a new entry") << false;
        QTest::newRow("an entry that is saved already") << true;
    }

    void savedEntryThatEndsAScreenWideSwitch_isAnnouncedForTheScreen()
    {
        QFETCH(bool, saved);
        if (saved) {
            m_registry->assignLayout(kScreen, 1, QString(), m_first);
        }
        m_registry->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(kScreen, 0, QString(), m_second);
        }
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        AssignmentEntry entry;
        entry.mode = AssignmentEntry::Snapping;
        entry.snappingLayout = m_first->id().toString();
        QSet<int> desktops;
        connect(m_registry.get(), &LayoutRegistry::layoutAssigned, this, [&](const QString&, int desktop) {
            desktops.insert(desktop);
        });
        QVERIFY(m_registry->saveAssignmentEntries({{kScreen, 1, QString(), entry}}));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(desktops, QSet<int>({0, 1}));
    }

    /// The same for a rule that another process wrote. The desktop of the rule
    /// is announced too, with its layout.
    void outsideRuleThatEndsAScreenWideSwitch_isAnnounced()
    {
        m_registry->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(kScreen, 0, QString(), m_second);
        }
        {
            PhosphorRules::RuleStore otherStore(m_store->filePath());
            LayoutRegistry other(&otherStore, QStringLiteral("phosphor-zones-test/layouts"));
            AssignmentEntry entry;
            entry.mode = AssignmentEntry::Snapping;
            entry.snappingLayout = m_first->id().toString();
            QVERIFY(other.saveAssignmentEntries({{kScreen, 1, QString(), entry}}));
        }
        QHash<int, Layout*> announced;
        connect(m_registry.get(), &LayoutRegistry::layoutAssigned, this,
                [&](const QString&, int desktop, Layout* layout) {
                    announced.insert(desktop, layout);
                });
        m_store->load();
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(announced.size(), 2);
        QVERIFY(announced.contains(0));
        QCOMPARE(announced.value(1), m_first);
    }

    /// The saved entry comes back in place of a session switch. No rule
    /// changes, but the screen shows another layout.
    void savedEntryThatEndsASessionSwitch_isAnnounced()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        m_registry->setSessionOnlyLayoutSwitchProvider([] {
            return true;
        });
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(kScreen, 1, QString(), m_second);
        }
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        QVERIFY(m_registry->saveAssignmentEntries(
            {{kScreen, 1, QString(), m_registry->exactContextEntry(kScreen, 1, QString())}}));
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_first);
        QCOMPARE(assigned.count(), 1);
    }

    void newAssignmentOfTheScreen_keepsTheOnesOfItsDesktops()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        breakTheFile();
        m_registry->assignLayout(kScreen, 0, QString(), m_first);
        QVERIFY(m_store->loadFailed());
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
        QCOMPARE(m_registry->layoutForScreen(kScreen, 2, QString()), m_first);
    }

    /// One save can set and clear. A rule with more than the assignment keeps the
    /// rest, and each change tells its layout.
    void savedEntriesWithAClear()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        m_registry->assignLayout(kScreen, 2, QString(), m_first);
        PhosphorRules::Rule mixed;
        for (const PhosphorRules::Rule& rule : m_store->ruleSet().rules()) {
            if (rule.id == PhosphorEngineRules::ContextRuleBridge::assignmentRuleIdFor(kScreen, 2, QString())) {
                mixed = rule;
            }
        }
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(QString(PhosphorEngineRules::ActionParam::Value), true);
        mixed.actions.append(lock);
        QVERIFY(m_store->updateRule(mixed));

        LayoutRegistry::AssignmentUpdate clearFirst;
        clearFirst.screenId = kScreen;
        clearFirst.virtualDesktop = 1;
        clearFirst.isCleared = true;
        LayoutRegistry::AssignmentUpdate clearMixed = clearFirst;
        clearMixed.virtualDesktop = 2;
        LayoutRegistry::AssignmentUpdate clearNothing = clearFirst;
        clearNothing.virtualDesktop = 4;
        LayoutRegistry::AssignmentUpdate set;
        set.screenId = kScreen;
        set.virtualDesktop = 3;
        set.entry.snappingLayout = m_second->id().toString();
        QHash<int, Layout*> announced;
        connect(m_registry.get(), &LayoutRegistry::layoutAssigned, this,
                [&](const QString&, int desktop, Layout* layout) {
                    announced.insert(desktop, layout);
                });
        QVERIFY(m_registry->saveAssignmentEntries({clearFirst, clearMixed, set, clearNothing}));
        const auto left = m_registry->desktopAssignments();
        QCOMPARE(left.size(), 1);
        QCOMPARE(left.value({kScreen, 3}).snappingLayout, m_second->id().toString());
        QCOMPARE(m_store->ruleSet().rules().size(), 2);
        QCOMPARE(m_store->ruleSet().ruleById(mixed.id)->actions, QList<PhosphorRules::RuleAction>{lock});
        QCOMPARE(announced.size(), 3);
        QCOMPARE(announced.value(3), m_second);
        PhosphorRules::RuleStore store(m_store->filePath());
        QCOMPARE(store.ruleSet().rules().size(), 2);
    }

    /// The batch for the session changes no rule, and its clear brings the saved
    /// assignment back.
    void sessionEntries()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        const QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
        LayoutRegistry::AssignmentUpdate update;
        update.screenId = kScreen;
        update.virtualDesktop = 1;
        update.entry.snappingLayout = m_second->id().toString();
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        m_registry->setSessionAssignmentEntries({update});
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
        QCOMPARE(assigned.count(), 1);
        QCOMPARE(assigned.at(0).at(2).value<Layout*>(), m_second);
        m_registry->setSessionAssignmentEntries({update});
        QCOMPARE(assigned.count(), 1);
        update.isCleared = true;
        m_registry->setSessionAssignmentEntries({update});
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_first);
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(assigned.count(), 2);
        QCOMPARE(m_store->ruleSet().rules(), rules);
    }

    /// Each write of an assignment switches its rule on again.
    void switchedOffRule_isSwitchedOnByAnAssignment()
    {
        const QString first = m_first->id().toString();
        const auto now = [this](int desktop) {
            return m_registry->layoutForScreen(kScreen, desktop, QString());
        };
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        QVERIFY(switchOff(assignmentId(1)));
        QCOMPARE(m_registry->assignmentSource(kScreen, 1, QString()), LayoutRegistry::AssignmentSource::Default);
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        QCOMPARE(now(1), m_first);
        QVERIFY(m_store->ruleSet().ruleById(assignmentId(1))->enabled);

        QVERIFY(switchOff(assignmentId(1)));
        LayoutRegistry::AssignmentUpdate update;
        update.screenId = kScreen;
        update.virtualDesktop = 1;
        update.entry.snappingLayout = m_second->id().toString();
        QVERIFY(m_registry->saveAssignmentEntries({update}));
        QCOMPARE(now(1), m_second);

        // A caller that gives back the whole list switches on only what it changed.
        m_registry->assignLayout(kScreen, 2, QString(), m_first);
        QVERIFY(switchOff(assignmentId(1)));
        QVERIFY(switchOff(assignmentId(2)));
        m_registry->setAllDesktopAssignments({{{kScreen, 1}, m_second->id().toString()}, {{kScreen, 2}, first}});
        QVERIFY(!m_store->ruleSet().ruleById(assignmentId(1))->enabled);
        QVERIFY(!m_store->ruleSet().ruleById(assignmentId(2))->enabled);
        m_registry->setAllDesktopAssignments({{{kScreen, 1}, first}, {{kScreen, 2}, first}});
        QCOMPARE(now(1), m_first);
        QVERIFY(m_store->ruleSet().ruleById(assignmentId(1))->enabled);
        QVERIFY(!m_store->ruleSet().ruleById(assignmentId(2))->enabled);
        PhosphorRules::RuleStore store(m_store->filePath());
        QVERIFY(store.ruleSet().ruleById(assignmentId(1))->enabled);
    }

    /// The other actions of the rule stay off, because no caller asked for them.
    void switchedOffRule_keepsItsOtherActionsOff()
    {
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(PhosphorEngineRules::ActionParam::Value, true);
        const QString second = m_second->id().toString();
        const QUuid id = assignmentId(1);
        const QList<std::function<void()>> writers{
            [this] {
                m_registry->assignLayout(kScreen, 1, QString(), m_second);
            },
            [this, &second] {
                LayoutRegistry::AssignmentUpdate update;
                update.screenId = kScreen;
                update.virtualDesktop = 1;
                update.entry.snappingLayout = second;
                QVERIFY(m_registry->saveAssignmentEntries({update}));
            },
            [this, &second] {
                m_registry->setAllDesktopAssignments({{{kScreen, 1}, second}});
            },
        };
        for (const auto& write : writers) {
            QVERIFY(m_store->setAllRules({}));
            m_registry->assignLayout(kScreen, 1, QString(), m_first);
            PhosphorRules::Rule mixed = *m_store->ruleSet().ruleById(id);
            mixed.name = QStringLiteral("Mine");
            mixed.actions.append(lock);
            mixed.enabled = false;
            QVERIFY(m_store->updateRule(mixed));

            write();
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
            QCOMPARE(m_store->ruleSet().rules().size(), 2);
            const PhosphorRules::Rule assigned = *m_store->ruleSet().ruleById(id);
            QVERIFY(assigned.enabled);
            QVERIFY(assigned.name.isEmpty());
            QCOMPARE(assigned.actions.size(), 2);
            const auto isLeft = [this, &mixed, &lock] {
                const QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
                return std::any_of(rules.begin(), rules.end(), [&](const PhosphorRules::Rule& rule) {
                    return !rule.enabled && rule.name == mixed.name
                        && rule.actions == QList<PhosphorRules::RuleAction>{lock};
                });
            };
            QVERIFY(isLeft());

            // The next assignment finds the new rule.
            m_registry->assignLayout(kScreen, 1, QString(), m_first);
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_first);
            QCOMPARE(m_store->ruleSet().rules().size(), 2);
            QVERIFY(isLeft());
        }
    }

    /// A rule with an ID of its own keeps it, and the assignment gets the ID that
    /// the desktops renumber by.
    void switchedOffRule_keepsItsId()
    {
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(PhosphorEngineRules::ActionParam::Value, true);
        PhosphorRules::Rule own = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Mine"), kScreen, 1, QString(), QStringLiteral("snapping"), m_first->id().toString(),
            QString(), 5, QString());
        own.id = QUuid::createUuid();
        own.enabled = false;
        own.actions.append(lock);
        QVERIFY(m_store->setAllRules({own}));
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
        QVERIFY(m_store->ruleSet().ruleById(assignmentId(1)).has_value());
        QCOMPARE(m_store->ruleSet().ruleById(own.id)->actions, QList<PhosphorRules::RuleAction>{lock});
    }

    /// The user moved a rule to another desktop, and it kept its ID. A list for both desktops
    /// takes effect on both, in each order.
    void movedRule_doesNotHideAnAssignment()
    {
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(PhosphorEngineRules::ActionParam::Value, true);
        for (const auto& [from, to] : {std::pair{1, 2}, std::pair{2, 1}}) {
            PhosphorRules::Rule moved = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QStringLiteral("Mine"), kScreen, to, QString(), QStringLiteral("snapping"), m_first->id().toString(),
                QString(), 5, QString());
            moved.id = assignmentId(from);
            moved.actions.append(lock);
            QVERIFY(m_store->setAllRules({moved}));
            const QString second = m_second->id().toString();
            m_registry->setAllDesktopAssignments({{{kScreen, 1}, second}, {{kScreen, 2}, second}});
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
            QCOMPARE(m_registry->layoutForScreen(kScreen, 2, QString()), m_second);
            QCOMPARE(m_store->ruleSet().rules().size(), 2);
        }
    }

    /// A context that is not in the list loses its assignment, and its rule keeps the rest.
    void listWithoutTheContext_clearsIt()
    {
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(PhosphorEngineRules::ActionParam::Value, true);
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        PhosphorRules::Rule mixed = *m_store->ruleSet().ruleById(assignmentId(1));
        mixed.actions.append(lock);
        QVERIFY(m_store->updateRule(mixed));
        m_registry->setAllDesktopAssignments({});
        QVERIFY(!m_registry->hasExplicitAssignment(kScreen, 1, QString()));
        QCOMPARE(m_store->ruleSet().ruleById(mixed.id)->actions, QList<PhosphorRules::RuleAction>{lock});
    }

    /// Of two rules for one context, the assignment changes the one in effect.
    void secondRuleOfTheContext_takesTheAssignment()
    {
        PhosphorRules::Rule own = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Mine"), kScreen, 1, QString(), QStringLiteral("snapping"), m_first->id().toString(),
            QString(), 500, QString());
        own.id = QUuid::createUuid();
        for (const bool isBatch : {false, true}) {
            QVERIFY(m_store->setAllRules({}));
            m_registry->assignLayout(kScreen, 1, QString(), m_first);
            QVERIFY(switchOff(assignmentId(1)));
            QVERIFY(m_store->addRule(own));
            if (isBatch) {
                LayoutRegistry::AssignmentUpdate update;
                update.screenId = kScreen;
                update.virtualDesktop = 1;
                update.entry.snappingLayout = m_second->id().toString();
                QVERIFY(m_registry->saveAssignmentEntries({update}));
            } else {
                m_registry->assignLayout(kScreen, 1, QString(), m_second);
            }
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
            QVERIFY(!m_store->ruleSet().ruleById(assignmentId(1))->enabled);
            QCOMPARE(m_store->ruleSet().ruleById(own.id)->name, own.name);
        }
    }

    /// The lists show the assignment that is in effect, so giving one back changes no rule.
    void secondRuleOfTheContext_survivesARoundTrip()
    {
        const auto ruleOf = [](PhosphorZones::Layout* layout, int priority, bool isEnabled) {
            PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QString(), kScreen, 1, QString(), QStringLiteral("snapping"), layout->id().toString(), QString(),
                priority, QString());
            rule.id = QUuid::createUuid();
            rule.enabled = isEnabled;
            return rule;
        };
        const auto withoutMode = [](PhosphorRules::Rule rule) {
            rule.actions.removeIf([](const PhosphorRules::RuleAction& action) {
                return action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode);
            });
            return rule;
        };
        const auto roundTrip = [this] {
            QHash<QPair<QString, int>, QString> ids;
            const auto entries = m_registry->desktopAssignments();
            for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
                ids.insert(it.key(), it.value().activeLayoutId());
            }
            m_registry->setAllDesktopAssignments(ids);
        };
        const QList<QList<PhosphorRules::Rule>> lists{
            {ruleOf(m_first, 500, true), ruleOf(m_second, 100, true)},
            {ruleOf(m_first, 100, true), ruleOf(m_second, 500, false)},
            {ruleOf(m_second, 100, true), withoutMode(ruleOf(m_first, 500, true))},
            {ruleOf(m_second, 100, false), withoutMode(ruleOf(m_first, 500, true))},
        };
        for (const QList<PhosphorRules::Rule>& list : lists) {
            QVERIFY(m_store->setAllRules(list));
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_first);
            QCOMPARE(m_registry->desktopAssignments().value({kScreen, 1}).snappingLayout, m_first->id().toString());
            roundTrip();
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_first);
            QCOMPARE(m_store->ruleSet().rules(), list);
        }
        QVERIFY(m_store->setAllRules({ruleOf(m_first, 500, false), ruleOf(m_second, 100, false)}));
        roundTrip();
        QVERIFY(!m_registry->hasEnabledAssignment(kScreen, 1, QString()));
    }

    /// The list keeps a rule whose layout is not loaded, and one with an ID in another
    /// form stays off.
    void unknownLayout_survivesARoundTrip()
    {
        PhosphorRules::Rule missing = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QString(), kScreen, 1, QString(), QStringLiteral("snapping"), QUuid::createUuid().toString(), QString(), 5,
            QString());
        PhosphorRules::Rule bare = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QString(), kScreen, 2, QString(), QStringLiteral("snapping"),
            m_first->id().toString(QUuid::WithoutBraces).toUpper(), QString(), 6, QString());
        bare.enabled = false;
        const QList<PhosphorRules::Rule> list{missing, bare};
        QVERIFY(m_store->setAllRules(list));
        QHash<QPair<QString, int>, QString> ids;
        const auto entries = m_registry->desktopAssignments();
        QCOMPARE(entries.size(), 2);
        for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
            ids.insert(it.key(), it.value().activeLayoutId());
        }
        m_registry->setAllDesktopAssignments(ids);
        QCOMPARE(m_store->ruleSet().rules(), list);
    }

    /// No list has a rule without a mode. A caller that names its layout does not
    /// give a mode to a layout that is not loaded.
    void unknownLayout_givesNoModeToALayoutOnlyRule()
    {
        const QString gone = QUuid::createUuid().toString();
        PhosphorRules::Rule layoutOnly = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QString(), kScreen, 1, QString(), QStringLiteral("snapping"), gone, QString(), 5, QString());
        layoutOnly.actions.removeIf([](const PhosphorRules::RuleAction& action) {
            return action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode);
        });
        const QList<PhosphorRules::Rule> list{layoutOnly};
        QVERIFY(m_store->setAllRules(list));
        QCOMPARE(m_registry->exactContextEntry(kScreen, 1, QString()).snappingLayout, gone);
        for (const QString& id : {gone, QString()}) {
            m_registry->setAllDesktopAssignments({{{kScreen, 1}, id}});
            QCOMPARE(m_store->ruleSet().rules(), list);
        }
    }

    /// The evaluator takes the last of two actions of a type, and so do the readers.
    void secondActionOfAType_isTheOneInEffect()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        PhosphorRules::Rule rule = *m_store->ruleSet().ruleById(assignmentId(1));
        PhosphorRules::RuleAction second;
        second.type = QString(PhosphorEngineRules::ActionType::SetSnappingLayout);
        second.params.insert(PhosphorEngineRules::ActionParam::LayoutId, m_second->id().toString());
        rule.actions.append(second);
        QVERIFY(m_store->updateRule(rule));
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
        QCOMPARE(m_registry->exactContextEntry(kScreen, 1, QString()).snappingLayout, m_second->id().toString());
        m_registry->assignLayout(kScreen, 1, QString(), m_first);
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_first);
    }

    void clear_takesEachRuleOfTheContext()
    {
        PhosphorRules::Rule own = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Mine"), kScreen, 1, QString(), QStringLiteral("snapping"), m_second->id().toString(),
            QString(), 1, QString());
        own.id = QUuid::createUuid();
        for (const bool isBatch : {false, true}) {
            QVERIFY(m_store->setAllRules({own}));
            m_registry->assignLayout(kScreen, 2, QString(), m_first);
            PhosphorRules::Rule top = own;
            top.id = QUuid::createUuid();
            top.priority = 900;
            QVERIFY(m_store->addRule(top));
            if (isBatch) {
                LayoutRegistry::AssignmentUpdate update;
                update.screenId = kScreen;
                update.virtualDesktop = 1;
                update.isCleared = true;
                QVERIFY(m_registry->saveAssignmentEntries({update}));
            } else {
                m_registry->clearAssignment(kScreen, 1, QString());
            }
            QVERIFY(!m_registry->hasExplicitAssignment(kScreen, 1, QString()));
            QCOMPARE(m_store->ruleSet().rules().size(), 1);
        }
    }

    /// A rule with only a layout can be below the rule of the screen.
    void layoutOnlyRule_takesEffectWithAnAssignment()
    {
        const QString second = m_second->id().toString();
        const QList<std::function<void()>> writers{
            [this] {
                m_registry->assignLayout(kScreen, 1, QString(), m_second);
            },
            [this, &second] {
                LayoutRegistry::AssignmentUpdate update;
                update.screenId = kScreen;
                update.virtualDesktop = 1;
                update.entry.snappingLayout = second;
                QVERIFY(m_registry->saveAssignmentEntries({update}));
            },
            [this, &second] {
                m_registry->setAllDesktopAssignments({{{kScreen, 1}, second}});
            },
        };
        for (const auto& write : writers) {
            QVERIFY(m_store->setAllRules({}));
            m_registry->assignLayout(kScreen, 0, QString(), m_first);
            PhosphorRules::Rule own = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QStringLiteral("Mine"), kScreen, 1, QString(), QStringLiteral("snapping"), m_first->id().toString(),
                QString(), 0, QString());
            own.id = QUuid::createUuid();
            own.actions.removeIf([](const PhosphorRules::RuleAction& action) {
                return action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode);
            });
            QVERIFY(m_store->addRule(own));
            write();
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
            QCOMPARE(m_registry->layoutForScreen(kScreen, 2, QString()), m_first);
            QCOMPARE(m_store->ruleSet().ruleById(own.id)->name, own.name);
        }
    }

    /// Such a rule can also be above the others, and then it stays there.
    void layoutOnlyRule_keepsAHigherPriority()
    {
        const auto layoutOnly = [this](int desktop, int priority) {
            PhosphorRules::Rule rule = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
                QString(), kScreen, desktop, QString(), QStringLiteral("snapping"), m_first->id().toString(), QString(),
                priority, QString());
            rule.actions.removeIf([](const PhosphorRules::RuleAction& action) {
                return action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode);
            });
            return rule;
        };
        QVERIFY(m_store->setAllRules({layoutOnly(0, 500), layoutOnly(1, 900)}));
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
    }

    /// An entry without a layout takes the layout of the other rules of the context away.
    void entryWithoutALayout_isNotFilledByAnotherRule()
    {
        const QString kTiling = QStringLiteral("tiling");
        PhosphorRules::Rule modeOnly = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QString(), kScreen, 1, QString(), kTiling, QString(), QString(), 500, QString());
        PhosphorRules::Rule algorithm = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QString(), kScreen, 1, QString(), kTiling, QString(), QStringLiteral("bsp"), 100, QString());
        algorithm.id = QUuid::createUuid();
        QVERIFY(m_store->setAllRules({modeOnly, algorithm}));
        QCOMPARE(m_registry->exactContextEntry(kScreen, 1, QString()).tilingAlgorithm, QStringLiteral("bsp"));
        LayoutRegistry::AssignmentUpdate update;
        update.screenId = kScreen;
        update.virtualDesktop = 1;
        update.entry.mode = PhosphorZones::AssignmentEntry::Autotile;
        QVERIFY(m_registry->saveAssignmentEntries({update}));
        QCOMPARE(m_registry->exactContextEntry(kScreen, 1, QString()), update.entry);
    }

    /// The list of the desktops announces the desktop that changed, also when the screen
    /// shows another one.
    void desktopList_announcesTheChangedDesktop()
    {
        m_registry->assignLayout(kScreen, 2, QString(), m_first);
        QSignalSpy spy(m_registry.get(), &LayoutRegistry::layoutAssigned);
        m_registry->setAllDesktopAssignments({{{kScreen, 2}, m_second->id().toString()}});
        QVERIFY(std::any_of(spy.cbegin(), spy.cend(), [this](const QList<QVariant>& arguments) {
            return arguments.at(0) == kScreen && arguments.at(1) == 2
                && arguments.at(2).value<PhosphorZones::Layout*>() == m_second;
        }));
    }

    /// A rule with only a layout does not hide the mode of a second rule of the context.
    void layoutOnlyRule_keepsTheModeOfTheOtherRule()
    {
        m_registry->assignLayoutById(kScreen, 1, QString(),
                                     PhosphorLayout::LayoutId::makeAutotileId(QStringLiteral("bsp")));
        PhosphorRules::Rule own = PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QString(), kScreen, 1, QString(), QStringLiteral("snapping"), m_first->id().toString(), QString(),
            m_store->ruleSet().ruleById(assignmentId(1))->priority, QString());
        own.id = QUuid::createUuid();
        own.priority += 100;
        own.actions.removeIf([](const PhosphorRules::RuleAction& action) {
            return action.type == QLatin1String(PhosphorEngineRules::ActionType::SetEngineMode);
        });
        QVERIFY(m_store->addRule(own));
        QVERIFY(m_registry->exactContextDeclaresEngineMode(kScreen, 1, QString()));
        const PhosphorZones::AssignmentEntry entry = m_registry->exactContextEntry(kScreen, 1, QString());
        QCOMPARE(entry.mode, PhosphorZones::AssignmentEntry::Autotile);
        QCOMPARE(entry.snappingLayout, m_first->id().toString());

        // The change of one field takes effect and keeps the others.
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
        QCOMPARE(m_registry->exactContextEntry(kScreen, 1, QString()).tilingAlgorithm, QStringLiteral("bsp"));
    }

    /// A rule that lost its assignment keeps its other actions, and gets the next
    /// assignment back, above the one of the whole screen. It stays one rule,
    /// with its ID and its name.
    void clearedRule_doesNotHideTheNextAssignment()
    {
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(PhosphorEngineRules::ActionParam::Value, true);
        const QString second = m_second->id().toString();
        const QUuid id = assignmentId(1);
        const QList<std::function<void()>> writers{
            [this] {
                m_registry->assignLayout(kScreen, 1, QString(), m_second);
            },
            [this, &second] {
                LayoutRegistry::AssignmentUpdate update;
                update.screenId = kScreen;
                update.virtualDesktop = 1;
                update.entry.snappingLayout = second;
                QVERIFY(m_registry->saveAssignmentEntries({update}));
            },
            [this, &second] {
                m_registry->setAllDesktopAssignments({{{kScreen, 1}, second}});
            },
        };
        for (const auto& write : writers) {
            QVERIFY(m_store->setAllRules({}));
            m_registry->assignLayout(kScreen, 1, QString(), m_first);
            PhosphorRules::Rule mixed = *m_store->ruleSet().ruleById(id);
            mixed.name = QStringLiteral("Mine");
            mixed.actions.append(lock);
            QVERIFY(m_store->updateRule(mixed));
            m_registry->clearAssignment(kScreen, 1, QString());
            const PhosphorRules::Rule cleared = *m_store->ruleSet().ruleById(id);
            QCOMPARE(cleared.actions, QList<PhosphorRules::RuleAction>{lock});
            m_registry->assignLayout(kScreen, 0, QString(), m_first);

            write();
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
            QCOMPARE(m_registry->layoutForScreen(kScreen, 2, QString()), m_first);
            QCOMPARE(m_store->ruleSet().rules().size(), 2);
            const PhosphorRules::Rule assigned = *m_store->ruleSet().ruleById(id);
            QCOMPARE(assigned.name, cleared.name);
            QCOMPARE(assigned.actions.size(), 3);
            QVERIFY(assigned.actions.contains(lock));

            // A cleared rule that the user switches off keeps its actions off.
            m_registry->clearAssignment(kScreen, 1, QString());
            QVERIFY(switchOff(id));
            write();
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
            const QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
            QCOMPARE(rules.size(), 3);
            QVERIFY(std::any_of(rules.begin(), rules.end(), [&cleared](const PhosphorRules::Rule& rule) {
                return rule.name == cleared.name && rule.actions == cleared.actions && !rule.enabled;
            }));
        }
    }

    /// A second rule of the context that is switched off does not take the
    /// assignment away from the cleared rule. That holds also when the second
    /// rule already stores the same assignment.
    void clearedRule_getsTheAssignmentBeforeASwitchedOffRule()
    {
        PhosphorRules::RuleAction lock;
        lock.type = QString(PhosphorEngineRules::ActionType::LockContext);
        lock.params.insert(PhosphorEngineRules::ActionParam::Value, true);
        const QUuid id = assignmentId(1);
        const auto assign = [this](Layout* layout) {
            m_registry->assignLayout(kScreen, 1, QString(), layout);
        };
        const auto save = [this](Layout* layout) {
            AssignmentEntry entry;
            entry.snappingLayout = layout->id().toString();
            QVERIFY(m_registry->saveAssignmentEntries({{kScreen, 1, QString(), entry}}));
        };
        const auto check = [&](Layout* layout, bool isOffWithLock, const std::function<void(Layout*)>& write) {
            QVERIFY(m_store->setAllRules({}));
            m_registry->assignLayout(kScreen, 1, QString(), m_first);
            PhosphorRules::Rule mixed = *m_store->ruleSet().ruleById(id);
            mixed.actions.append(lock);
            QVERIFY(m_store->updateRule(mixed));
            PhosphorRules::Rule off = mixed;
            off.id = QUuid::createUuid();
            off.enabled = false;
            if (!isOffWithLock) {
                off.actions.removeAll(lock);
            }
            QVERIFY(m_store->addRule(off));
            m_registry->clearAssignment(kScreen, 1, QString());
            QCOMPARE(m_store->ruleSet().ruleById(id)->actions, QList<PhosphorRules::RuleAction>{lock});
            QCOMPARE(m_store->ruleSet().ruleById(off.id)->actions, off.actions);

            write(layout);
            QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), layout);
            QCOMPARE(m_store->ruleSet().rules().size(), 2);
            QCOMPARE(m_store->ruleSet().ruleById(id)->actions.size(), 3);
            const PhosphorRules::Rule kept = *m_store->ruleSet().ruleById(off.id);
            QVERIFY(!kept.enabled);
            QCOMPARE(kept.actions, off.actions);
        };
        for (Layout* const layout : {m_first, m_second}) {
            for (const bool isOffWithLock : {true, false}) {
                check(layout, isOffWithLock, assign);
                check(layout, isOffWithLock, save);
                if (QTest::currentTestFailed()) {
                    return;
                }
            }
        }
    }
};

QTEST_GUILESS_MAIN(TestLayoutRegistryRefusedSave)
#include "test_layoutregistry_refused_save.moc"
