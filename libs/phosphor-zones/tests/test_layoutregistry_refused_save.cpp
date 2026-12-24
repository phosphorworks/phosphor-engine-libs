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
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QRectF>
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

    void newAssignmentOfTheScreen_keepsTheOnesOfItsDesktops()
    {
        m_registry->assignLayout(kScreen, 1, QString(), m_second);
        breakTheFile();
        m_registry->assignLayout(kScreen, 0, QString(), m_first);
        QVERIFY(m_store->loadFailed());
        QCOMPARE(m_registry->layoutForScreen(kScreen, 1, QString()), m_second);
        QCOMPARE(m_registry->layoutForScreen(kScreen, 2, QString()), m_first);
    }
};

QTEST_GUILESS_MAIN(TestLayoutRegistryRefusedSave)
#include "test_layoutregistry_refused_save.moc"
