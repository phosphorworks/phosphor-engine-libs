// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The session layer of LayoutRegistry: a layout switch made while the
// session-only provider is on applies at once, is never written to the rule
// store, and gives way to a saved assignment.

#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <PhosphorEngineRules/ActionParams.h>
#include <PhosphorEngineRules/ActionTypes.h>
#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorFsLoader/FileLock.h>
#include <PhosphorRules/Rule.h>
#include <PhosphorRules/RuleAction.h>
#include <PhosphorRules/RuleSet.h>
#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRectF>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

using PhosphorZones::AssignmentEntry;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;

namespace {

const QString Screen = QStringLiteral("screen-a");
const QString Activity = QStringLiteral("activity-a");
constexpr int Desktop = 1;

/// Another program writes the layout of the file @p from with an edit to the file @p to.
bool editJson(const QString& from, const QString& to, const std::function<void(QJsonObject&)>& edit)
{
    QFile in(from);
    if (!in.open(QIODevice::ReadOnly)) {
        return false;
    }
    QJsonObject json = QJsonDocument::fromJson(in.readAll()).object();
    in.close();
    edit(json);
    QFile out(to);
    return out.open(QIODevice::WriteOnly) && out.write(QJsonDocument(json).toJson()) > 0;
}

/// What another program does at the time when the registry reports that it could not delete a layout file.
std::function<void()> s_atFailedDeletion;
QtMessageHandler s_handlerBefore = nullptr;

void actAtFailedDeletion(QtMsgType type, const QMessageLogContext& context, const QString& message)
{
    if (s_atFailedDeletion && message.contains(QLatin1String("Failed to delete the layout file"))) {
        std::exchange(s_atFailedDeletion, nullptr)();
    }
    if (s_handlerBefore) {
        s_handlerBefore(type, context, message);
    }
}

} // namespace

class TestLayoutRegistrySession : public QObject
{
    Q_OBJECT

private:
    /// Another program changes the files of the registry.
    bool writeOutside(const std::function<bool(LayoutRegistry&)>& edit) const
    {
        PhosphorRules::RuleStore rules(rulesPath());
        LayoutRegistry writer(&rules, QStringLiteral("phosphor-zones-test/layouts"));
        writer.setLiveReload(false);
        writer.setLayoutDirectory(m_dir->path() + QStringLiteral("/layouts"));
        writer.loadLayouts();
        writer.loadAssignments();
        return edit(writer);
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<PhosphorRules::RuleStore> m_store;
    std::unique_ptr<LayoutRegistry> m_registry;
    Layout* m_first = nullptr;
    Layout* m_second = nullptr;
    bool m_sessionOnly = true;

    QString rulesPath() const
    {
        return m_dir->path() + QStringLiteral("/rules.json");
    }

    Layout* addLayout(const QString& name)
    {
        auto* layout = new Layout(name);
        auto* zone = new PhosphorZones::Zone();
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        m_registry->addLayout(layout);
        return layout;
    }

    /// What a fresh process reads back from the rule file: the saved
    /// assignment of the context, with no session layer.
    QString savedLayoutAfterRestart(const QString& activity = QString()) const
    {
        PhosphorRules::RuleStore store(rulesPath());
        LayoutRegistry registry(&store, QStringLiteral("phosphor-zones-test/layouts"));
        return registry.exactContextEntry(Screen, Desktop, activity).snappingLayout;
    }

    static QString idOf(const Layout* layout)
    {
        return layout->id().toString();
    }

    /// @p match with each ScreenId leaf equal to @p from set to @p to.
    static PhosphorRules::MatchExpression renamedLeaves(const PhosphorRules::MatchExpression& match,
                                                        const QString& from, const QString& to)
    {
        using PhosphorRules::MatchExpression;
        if (match.isLeaf()) {
            const auto& predicate = match.predicate();
            if (predicate.field == PhosphorRules::Field::ScreenId && predicate.value.toString() == from) {
                return MatchExpression::makeLeaf(predicate.field, predicate.op, to);
            }
            return match;
        }
        QList<MatchExpression> children;
        for (const MatchExpression& child : match.children()) {
            children.append(renamedLeaves(child, from, to));
        }
        switch (match.kind()) {
        case MatchExpression::Kind::Any:
            return MatchExpression::makeAny(children);
        case MatchExpression::Kind::None:
            return MatchExpression::makeNone(children);
        default:
            return MatchExpression::makeAll(children);
        }
    }

    /// The new number of each desktop when desktop 2 of 4 is removed, or 0
    /// for the removed one. A number outside the old list stays.
    static int removeSecondOfFour(int desktop)
    {
        switch (desktop) {
        case 2:
            return 0;
        case 3:
            return 2;
        case 4:
            return 3;
        default:
            return desktop;
        }
    }

    /// @p match with each VirtualDesktop leaf moved through @p position.
    static PhosphorRules::MatchExpression renumberedLeaves(const PhosphorRules::MatchExpression& match,
                                                           const std::function<int(int)>& position)
    {
        using PhosphorRules::MatchExpression;
        if (match.isLeaf()) {
            const auto& predicate = match.predicate();
            if (predicate.field == PhosphorRules::Field::VirtualDesktop) {
                return MatchExpression::makeLeaf(predicate.field, predicate.op, position(predicate.value.toInt()));
            }
            return match;
        }
        QList<MatchExpression> children;
        for (const MatchExpression& child : match.children()) {
            children.append(renumberedLeaves(child, position));
        }
        switch (match.kind()) {
        case MatchExpression::Kind::Any:
            return MatchExpression::makeAny(children);
        case MatchExpression::Kind::None:
            return MatchExpression::makeNone(children);
        default:
            return MatchExpression::makeAll(children);
        }
    }

private Q_SLOTS:
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_dir->isValid());
        m_store = std::make_unique<PhosphorRules::RuleStore>(rulesPath());
        m_registry = std::make_unique<LayoutRegistry>(m_store.get(), QStringLiteral("phosphor-zones-test/layouts"));
        const QString layoutDir = m_dir->path() + QStringLiteral("/layouts");
        QVERIFY(QDir().mkpath(layoutDir));
        m_registry->setLayoutDirectory(layoutDir);
        m_registry->setCurrentVirtualDesktop(Desktop);
        m_sessionOnly = true;
        m_registry->setSessionOnlyLayoutSwitchProvider([this]() {
            return m_sessionOnly;
        });
        m_first = addLayout(QStringLiteral("First"));
        m_second = addLayout(QStringLiteral("Second"));
        // The saved assignment, made outside a layout switch.
        m_registry->assignLayout(Screen, Desktop, QString(), m_first);
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
    }

    void cleanup()
    {
        m_registry.reset();
        m_store.reset();
        m_dir.reset();
    }

    void assignsMode_countsOnlyWhatSetsAMode_data()
    {
        QTest::addColumn<QString>("choice");
        QTest::addColumn<QString>("screen"); ///< The one that the test asks about
        QTest::addColumn<bool>("assigns");
        const QString other = QStringLiteral("screen-b");
        QTest::newRow("nothing") << QString() << other << false;
        QTest::newRow("assignment") << QStringLiteral("desktop") << other << true;
        QTest::newRow("assignment of the monitor, for a part")
            << QStringLiteral("desktop") << other + QStringLiteral("/vs:0") << true;
        QTest::newRow("snapping without a layout for all desktops") << QStringLiteral("all") << other << true;
        QTest::newRow("rule with a mode") << QStringLiteral("mode") << other << true;
        QTest::newRow("rule with a mode that is off") << QStringLiteral("mode off") << other << false;
        QTest::newRow("rule with only a layout") << QStringLiteral("layout") << other << false;
        QTest::newRow("switch for this session") << QStringLiteral("session") << other << false;
    }
    /// A mode that comes from the default is not the choice of the user for this context.
    void assignsMode_countsOnlyWhatSetsAMode()
    {
        QFETCH(const QString, choice);
        QFETCH(const QString, screen);
        QFETCH(const bool, assigns);
        const QString other = QStringLiteral("screen-b");
        AssignmentEntry entry;
        entry.mode = AssignmentEntry::Snapping;
        if (choice == QLatin1String("desktop")) {
            entry.mode = AssignmentEntry::Scrolling;
            m_registry->setAssignmentEntryDirect(other, Desktop, QString(), entry);
        } else if (choice == QLatin1String("all")) {
            m_registry->setAssignmentEntryDirect(other, 0, QString(), entry);
        } else if (choice == QLatin1String("session")) {
            entry.mode = AssignmentEntry::Scrolling;
            m_registry->setSessionAssignmentEntries(
                {{.screenId = other, .virtualDesktop = Desktop, .activity = {}, .entry = entry}});
        } else if (!choice.isEmpty()) {
            PhosphorRules::Rule rule;
            rule.id = QUuid::createUuid();
            rule.name = choice;
            rule.enabled = choice != QLatin1String("mode off");
            rule.priority = 1000000;
            rule.match = PhosphorRules::MatchExpression::makeLeaf(PhosphorRules::Field::ScreenId,
                                                                  PhosphorRules::Operator::Equals, other);
            PhosphorRules::RuleAction action;
            if (choice == QLatin1String("layout")) {
                action.type = QString(PhosphorEngineRules::ActionType::SetSnappingLayout);
                action.params.insert(QString(PhosphorEngineRules::ActionParam::LayoutId), idOf(m_second));
            } else {
                action.type = QString(PhosphorEngineRules::ActionType::SetEngineMode);
                action.params.insert(QString(PhosphorEngineRules::ActionParam::Mode), QStringLiteral("scrolling"));
            }
            rule.actions = {action};
            QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
            rules.append(rule);
            QVERIFY(m_store->setAllRules(rules));
            if (choice == QLatin1String("layout")) {
                QCOMPARE(m_registry->layoutForScreen(other, Desktop, QString()), m_second); // The rule is in force.
            }
        }
        QCOMPARE(m_registry->assignsMode(screen, Desktop, QString()), assigns);
    }

    void sessionCycle_appliesWithoutSaving()
    {
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        m_registry->cycleToNextLayout(Screen);

        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);
        QCOMPARE(m_registry->assignmentIdForScreen(Screen, Desktop, QString()), idOf(m_second));
        QVERIFY(!assigned.isEmpty());
        QVERIFY(m_registry->hasSessionAssignment(Screen, Desktop, QString()));
        // The saved assignment does not change, in memory or on disk.
        QCOMPARE(m_registry->exactContextEntry(Screen, Desktop, QString()).snappingLayout, idOf(m_first));
        QCOMPARE(savedLayoutAfterRestart(), idOf(m_first));
    }

    void rememberCycle_saves()
    {
        m_sessionOnly = false;
        m_registry->cycleToNextLayout(Screen);

        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(savedLayoutAfterRestart(), idOf(m_second));
    }

    void sessionQuickSlot_appliesWithoutSaving()
    {
        m_registry->setQuickLayoutSlot(AssignmentEntry::Snapping, 2, idOf(m_second));
        m_registry->applyQuickLayout(AssignmentEntry::Snapping, 2, Screen);

        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);
        QCOMPARE(savedLayoutAfterRestart(), idOf(m_first));
    }

    void writeOutsideScope_isSaved()
    {
        // The settings app writes outside a layout switch: always saved.
        m_registry->assignLayoutById(Screen, Desktop, QString(), idOf(m_second));

        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(savedLayoutAfterRestart(), idOf(m_second));
    }

    void callerScope_routesToSession()
    {
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayoutById(Screen, Desktop, Activity, idOf(m_second));
        }
        QVERIFY(m_registry->hasSessionAssignment(Screen, Desktop, Activity));
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, Activity), m_second);
        // Another activity keeps the saved assignment.
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QStringLiteral("activity-b")), m_first);
        QVERIFY(!m_registry->hasExplicitAssignment(Screen, Desktop, Activity));

        // After the scope, a write is saved again.
        m_registry->assignLayoutById(Screen, Desktop, QString(), idOf(m_first));
        QCOMPARE(savedLayoutAfterRestart(), idOf(m_first));
    }

    /// Where the entry of a context comes from.
    void theSourceOfAnAssignment()
    {
        using Source = LayoutRegistry::AssignmentSource;
        // init() assigned a layout to Screen already.
        const QString screen = QStringLiteral("screen-b");
        AssignmentEntry entry;
        entry.mode = AssignmentEntry::Scrolling;
        QCOMPARE(m_registry->assignmentSource(Screen, Desktop, QString()), Source::Saved);
        QCOMPARE(m_registry->assignmentSource(screen, Desktop, QString()), Source::Default);
        QVERIFY(m_registry->screenAssignments().isEmpty());
        m_registry->setAssignmentEntryDirect(screen, 0, QString(), entry);
        QCOMPARE(m_registry->assignmentSource(screen, Desktop, QString()), Source::Saved);
        QCOMPARE(m_registry->screenAssignments().size(), 1);
        QCOMPARE(m_registry->screenAssignments().value(screen), entry);
        QCOMPARE(m_registry->desktopAssignments().size(), 1);

        {
            const LayoutRegistry::LayoutSwitchScope scope(m_registry.get());
            m_registry->assignLayoutById(screen, Desktop, QString(), idOf(m_second));
        }
        QCOMPARE(m_registry->assignmentSource(screen, Desktop, QString()), Source::Session);
        QCOMPARE(m_registry->sessionAssignments().size(), 1);
        QCOMPARE(m_registry->assignmentSource(screen, Desktop + 1, QString()), Source::Saved);
    }

    /// The identifier of an output flips when a monitor of the same model
    /// connects or leaves. Its session switch and the layouts that are
    /// allowed on it follow the new id, and the layouts are saved. An id that
    /// only shares the prefix is another output and stays.
    void renameScreen_movesSessionSwitchAndAllowedScreens()
    {
        const QString renamed = QStringLiteral("screen-a/DP-2");
        const QString sibling = QStringLiteral("screen-a2");
        m_registry->cycleToNextLayout(Screen);
        QVERIFY(m_registry->hasSessionAssignment(Screen, Desktop, QString()));
        m_second->setAllowedScreens({Screen + QStringLiteral("/vs:1"), sibling});

        m_registry->renameScreen(Screen, renamed);

        QVERIFY(!m_registry->hasSessionAssignment(Screen, Desktop, QString()));
        QVERIFY(m_registry->hasSessionAssignment(renamed, Desktop, QString()));
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        const QStringList allowed{renamed + QStringLiteral("/vs:1"), sibling};
        QCOMPARE(m_second->allowedScreens(), allowed);
        QVERIFY(m_first->allowedScreens().isEmpty());
        // The change was saved: a saved layout is clean.
        QVERIFY(!m_second->isDirty());
    }

    /// The saved assignment rule of the context moves with the session switch
    /// that covers it. The registry writes the moved rules as its own write,
    /// so the rule change does not drop the session switch, and both are
    /// under the new id after the flip.
    void renameScreen_withTheRules_keepsTheSessionSwitch()
    {
        const QString renamed = QStringLiteral("screen-a/DP-2");
        m_registry->cycleToNextLayout(Screen);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);
        QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
        for (PhosphorRules::Rule& rule : rules) {
            rule.match = renamedLeaves(rule.match, Screen, renamed);
            rule.id = QUuid::createUuid();
        }

        m_registry->renameScreen(Screen, renamed, rules);

        QVERIFY(m_registry->hasSessionAssignment(renamed, Desktop, QString()));
        QCOMPARE(m_registry->layoutForScreen(renamed, Desktop, QString()), m_second);
        QCOMPARE(m_registry->exactContextEntry(renamed, Desktop, QString()).snappingLayout, idOf(m_first));
        QVERIFY(m_registry->exactContextEntry(Screen, Desktop, QString()).snappingLayout.isEmpty());
    }

    /// A listener of the rule change finds the session switch and the
    /// allowed screens under the new id already.
    void renameScreen_rulesChangeLast()
    {
        const QString renamed = QStringLiteral("screen-a/DP-2");
        m_registry->cycleToNextLayout(Screen);
        m_second->setAllowedScreens({Screen});
        QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
        for (PhosphorRules::Rule& rule : rules) {
            rule.match = renamedLeaves(rule.match, Screen, renamed);
            rule.id = QUuid::createUuid();
        }
        bool sawSession = false;
        bool sawAllowed = false;
        int seen = 0;
        const QMetaObject::Connection listener =
            connect(m_store.get(), &PhosphorRules::RuleStore::rulesChanged, this, [&]() {
                ++seen;
                sawSession = m_registry->hasSessionAssignment(renamed, Desktop, QString());
                sawAllowed = m_second->allowedScreens() == QStringList{renamed};
            });

        m_registry->renameScreen(Screen, renamed, rules);
        disconnect(listener);

        QVERIFY(seen > 0);
        QVERIFY(sawSession);
        QVERIFY(sawAllowed);
    }

    /// A change of the layouts is announced when the new id has its layout. A listener would otherwise find the
    /// default layout on the screen, and the windows of the screen would lose their zones.
    void renameScreen_announcesTheLayoutsLast_data()
    {
        QTest::addColumn<bool>("held");
        QTest::newRow("a layout that the registry changes") << false;
        QTest::newRow("a file that changed while the reload is held") << true;
    }
    void renameScreen_announcesTheLayoutsLast()
    {
        QFETCH(bool, held);
        const QString renamed = QStringLiteral("screen-a/DP-2");
        const QUuid assigned = m_second->id();
        m_sessionOnly = false;
        m_registry->assignLayout(Screen, Desktop, QString(), m_second);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString())->id(), assigned);
        QCOMPARE(m_registry->defaultLayout()->id(), m_first->id());
        QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
        for (PhosphorRules::Rule& rule : rules) {
            rule.match = renamedLeaves(rule.match, Screen, renamed);
            rule.id = QUuid::createUuid();
        }
        int seen = 0;
        int wrong = 0;
        const auto look = [&]() {
            ++seen;
            const Layout* const shown = m_registry->layoutForScreen(renamed, Desktop, QString());
            wrong += !shown || shown->id() != assigned;
        };
        QObject listener;
        const QUuid edited = m_first->id();
        if (held) {
            m_registry->loadLayouts();
            m_first = m_registry->layoutById(edited);
            // No layout in memory names the screen. Only the file does.
            m_registry->setReloadHeld(true);
            QFile file(m_first->sourcePath());
            QVERIFY(file.open(QIODevice::ReadWrite));
            QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
            json.insert(PhosphorZones::ZoneJsonKeys::AllowedScreens, QJsonArray{Screen});
            file.resize(0);
            file.seek(0);
            file.write(QJsonDocument(json).toJson());
            file.close();
            connect(m_registry.get(), &LayoutRegistry::layoutsChanged, &listener, look);
            connect(m_registry.get(), &LayoutRegistry::activeLayoutChanged, &listener, look);
        } else {
            m_first->setAllowedScreens({Screen});
            connect(m_first, &Layout::layoutModified, &listener, look);
        }
        const auto screensInFile = [this, edited] {
            QFile file(m_registry->layoutById(edited)->sourcePath());
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll())
                                                        .object()
                                                        .value(PhosphorZones::ZoneJsonKeys::AllowedScreens)
                                                        .toVariant()
                                                        .toStringList()
                                                  : QStringList();
        };

        m_registry->renameScreen(Screen, renamed, rules);

        // While the reload is held, the file moves and the registry says nothing.
        QCOMPARE(seen > 0, !held);
        QCOMPARE(wrong, 0);
        QCOMPARE(screensInFile(), QStringList{renamed});
        QCOMPARE(m_registry->layoutById(edited)->allowedScreens(), held ? QStringList() : QStringList{renamed});
        QVERIFY(!m_registry->layoutById(edited)->isDirty());
    }

    /// A layout of the system gets new desktop numbers while the reload is held. They move once, in the file of the
    /// user that the move makes or in the one that another program made. The registry does not replace that one.
    void renumberAllowedDesktops_heldLayoutOfTheSystem_data()
    {
        QTest::addColumn<bool>("copied");
        QTest::newRow("no file of the user") << false;
        QTest::newRow("copied by another program") << true;
    }
    void renumberAllowedDesktops_heldLayoutOfTheSystem()
    {
        QFETCH(bool, copied);
        const QByteArray dirsBefore = qgetenv("XDG_DATA_DIRS");
        const auto restore = qScopeGuard([&dirsBefore] {
            dirsBefore.isNull() ? qunsetenv("XDG_DATA_DIRS") : qputenv("XDG_DATA_DIRS", dirsBefore);
        });
        qputenv("XDG_DATA_DIRS", m_dir->path().toUtf8());
        m_first->setAllowedDesktops({1});
        const QUuid id = m_first->id();
        const QString systemDir = m_dir->path() + QStringLiteral("/phosphor-zones-test/layouts/");
        QVERIFY(QDir().mkpath(systemDir));
        const QString userFile = m_first->sourcePath();
        const QString name = QFileInfo(userFile).fileName();
        QVERIFY(QFile::rename(userFile, systemDir + name));
        m_registry->loadLayouts();
        QVERIFY(m_registry->layoutById(id)->isSystemLayout());
        m_registry->setReloadHeld(true);
        if (copied) {
            QVERIFY(editJson(systemDir + name, userFile, [](QJsonObject& json) {
                json.insert(PhosphorZones::ZoneJsonKeys::Name, QStringLiteral("Edited"));
            }));
        }

        m_registry->renumberAllowedDesktops([](int desktop) {
            return desktop + 1;
        });

        QCOMPARE(m_registry->layoutById(id)->allowedDesktops(), QList<int>{2});
        QCOMPARE(m_registry->layoutById(id)->name(), QStringLiteral("First"));
        m_registry->setReloadHeld(false);
        m_registry->reloadChangedFiles();
        QCOMPARE(m_registry->layoutById(id)->allowedDesktops(), QList<int>{2});
        QCOMPARE(m_registry->layoutById(id)->name(), copied ? QStringLiteral("Edited") : QStringLiteral("First"));
    }

    /// A file that cannot be written gets each move that it misses before the registry reads it again.
    void renumberAllowedDesktops_heldFileThatFailsMovesLater()
    {
        m_first->setAllowedDesktops({1});
        const QUuid id = m_first->id();
        const QString path = m_first->sourcePath();
        m_registry->loadLayouts();
        m_registry->setReloadHeld(true);
        QVERIFY(editJson(path, path, [](QJsonObject& json) {
            json.insert(PhosphorZones::ZoneJsonKeys::AllowedDesktops, QJsonArray{1, 5});
        }));
        // Nobody can lock the file for a write then, also not root.
        const QString lockFile = path + QStringLiteral(".lock");
        QVERIFY(QDir().mkdir(lockFile));
        m_registry->renumberAllowedDesktops([](int desktop) {
            return desktop + 1;
        });
        m_registry->renumberAllowedDesktops([](int desktop) {
            return desktop * 10;
        });
        QCOMPARE(m_registry->layoutById(id)->allowedDesktops(), QList<int>{20});
        QVERIFY(QDir().rmdir(lockFile));
        m_registry->setReloadHeld(false);
        m_registry->reloadChangedFiles();
        QCOMPARE(m_registry->layoutById(id)->allowedDesktops(), (QList<int>{20, 60}));
        // Each move applies once.
        m_registry->reloadChangedFiles();
        QCOMPARE(m_registry->layoutById(id)->allowedDesktops(), (QList<int>{20, 60}));
    }

    /// A file that never takes the move does not hide what another program writes into it.
    void renumberAllowedDesktops_heldFileThatStaysReadOnlyIsRead()
    {
        m_first->setAllowedDesktops({1});
        const QUuid id = m_first->id();
        const QString path = m_first->sourcePath();
        m_registry->loadLayouts();
        m_registry->setRetryInterval(std::chrono::hours(1));
        m_registry->setReloadHeld(true);
        // Nobody can lock the file for a write then, also not root.
        QVERIFY(QDir().mkdir(path + QStringLiteral(".lock")));
        m_registry->renumberAllowedDesktops([](int desktop) {
            return desktop + 1;
        });
        QVERIFY(editJson(path, path, [](QJsonObject& json) {
            json.insert(PhosphorZones::ZoneJsonKeys::Name, QStringLiteral("Edited"));
        }));
        m_registry->setReloadHeld(false);
        m_registry->reloadChangedFiles();
        QCOMPARE(m_registry->layoutById(id)->name(), QStringLiteral("Edited"));
    }

    /// Another program holds the lock of a file longer than the limit. The layout keeps the move through a reload, and
    /// savePending() writes it.
    void renumberAllowedDesktops_heldFileInUseMovesLater()
    {
        using PhosphorFsLoader::FileLock;
        m_registry->setRetryInterval(std::chrono::hours(1));
        m_first->setAllowedDesktops({1});
        const QUuid id = m_first->id();
        const QString path = m_first->sourcePath();
        m_registry->loadLayouts();
        m_registry->setReloadHeld(true);
        FileLock::setDefaultTimeout(std::chrono::milliseconds::zero());
        const auto restore = qScopeGuard([] {
            FileLock::setDefaultTimeout(std::chrono::milliseconds(FileLock::DefaultTimeoutMs));
        });
        std::optional<FileLock> lock(FileLock::acquire(path));
        QVERIFY(lock->isLocked());
        m_registry->renumberAllowedDesktops([](int desktop) {
            return desktop + 1;
        });
        m_registry->setReloadHeld(false);
        m_registry->reloadChangedFiles();
        QCOMPARE(m_registry->layoutById(id)->allowedDesktops(), QList<int>{2});
        QVERIFY(!m_registry->savePending());

        lock.reset();
        QVERIFY(m_registry->savePending());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(json.value(PhosphorZones::ZoneJsonKeys::AllowedDesktops).toArray(), QJsonArray{2});
        m_registry->reloadChangedFiles();
        QCOMPARE(m_registry->layoutById(id)->allowedDesktops(), QList<int>{2});
    }

    /// An edit that no file has yet stays unsaved when the desktops move while the reload is held.
    void renumberAllowedDesktops_heldKeepsAnUnsavedEdit()
    {
        const QUuid id = m_first->id();
        m_registry->loadLayouts();
        m_registry->setReloadHeld(true);
        Layout* const layout = m_registry->layoutById(id);
        layout->setAllowedDesktops({1});
        layout->markDirty();
        m_registry->renumberAllowedDesktops([](int desktop) {
            return desktop + 1;
        });
        QVERIFY(layout->isDirty());
        QCOMPARE(layout->allowedDesktops(), QList<int>{2});
    }

    /// The runtime hides a layout while the reload is held. The file of the settings is shared, so it takes what
    /// another program hid. The files of the layouts still wait, and a setting that only a file of a layout has stays.
    void setLayoutHidden_heldTakesOnlyTheSettingsOfOthers()
    {
        const Layout* const third = addLayout(QStringLiteral("Third"));
        const QUuid own = m_first->id();
        const QUuid hidden = m_second->id();
        const QUuid gone = third->id();
        const QString hiddenPath = m_second->sourcePath();
        const QString gonePath = third->sourcePath();
        QVERIFY(editJson(hiddenPath, hiddenPath, [](QJsonObject& json) {
            json.insert(PhosphorZones::ZoneJsonKeys::AutoAssign, true);
        }));
        m_registry->loadLayouts();
        QVERIFY(m_registry->layoutById(hidden)->autoAssign());
        m_registry->setReloadHeld(true);

        QVERIFY(writeOutside([&](LayoutRegistry& writer) {
            return writer.setLayoutHidden(hidden, true);
        }));
        QVERIFY(editJson(hiddenPath, hiddenPath, [](QJsonObject& json) {
            json.insert(PhosphorZones::ZoneJsonKeys::Name, QStringLiteral("Edited"));
        }));
        QVERIFY(QFile::remove(gonePath));
        QSignalSpy removed(m_registry.get(), &LayoutRegistry::layoutRemoved);

        QVERIFY(m_registry->setLayoutHidden(own, true));
        QCoreApplication::processEvents();
        QVERIFY(m_registry->layoutById(own)->hiddenFromSelector());
        QVERIFY(m_registry->layoutById(hidden)->hiddenFromSelector());
        QVERIFY(m_registry->layoutById(hidden)->autoAssign());
        QCOMPARE(m_registry->layoutById(hidden)->name(), QStringLiteral("Second"));
        QVERIFY(m_registry->layoutById(gone));
        QCOMPARE(removed.count(), 0);

        // A later write keeps the setting of the other program.
        QVERIFY(m_registry->setLayoutHidden(own, false));
        m_registry->setReloadHeld(false);
        m_registry->reloadChangedFiles();
        QVERIFY(!m_registry->layoutById(own)->hiddenFromSelector());
        QVERIFY(m_registry->layoutById(hidden)->hiddenFromSelector());
        QCOMPARE(m_registry->layoutById(hidden)->name(), QStringLiteral("Edited"));
        QVERIFY(!m_registry->layoutById(gone));
    }

    void write_takesTheSettingsOfOthers_data()
    {
        QTest::addColumn<QString>("write");
        QTest::addColumn<bool>("held");
        for (const bool held : {false, true}) {
            for (const char* const write :
                 {"save", "remove", "remove that fails", "restore after a remove that fails", "overrides"}) {
                QTest::addRow("%s, held %d", write, held) << QString::fromLatin1(write) << held;
            }
        }
    }

    /// Each write of the shared settings takes the settings of another program, and the layouts show them.
    void write_takesTheSettingsOfOthers()
    {
        QFETCH(QString, write);
        QFETCH(bool, held);
        // The registry removes only layouts that are in the data directory of the user.
        const QByteArray homeBefore = qgetenv("XDG_DATA_HOME");
        const auto restore = qScopeGuard([&homeBefore] {
            homeBefore.isNull() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", homeBefore);
        });
        qputenv("XDG_DATA_HOME", m_dir->path().toUtf8());
        m_registry->setLiveReload(false);
        const QUuid own = m_first->id();
        const QUuid hidden = m_second->id();
        // A directory with this name makes each removal of the layout file fail, also for root.
        const QString lockFile = m_first->sourcePath() + QStringLiteral(".lock");
        QVERIFY(m_registry->setLayoutHidden(own, true));
        m_registry->loadLayouts();
        m_registry->setReloadHeld(held);
        const auto hideOutside = [&] {
            return writeOutside([&](LayoutRegistry& writer) {
                return writer.setLayoutHidden(hidden, true);
            });
        };
        // The removal writes the settings, and writes them again when it cannot delete the layout file. In this case,
        // the other program writes between the two.
        const bool betweenTheWrites = write == QLatin1String("restore after a remove that fails");
        QVERIFY(betweenTheWrites || hideOutside());
        QVERIFY(!m_registry->layoutById(hidden)->hiddenFromSelector());

        Layout* const layout = m_registry->layoutById(own);
        QVERIFY(!layout->isSystemLayout());
        if (write == QLatin1String("save")) {
            layout->setAutoAssign(true);
            m_registry->saveLayout(layout);
        } else if (write == QLatin1String("remove")) {
            QVERIFY(m_registry->removeLayout(layout));
        } else if (write == QLatin1String("remove that fails")) {
            QVERIFY(QDir().mkdir(lockFile));
            QVERIFY(!m_registry->removeLayout(layout));
            QVERIFY(m_registry->layoutById(own)->hiddenFromSelector());
        } else if (betweenTheWrites) {
            QVERIFY(QDir().mkdir(lockFile));
            bool isWritten = false;
            s_atFailedDeletion = [&] {
                isWritten = hideOutside();
            };
            s_handlerBefore = qInstallMessageHandler(actAtFailedDeletion);
            const auto restoreHandler = qScopeGuard([&] {
                qInstallMessageHandler(std::exchange(s_handlerBefore, nullptr));
                s_atFailedDeletion = nullptr;
            });
            QVERIFY(!m_registry->removeLayout(layout));
            QVERIFY(isWritten);
            QVERIFY(m_registry->layoutById(own)->hiddenFromSelector());
        } else {
            QVERIFY(m_registry->saveAutotileOverrides(QStringLiteral("bsp"), {{QStringLiteral("gap"), 4}}));
        }
        QTRY_VERIFY(m_registry->layoutById(hidden)->hiddenFromSelector());
    }

    /// The registry takes a setting of another program before it has layouts. The layouts that it loads have it, so
    /// the next change of that setting reaches them too.
    void loadLayouts_startsWithTheSettingsOfTheFile()
    {
        const QUuid own = m_first->id();
        const QUuid other = m_second->id();
        const auto hideOutside = [&](bool isHidden) {
            return writeOutside([&](LayoutRegistry& writer) {
                return writer.setLayoutHidden(other, isHidden);
            });
        };
        LayoutRegistry registry(m_store.get(), QStringLiteral("phosphor-zones-test/layouts"));
        registry.setLiveReload(false);
        registry.setLayoutDirectory(m_dir->path() + QStringLiteral("/layouts"));
        QVERIFY(hideOutside(true));
        QVERIFY(registry.saveAutotileOverrides(QStringLiteral("bsp"), {{QStringLiteral("gap"), 4}}));
        registry.loadLayouts();
        QVERIFY(registry.layoutById(other)->hiddenFromSelector());
        registry.setReloadHeld(true);
        QVERIFY(hideOutside(false));
        QVERIFY(registry.setLayoutHidden(own, true));
        QVERIFY(!registry.layoutById(other)->hiddenFromSelector());
    }

    /// A slot of the layouts holds the reload. An explicit read goes on, and a read for a release stops.
    void reloadChangedFiles_slotHoldsTheReload()
    {
        const QUuid own = m_first->id();
        const QUuid other = m_second->id();
        m_registry->loadLayouts();
        m_registry->setLiveReload(false);
        connect(m_registry.get(), &LayoutRegistry::layoutsChanged, this, [this] {
            m_registry->setReloadHeld(true);
        });
        for (const bool onlyWhileReleased : {true, false}) {
            m_registry->setReloadHeld(false);
            QVERIFY(writeOutside([&](LayoutRegistry& writer) {
                return writer.setLayoutHidden(other, onlyWhileReleased)
                    && writer.applyQuickLayoutSlotEdits({{AssignmentEntry::Snapping, 3, own.toString()}});
            }));
            m_registry->reloadChangedFiles(onlyWhileReleased);
            QCOMPARE(m_registry->layoutById(other)->hiddenFromSelector(), onlyWhileReleased);
            QCOMPARE(m_registry->quickLayoutSlots(AssignmentEntry::Snapping).isEmpty(), onlyWhileReleased);
        }
    }

    /// Both shared files change at once, and a slot of the quick slots holds the reload. The settings then wait.
    void watcher_slotOfTheQuickSlotsHoldsTheSettings()
    {
        const QUuid own = m_first->id();
        const QUuid other = m_second->id();
        m_registry->loadLayouts();
        m_registry->loadAssignments();
        m_registry->setWatchDebounceForTest(200);
        connect(m_registry.get(), &LayoutRegistry::quickLayoutSlotsChanged, this, [this] {
            m_registry->setReloadHeld(true);
        });
        QSignalSpy slotsChanged(m_registry.get(), &LayoutRegistry::quickLayoutSlotsChanged);
        QVERIFY(writeOutside([&](LayoutRegistry& writer) {
            return writer.setLayoutHidden(other, true)
                && writer.applyQuickLayoutSlotEdits({{AssignmentEntry::Snapping, 3, own.toString()}});
        }));
        QVERIFY(slotsChanged.wait());
        QVERIFY(!m_registry->layoutById(other)->hiddenFromSelector());
        m_registry->setReloadHeld(false);
        m_registry->reloadChangedFiles();
        QVERIFY(m_registry->layoutById(other)->hiddenFromSelector());
    }

    /// Another program deletes layouts. A reload announces each one while its object still exists.
    void reload_announcesTheLayoutsThatAreGone()
    {
        const QSet<QUuid> gone{m_first->id(), m_second->id()};
        const QStringList paths{m_first->sourcePath(), m_second->sourcePath()};
        const QUuid kept = addLayout(QStringLiteral("Third"))->id();
        m_registry->loadLayouts();
        QSet<QUuid> removed;
        connect(m_registry.get(), &LayoutRegistry::layoutRemoved, this, [&](const Layout* layout) {
            QVERIFY(!m_registry->layoutById(layout->id()));
            removed.insert(layout->id());
        });
        for (const QString& path : paths) {
            QVERIFY(QFile::remove(path));
        }
        m_registry->reloadChangedFiles();
        QCOMPARE(removed, gone);
        QVERIFY(m_registry->layoutById(kept));
    }

    /// Desktop 2 of 4 is removed, so desktops 3 and 4 are 2 and 3 now. A
    /// session switch follows its desktop, the switch of the removed desktop
    /// goes, and a switch for every desktop stays.
    void renumberDesktops_movesSessionSwitchesWithTheirDesktops()
    {
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(Screen, 2, QString(), m_first);
            m_registry->assignLayout(Screen, 3, QString(), m_second);
            m_registry->assignLayout(Screen, 4, Activity, m_first);
            m_registry->assignLayout(QStringLiteral("screen-b"), 0, QString(), m_second);
        }
        QCOMPARE(m_registry->sessionAssignmentCount(), 4);

        m_registry->renumberDesktops(removeSecondOfFour);

        QCOMPARE(m_registry->sessionAssignmentCount(), 3);
        QVERIFY(!m_registry->hasSessionAssignment(Screen, 3, QString()));
        QVERIFY(m_registry->hasSessionAssignment(Screen, 2, QString()));
        QVERIFY(m_registry->hasSessionAssignment(Screen, 3, Activity));
        QVERIFY(!m_registry->hasSessionAssignment(Screen, 4, Activity));
        QVERIFY(m_registry->hasSessionAssignment(QStringLiteral("screen-b"), 0, QString()));
        QCOMPARE(m_registry->layoutForScreen(Screen, 2, QString()), m_second);
        QCOMPARE(m_registry->layoutForScreen(Screen, 3, Activity), m_first);
    }

    /// The saved assignment rule of the desktop moves with the session switch
    /// that covers it. The registry writes the moved rules as its own write,
    /// so the rule change does not drop the session switch.
    void renumberDesktops_withTheRules_keepsTheSessionSwitch()
    {
        m_registry->assignLayout(Screen, 3, QString(), m_first);
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(Screen, 3, QString(), m_second);
        }
        QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
        for (PhosphorRules::Rule& rule : rules) {
            rule.match = renumberedLeaves(rule.match, removeSecondOfFour);
        }

        m_registry->renumberDesktops(removeSecondOfFour, rules);

        QVERIFY(m_registry->hasSessionAssignment(Screen, 2, QString()));
        QCOMPARE(m_registry->layoutForScreen(Screen, 2, QString()), m_second);
        QCOMPARE(m_registry->exactContextEntry(Screen, 2, QString()).snappingLayout, idOf(m_first));
        QVERIFY(m_registry->exactContextEntry(Screen, 3, QString()).snappingLayout.isEmpty());
    }

    /// With no map the session layer stays, and the rules are still written
    /// as the registry's own write.
    void renumberDesktops_withoutAMap_keepsTheSessionLayer()
    {
        m_registry->assignLayout(Screen, 3, QString(), m_first);
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(Screen, 3, QString(), m_second);
        }
        QList<PhosphorRules::Rule> rules = m_store->ruleSet().rules();
        for (PhosphorRules::Rule& rule : rules) {
            rule.match = renumberedLeaves(rule.match, removeSecondOfFour);
        }

        m_registry->renumberDesktops({}, rules);

        QVERIFY(m_registry->hasSessionAssignment(Screen, 3, QString()));
        QCOMPARE(m_registry->exactContextEntry(Screen, 2, QString()).snappingLayout, idOf(m_first));
    }

    /// The desktops that a layout is allowed on follow their desktops. The
    /// entry of a removed desktop goes, and a layout that loses every entry
    /// is allowed on every desktop again. The changed layouts are saved, and
    /// one layoutsChanged announces them.
    void renumberAllowedDesktops_followsTheDesktops()
    {
        m_first->setAllowedDesktops({1, 3, 4});
        m_second->setAllowedDesktops({2});
        Layout* untouched = addLayout(QStringLiteral("Third"));
        untouched->setAllowedDesktops({1});
        QSignalSpy layoutsChanged(m_registry.get(), &LayoutRegistry::layoutsChanged);

        QCOMPARE(m_registry->renumberAllowedDesktops(removeSecondOfFour), 2);

        QCOMPARE(m_first->allowedDesktops(), (QList<int>{1, 2, 3}));
        QVERIFY(m_second->allowedDesktops().isEmpty());
        QCOMPARE(untouched->allowedDesktops(), QList<int>{1});
        QCOMPARE(layoutsChanged.count(), 1);
        QVERIFY(!m_first->isDirty());
        QVERIFY(!m_second->isDirty());
    }

    /// A layout that the predicate leaves out keeps its list, and a renumber
    /// that changes no list announces nothing.
    void renumberAllowedDesktops_appliesOnlyWherePicked()
    {
        m_first->setAllowedDesktops({3});
        QSignalSpy layoutsChanged(m_registry.get(), &LayoutRegistry::layoutsChanged);

        QCOMPARE(m_registry->renumberAllowedDesktops(removeSecondOfFour,
                                                     [this](const Layout& layout) {
                                                         return &layout != m_first;
                                                     }),
                 0);

        QCOMPARE(m_first->allowedDesktops(), QList<int>{3});
        QCOMPARE(layoutsChanged.count(), 0);
    }

    /// The list helper: a list that no entry of moves comes back as it is,
    /// duplicates included, so the registry saves nothing for it. A moved
    /// list loses its duplicates, an entry below 1 and the entry of a
    /// removed desktop. A list with no desktop left allows every desktop.
    void renumberAllowedDesktopList_changesOnlyWhatMoves()
    {
        using PhosphorZones::LayoutUtils::renumberAllowedDesktopList;
        QCOMPARE(renumberAllowedDesktopList({1, 1}, removeSecondOfFour), (QList<int>{1, 1}));
        QCOMPARE(renumberAllowedDesktopList({3, 3, 2, 0}, removeSecondOfFour), QList<int>{2});
        QCOMPARE(renumberAllowedDesktopList({0, 2}, removeSecondOfFour), QList<int>());
        QCOMPARE(renumberAllowedDesktopList({2}, removeSecondOfFour), QList<int>());
        QCOMPARE(renumberAllowedDesktopList({3}, {}), QList<int>{3});
    }

    void savedWrite_replacesCoveringSessionSwitch()
    {
        m_registry->cycleToNextLayout(Screen);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);

        // An identical re-save of the stored assignment still brings it back.
        AssignmentEntry entry;
        entry.mode = AssignmentEntry::Snapping;
        entry.snappingLayout = idOf(m_first);
        m_registry->setAssignmentEntryDirect(Screen, Desktop, QString(), entry);

        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_first);
    }

    void savedWrite_narrowerTupleReplacesWiderSessionSwitch()
    {
        m_registry->cycleToNextLayout(Screen); // session entry at (screen, desktop, "")
        AssignmentEntry entry;
        entry.mode = AssignmentEntry::Snapping;
        entry.snappingLayout = idOf(m_first);
        m_registry->setAssignmentEntryDirect(Screen, Desktop, Activity, entry);

        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, Activity), m_first);
    }

    void savedClear_dropsSessionSwitch()
    {
        m_registry->cycleToNextLayout(Screen);
        m_registry->clearAssignment(Screen, Desktop, QString());

        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QVERIFY(!m_registry->hasExplicitAssignment(Screen, Desktop, QString()));
    }

    void savedWrite_announcesEachSwitchThatEnds_data()
    {
        QTest::addColumn<QString>("write");
        QTest::newRow("assign") << QStringLiteral("assign");
        QTest::newRow("clear") << QStringLiteral("clear");
        QTest::newRow("clear with no saved assignment") << QStringLiteral("clear2");
        QTest::newRow("batch") << QStringLiteral("batch");
        QTest::newRow("combined batch") << QStringLiteral("combined");
    }

    /// A saved assignment of one desktop ends a session switch of the whole
    /// monitor. The other desktops show another layout then too, so the
    /// registry also announces the monitor, after the change.
    void savedWrite_announcesEachSwitchThatEnds()
    {
        QFETCH(QString, write);
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayoutById(Screen, 0, QString(), idOf(m_second));
        }
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);

        const QSignalSpy outside(m_registry.get(), &LayoutRegistry::outsideRuleEdit);
        QList<int> desktops;
        connect(m_registry.get(), &LayoutRegistry::layoutAssigned, this,
                [this, &desktops](const QString& screenId, int desktop, Layout*) {
                    QCOMPARE(screenId, Screen);
                    QCOMPARE(m_registry->sessionAssignmentCount(), 0);
                    desktops.append(desktop);
                });
        const auto stopListening = qScopeGuard([this]() {
            m_registry->disconnect(this);
        });
        int written = Desktop;
        if (write == QLatin1String("assign")) {
            m_registry->assignLayoutById(Screen, Desktop, QString(), idOf(m_first));
        } else if (write == QLatin1String("clear")) {
            m_registry->clearAssignment(Screen, Desktop, QString());
        } else if (write == QLatin1String("clear2")) {
            written = Desktop + 1;
            m_registry->clearAssignment(Screen, written, QString());
        } else if (write == QLatin1String("batch")) {
            m_registry->setAllDesktopAssignments({{qMakePair(Screen, Desktop), idOf(m_first)}});
        } else {
            m_registry->setAllCombinedAssignments(
                {{PhosphorZones::CombinedAssignmentKey{Screen, Desktop, Activity}, idOf(m_first)}});
        }
        std::sort(desktops.begin(), desktops.end());
        QCOMPARE(desktops, (QList<int>{0, written}));
        QCOMPARE(outside.count(), 0);
    }

    void batchWithoutTheAssignment_endsTheSwitch_data()
    {
        QTest::addColumn<bool>("combined");
        QTest::newRow("desktops") << false;
        QTest::newRow("combined") << true;
    }

    /// A batch that leaves a saved assignment out clears it, and the session
    /// switch that covers it.
    void batchWithoutTheAssignment_endsTheSwitch()
    {
        QFETCH(bool, combined);
        const QString other = QStringLiteral("Other:Monitor:1");
        m_registry->assignLayoutById(Screen, Desktop, combined ? Activity : QString(), idOf(m_first));
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayoutById(Screen, 0, QString(), idOf(m_second));
            m_registry->assignLayoutById(other, 0, QString(), idOf(m_second));
        }
        QCOMPARE(m_registry->sessionAssignmentCount(), 2);
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        const QString third = QStringLiteral("Third:Monitor:1");
        if (combined) {
            m_registry->setAllCombinedAssignments(
                {{PhosphorZones::CombinedAssignmentKey{third, Desktop, Activity}, idOf(m_first)}});
        } else {
            m_registry->setAllDesktopAssignments({{qMakePair(third, Desktop), idOf(m_first)}});
        }
        QVERIFY(!m_registry->hasSessionAssignment(Screen, 0, QString()));
        QVERIFY(m_registry->hasSessionAssignment(other, 0, QString()));
        QVERIFY(std::any_of(assigned.cbegin(), assigned.cend(), [](const QList<QVariant>& arguments) {
            return arguments.at(0).toString() == Screen && arguments.at(1).toInt() == 0;
        }));
    }

    /// The switch and the saved assignment are for the same desktop: one
    /// announcement.
    void savedActivityAssignment_announcesItsDesktopOnce()
    {
        m_registry->cycleToNextLayout(Screen);
        QVERIFY(m_registry->hasSessionAssignment(Screen, Desktop, QString()));
        QSignalSpy assigned(m_registry.get(), &LayoutRegistry::layoutAssigned);
        m_registry->assignLayoutById(Screen, Desktop, Activity, idOf(m_first));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(assigned.count(), 1);
        QCOMPARE(assigned.at(0).at(1).toInt(), Desktop);
    }

    void sessionSwitch_keepsSavedActivityAssignment()
    {
        // The quick-slot path writes the desktop with any activity and, in
        // Remember mode, deletes the saved rule of the current activity. A
        // session switch must leave that saved rule alone and still win.
        m_registry->assignLayout(Screen, Desktop, Activity, m_first);
        m_registry->setCurrentActivity(Activity);
        m_registry->setQuickLayoutSlot(AssignmentEntry::Snapping, 2, idOf(m_second));
        m_registry->applyQuickLayout(AssignmentEntry::Snapping, 2, Screen);

        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, Activity), m_second);
        QVERIFY(m_registry->hasExplicitAssignment(Screen, Desktop, Activity));
        QCOMPARE(savedLayoutAfterRestart(Activity), idOf(m_first));
    }

    void sessionSwitch_storesNoActivityShadowOfItsOwn()
    {
        // A session switch on the current activity, then a quick slot that
        // writes the wider tuple: the narrower session entry is removed so
        // the newer switch is the one in force.
        m_registry->setCurrentActivity(Activity);
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayout(Screen, Desktop, Activity, m_second);
        }
        m_registry->setQuickLayoutSlot(AssignmentEntry::Snapping, 1, idOf(m_first));
        m_registry->applyQuickLayout(AssignmentEntry::Snapping, 1, Screen);

        QVERIFY(!m_registry->hasSessionAssignment(Screen, Desktop, Activity));
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, Activity), m_first);
    }

    void sessionTemplate_appliesWithoutSaving()
    {
        const QString templateId = QUuid::createUuid().toString();
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignScrollingTemplate(Screen, Desktop, QString(), templateId);
        }
        QCOMPARE(m_registry->modeForScreen(Screen, Desktop, QString()), AssignmentEntry::Scrolling);
        QCOMPARE(m_registry->scrollingTemplateLayoutForScreen(Screen, Desktop, QString()), templateId);
        const AssignmentEntry saved = m_registry->exactContextEntry(Screen, Desktop, QString());
        QCOMPARE(saved.mode, AssignmentEntry::Snapping);
        QVERIFY(saved.scrollingTemplateLayout.isEmpty());
    }

    void deletedLayout_dropsSessionSwitch()
    {
        m_registry->cycleToNextLayout(Screen);
        QVERIFY(m_registry->purgeLayoutIdFromAssignments(idOf(m_second)));

        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_first);
    }

    void directEntryInScope_isSessionOnly()
    {
        // The mode toggle seeds from assignmentWriteSeed and writes through
        // setAssignmentEntryDirect inside a layout switch.
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            AssignmentEntry entry = m_registry->assignmentWriteSeed(Screen, Desktop, QString());
            QCOMPARE(entry.snappingLayout, idOf(m_first));
            entry.mode = AssignmentEntry::Autotile;
            entry.tilingAlgorithm = QStringLiteral("columns");
            m_registry->setAssignmentEntryDirect(Screen, Desktop, QString(), entry);
        }
        QCOMPARE(m_registry->modeForScreen(Screen, Desktop, QString()), AssignmentEntry::Autotile);
        QCOMPARE(m_registry->exactContextEntry(Screen, Desktop, QString()).mode, AssignmentEntry::Snapping);
        {
            // The next toggle starts from the session entry, not the saved one.
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            QCOMPARE(m_registry->assignmentWriteSeed(Screen, Desktop, QString()).mode, AssignmentEntry::Autotile);
        }
        // Outside a layout switch the seed is the saved entry.
        QCOMPARE(m_registry->assignmentWriteSeed(Screen, Desktop, QString()).mode, AssignmentEntry::Snapping);
        QCOMPARE(savedLayoutAfterRestart(), idOf(m_first));
    }

    void outsideRuleEdit_dropsCoveredSessionSwitch()
    {
        m_registry->cycleToNextLayout(Screen);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);

        // Another process (the settings app's rules editor) saves an
        // assignment rule for the same tuple, and this store reloads it.
        {
            PhosphorRules::RuleStore other(rulesPath());
            LayoutRegistry writer(&other, QStringLiteral("phosphor-zones-test/layouts"));
            AssignmentEntry entry;
            entry.mode = AssignmentEntry::Snapping;
            entry.snappingLayout = idOf(m_first);
            entry.tilingAlgorithm = QStringLiteral("columns");
            writer.setAssignmentEntryDirect(Screen, Desktop, QString(), entry);
        }
        // The edit first, then the end of the switch.
        QStringList order;
        connect(m_registry.get(), &LayoutRegistry::outsideRuleEdit, m_registry.get(), [this, &order]() {
            QCOMPARE(m_registry->sessionAssignmentCount(), 0);
            order.append(QStringLiteral("edit"));
        });
        connect(m_registry.get(), &LayoutRegistry::layoutAssigned, m_registry.get(), [&order]() {
            order.append(QStringLiteral("assigned"));
        });
        m_store->load();

        QCOMPARE(order, QStringList({QStringLiteral("edit"), QStringLiteral("assigned")}));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_first);
    }

    void outsideRuleEditOfAnotherScreen_keepsSessionSwitch()
    {
        m_registry->cycleToNextLayout(Screen);
        {
            PhosphorRules::RuleStore other(rulesPath());
            LayoutRegistry writer(&other, QStringLiteral("phosphor-zones-test/layouts"));
            writer.assignLayoutById(QStringLiteral("screen-b"), Desktop, QString(), idOf(m_first));
        }
        m_store->load();

        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);
    }

    /// The signal names the context of each changed rule that places windows, also of one that turns off a mode. A rule
    /// of another activity changes nothing now.
    void outsideRuleEdit_namesTheContexts()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        using Contexts = QSet<QPair<QString, int>>;
        m_registry->setCurrentActivity(QStringLiteral("work"));
        QList<Contexts> edits;
        connect(m_registry.get(), &LayoutRegistry::outsideRuleEdit, m_registry.get(),
                [&edits](const Contexts& contexts) {
                    edits.append(contexts);
                });
        const auto off = [](const QString& screenId, int desktop, const QString& activity) {
            return Bridge::makeDisableRule(QStringLiteral("Off"), screenId, desktop, activity,
                                           QStringLiteral("snapping"), 1000);
        };

        QVERIFY(m_store->addRule(off(Screen, 2, QString())));
        QVERIFY(m_store->addRule(off(Screen, 3, QStringLiteral("work"))));
        QVERIFY(m_store->addRule(off(Screen, 4, QStringLiteral("home"))));
        QVERIFY(m_store->addRule(off(QString(), 5, QString())));
        QVERIFY(m_store->removeRule(off(Screen, 2, QString()).id));
        // A rule that is off changes nothing.
        PhosphorRules::Rule unused = off(Screen, 6, QString());
        unused.enabled = false;
        QVERIFY(m_store->addRule(unused));
        QCOMPARE(edits, (QList<Contexts>{{{Screen, 2}}, {{Screen, 3}}, {}, {{QString(), 5}}, {{Screen, 2}}, {}}));
    }

    /// The first of two rules with one priority wins, so a new order can change each context.
    void outsideRuleEdit_tellsAboutANewOrder()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        const auto tiles = [](int desktop, const QString& algorithm) {
            return Bridge::makeAssignmentRule(QStringLiteral("Tiles"), Screen, desktop, QString(),
                                              QStringLiteral("autotile"), QString(), algorithm, 1000, QString());
        };
        const PhosphorRules::Rule all = tiles(0, QStringLiteral("columns"));
        const PhosphorRules::Rule one = tiles(2, QStringLiteral("bsp"));
        QVERIFY(m_store->setAllRules({all, one}));
        const QString before = m_registry->assignmentIdForScreen(Screen, 2, QString());

        QSet<QPair<QString, int>> contexts;
        connect(m_registry.get(), &LayoutRegistry::outsideRuleEdit, m_registry.get(),
                [&contexts](const QSet<QPair<QString, int>>& edited) {
                    contexts = edited;
                });
        QVERIFY(m_store->setAllRules({one, all}));
        QVERIFY(m_registry->assignmentIdForScreen(Screen, 2, QString()) != before);
        QCOMPARE(contexts, (QSet<QPair<QString, int>>{{QString(), 0}}));

        // The place of a rule that is off has no effect.
        PhosphorRules::Rule off = one;
        off.enabled = false;
        QVERIFY(m_store->setAllRules({all, off}));
        contexts = {{Screen, 99}};
        QVERIFY(m_store->setAllRules({off, all}));
        QVERIFY2(contexts.isEmpty(), "a move of a rule that is off changes no context");
    }

    /// An edit that makes another rule of an assignment removes the assignment, so the session switch ends too.
    void outsideRuleEditWithoutTheAssignment_dropsSessionSwitch()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        PhosphorRules::Rule rule =
            Bridge::makeAssignmentRule(QStringLiteral("Tiles"), Screen, Desktop, QString(), QStringLiteral("autotile"),
                                       QString(), QStringLiteral("bsp"), 1000, QString());
        // The context has the saved assignment of the setup already.
        rule.id = QUuid::createUuid();
        QVERIFY(m_store->addRule(rule));
        m_registry->cycleToNextLayout(Screen);
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);

        rule.actions =
            Bridge::makeDisableRule(QStringLiteral("Off"), Screen, Desktop, QString(), QStringLiteral("snapping"), 1000)
                .actions;
        QVERIFY(m_store->updateRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
    }

    /// A rule that goes to another desktop removes the assignment of the desktop that it had.
    void outsideRuleEditThatMovesTheAssignment_dropsSessionSwitch()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        PhosphorRules::Rule rule =
            Bridge::makeAssignmentRule(QStringLiteral("Tiles"), Screen, Desktop, QString(), QStringLiteral("autotile"),
                                       QString(), QStringLiteral("bsp"), 1000, QString());
        rule.id = QUuid::createUuid();
        QVERIFY(m_store->addRule(rule));
        m_registry->cycleToNextLayout(Screen);
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);

        rule.match = Bridge::makeContextMatch(Screen, Desktop + 1, QString());
        QVERIFY(m_store->updateRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
    }

    /// A rule that is off assigns nothing, so only the edit that turns it on or off ends the session switch.
    void outsideRuleEditOfARuleThatIsOff_keepsSessionSwitch()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        PhosphorRules::Rule rule =
            Bridge::makeAssignmentRule(QStringLiteral("Tiles"), Screen, Desktop, QString(), QStringLiteral("autotile"),
                                       QString(), QStringLiteral("bsp"), 1000, QString());
        rule.id = QUuid::createUuid();
        rule.enabled = false;
        m_registry->cycleToNextLayout(Screen);
        QVERIFY(m_store->addRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        rule.match = Bridge::makeContextMatch(Screen, Desktop + 1, QString());
        QVERIFY(m_store->updateRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        QVERIFY(m_store->removeRule(rule.id));
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);

        rule.match = Bridge::makeContextMatch(Screen, Desktop, QString());
        rule.enabled = true;
        QVERIFY(m_store->addRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        m_registry->cycleToNextLayout(Screen);
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        rule.enabled = false;
        QVERIFY(m_store->updateRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
    }

    /// A session switch of all desktops ends with a rule for one of them, so the signal names all desktops too.
    void outsideRuleEdit_namesTheSessionSwitchThatEnds()
    {
        using Contexts = QSet<QPair<QString, int>>;
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayoutById(Screen, 0, QString(), idOf(m_second));
        }
        QVERIFY(m_registry->hasSessionAssignment(Screen, 0, QString()));
        Contexts contexts;
        connect(m_registry.get(), &LayoutRegistry::outsideRuleEdit, m_registry.get(),
                [&contexts](const Contexts& edited) {
                    contexts = edited;
                });
        QVERIFY(m_store->addRule(PhosphorEngineRules::ContextRuleBridge::makeAssignmentRule(
            QStringLiteral("Tiles"), Screen, Desktop + 1, QString(), QStringLiteral("autotile"), QString(),
            QStringLiteral("bsp"), 1000, QString())));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        QCOMPARE(contexts, (Contexts{{Screen, 0}, {Screen, Desktop + 1}}));
    }

    /// The settings write the rules that turn off a mode again at the end of the list. Their order has no effect.
    void outsideRuleEdit_ignoresTheOrderOfDisableRules()
    {
        namespace Bridge = PhosphorEngineRules::ContextRuleBridge;
        using Contexts = QSet<QPair<QString, int>>;
        const auto off = [](int desktop) {
            return Bridge::makeDisableRule(QStringLiteral("Off"), Screen, desktop, QString(),
                                           QStringLiteral("snapping"), 1000);
        };
        const PhosphorRules::Rule tiles =
            Bridge::makeAssignmentRule(QStringLiteral("Tiles"), Screen, 5, QString(), QStringLiteral("autotile"),
                                       QString(), QStringLiteral("bsp"), 1000, QString());
        QVERIFY(m_store->setAllRules({off(2), tiles}));
        Contexts contexts;
        connect(m_registry.get(), &LayoutRegistry::outsideRuleEdit, m_registry.get(),
                [&contexts](const Contexts& edited) {
                    contexts = edited;
                });
        QVERIFY(m_store->setAllRules({tiles, off(2), off(3)}));
        QCOMPARE(contexts, (Contexts{{Screen, 3}}));
    }

    /// The deletion of a layout reads a repaired rule file. Its rules are the edit of another program.
    void rulesOfARepairedFile_areAnnounced()
    {
        QFile file(rulesPath());
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write("{ broken user edit") > 0);
        file.close();
        m_store->load();
        QVERIFY(m_store->loadFailed());
        QVERIFY(file.remove());
        {
            PhosphorRules::RuleStore other(rulesPath());
            QVERIFY(other.addRule(PhosphorEngineRules::ContextRuleBridge::makeDisableRule(
                QStringLiteral("Off"), Screen, 4, QString(), QStringLiteral("snapping"), 1000)));
        }
        QSet<QPair<QString, int>> contexts;
        connect(m_registry.get(), &LayoutRegistry::outsideRuleEdit, m_registry.get(),
                [&contexts](const QSet<QPair<QString, int>>& edited) {
                    contexts.unite(edited);
                });
        m_registry->purgeLayoutIdFromAssignments(idOf(m_second));
        QVERIFY(contexts.contains(qMakePair(Screen, 4)));
    }

    void ownRuleRewrite_keepsSessionSwitch()
    {
        // Deleting the saved layout rewrites the saved rule of the tuple. That
        // is the registry's own write, so the session switch to another
        // layout stays.
        m_registry->cycleToNextLayout(Screen);
        QVERIFY(m_registry->purgeLayoutIdFromAssignments(idOf(m_first)));

        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        QCOMPARE(m_registry->layoutForScreen(Screen, Desktop, QString()), m_second);
    }

    void autotileDisable_flipsSessionSwitch()
    {
        {
            const LayoutRegistry::LayoutSwitchScope layoutSwitch(m_registry.get());
            m_registry->assignLayoutById(Screen, Desktop, QString(), QStringLiteral("autotile:columns"));
        }
        QCOMPARE(m_registry->modeForScreen(Screen, Desktop, QString()), AssignmentEntry::Autotile);
        m_registry->clearAutotileAssignments();
        QCOMPARE(m_registry->modeForScreen(Screen, Desktop, QString()), AssignmentEntry::Snapping);
        QCOMPARE(m_registry->restoreAutotileAssignments(), 0);
        QCOMPARE(m_registry->modeForScreen(Screen, Desktop, QString()), AssignmentEntry::Autotile);
    }
};

QTEST_GUILESS_MAIN(TestLayoutRegistrySession)
#include "test_layoutregistry_session.moc"
