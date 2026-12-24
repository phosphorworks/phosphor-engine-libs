// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// An assignment whose save is refused is still in effect, so the registry
// tells its listeners and finishes the change.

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
#include <QHash>
#include <QRectF>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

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

private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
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
};

QTEST_GUILESS_MAIN(TestLayoutRegistryRefusedSave)
#include "test_layoutregistry_refused_save.moc"
