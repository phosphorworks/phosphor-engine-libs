// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The session layer of LayoutRegistry: a layout switch made while the
// session-only provider is on applies at once, is never written to the rule
// store, and gives way to a saved assignment. Also what a save of a layout
// keeps in layout-settings.json.

#include <PhosphorEngineRules/ContextRuleBridge.h>
#include <PhosphorZones/AssignmentEntry.h>
#include <PhosphorZones/Layout.h>
#include <PhosphorZones/LayoutRegistry.h>
#include <PhosphorZones/LayoutSettingsStore.h>
#include <PhosphorZones/LayoutUtils.h>
#include <PhosphorZones/Zone.h>
#include <PhosphorZones/ZoneJsonKeys.h>

#include <PhosphorRules/RuleStore.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRectF>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUuid>

#include <functional>
#include <memory>

using PhosphorZones::AssignmentEntry;
using PhosphorZones::Layout;
using PhosphorZones::LayoutRegistry;
using PhosphorZones::LayoutSettingsStore;

namespace {

const QString Screen = QStringLiteral("screen-a");
const QString Activity = QStringLiteral("activity-a");
constexpr int Desktop = 1;

bool writeJson(const QString& path, const QJsonObject& root)
{
    QFile file(path);
    const QByteArray bytes = QJsonDocument(root).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

} // namespace

class TestLayoutRegistrySession : public QObject
{
    Q_OBJECT

private:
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
        m_store->load();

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
        rule.name = QStringLiteral("Tiles, off");
        QVERIFY(m_store->updateRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        QVERIFY(m_store->removeRule(rule.id));
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);

        rule.enabled = true;
        QVERIFY(m_store->addRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
        m_registry->cycleToNextLayout(Screen);
        QCOMPARE(m_registry->sessionAssignmentCount(), 1);
        rule.enabled = false;
        QVERIFY(m_store->updateRule(rule));
        QCOMPARE(m_registry->sessionAssignmentCount(), 0);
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

    /// The host can keep an entry of an older version there until its migration takes it.
    void layoutSettings_saveKeepsTheKeysOfTheHost()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        auto* layout = new Layout(QStringLiteral("Alpha"));
        auto* zone = new PhosphorZones::Zone();
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        layout->setHiddenFromSelector(true);
        const QUuid id = layout->id();
        const QString hostKey = QStringLiteral("oldKey");
        const QJsonObject hostValue{{QStringLiteral("a"), 1}};
        const bool written =
            writeJson(settingsPath,
                      QJsonObject{{QStringLiteral("_version"), 1}, {id.toString(), QJsonObject{{hostKey, hostValue}}}});

        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-zones-test/layouts"));
        registry.setLayoutDirectory(tempDir.filePath(QStringLiteral("layouts")));
        registry.loadLayouts();
        registry.addLayout(layout);
        QVERIFY(written);
        LayoutSettingsStore added;
        QVERIFY(added.loadFromFile(settingsPath));
        QVERIFY(added.settingsFor(id.toString()).contains(PhosphorZones::ZoneJsonKeys::HiddenFromSelector));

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

    /// The settings of the other layouts are only in the file, and the user can still repair it.
    void layoutSettings_saveKeepsACopyOfAFaultyFile_data()
    {
        QTest::addColumn<QByteArray>("faulty");
        QTest::addColumn<bool>("canCopy");
        const QByteArray noComma = R"({"_version": 1 "a comma is missing": {}})";
        QTest::newRow("a comma is missing") << noComma << true;
        QTest::newRow("a wrong entry") << QByteArray(R"({"_version": 1, "autotile:grid": 5})") << true;
        QTest::newRow("an entry without a name") << QByteArray(R"({"_version": 1, "": {"a": 1}})") << true;
        QTest::newRow("no copy, so no save") << noComma << false;
    }

    void layoutSettings_saveKeepsACopyOfAFaultyFile()
    {
        QFETCH(QByteArray, faulty);
        QFETCH(bool, canCopy);
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString settingsPath = tempDir.filePath(QStringLiteral("layout-settings.json"));
        const QString copyPath = settingsPath + QStringLiteral(".corrupt.bak");
        const auto write = [](const QString& path, const QByteArray& bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        const auto read = [](const QString& path) {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QVERIFY(write(settingsPath, faulty));
        if (!canCopy) {
            // Each name for a copy is taken.
            QVERIFY(write(copyPath, "1"));
            for (int n = 2; n < 100; ++n) {
                QVERIFY(write(copyPath + QLatin1Char('.') + QString::number(n), "1"));
            }
        }

        PhosphorRules::RuleStore ruleStore(tempDir.filePath(QStringLiteral("rules.json")));
        LayoutRegistry registry(&ruleStore, QStringLiteral("phosphor-zones-test/layouts"));
        registry.setLayoutDirectory(tempDir.filePath(QStringLiteral("layouts")));
        registry.loadLayouts();
        const QString algorithm = QStringLiteral("columns");
        registry.saveAutotileOverrides(algorithm, QJsonObject{{QStringLiteral("a"), 1}});
        QCOMPARE(read(copyPath), canCopy ? faulty : QByteArray("1"));
        QCOMPARE(read(settingsPath) == faulty, !canCopy);

        // The same for the save of a layout.
        QVERIFY(write(settingsPath, faulty));
        auto* layout = new Layout(QStringLiteral("Alpha"));
        auto* zone = new PhosphorZones::Zone();
        zone->setRelativeGeometry(QRectF(0, 0, 1, 1));
        layout->addZone(zone);
        registry.addLayout(layout);
        QCOMPARE(layout->isDirty(), !canCopy);
        QCOMPARE(read(settingsPath) == faulty, !canCopy);
        // The copy of the same content is enough, and a good file needs none.
        layout->setZonePadding(12);
        QCOMPARE(QFile::exists(copyPath + QStringLiteral(".2")), !canCopy);
    }
};

QTEST_GUILESS_MAIN(TestLayoutRegistrySession)
#include "test_layoutregistry_session.moc"
