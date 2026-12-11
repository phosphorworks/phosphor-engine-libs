// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_workspaces_config_pages.cpp
 * @brief The Workspaces pages (Behavior, Named Workspaces, Quick Shortcuts)
 *        and their `workspaces` part, NamedWorkspaces.
 *
 * The cases pin that each page owns the same keys as the hand-written
 * manifest that its data replaced, that the Behavior rows write through the
 * page, and that NamedWorkspaces owns whether the feature runs and gives the
 * named list and the name rule. SettingsSession keeps the dirty mark, Reset and
 * Discard of these pages (ConfigPage::isDirty is always false).
 */

#include "placementsettingsnamespace.h"

#include <QFile>
#include <QJSEngine>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTest>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/TestHost.h"
#include "helpers/IsolatedConfigGuard.h"
#include "pages/configpage.h"
#include "pages/namedworkspaces.h"
#include "pages/pagedata.h"
#include "pages/settingsvaluesource.h"
#include "qmlsource.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

namespace {

using KeySet = QSet<std::pair<QString, QString>>;

KeySet keySet(const QList<PhosphorControl::ConfigEntry>& entries)
{
    KeySet out;
    for (const PhosphorControl::ConfigEntry& entry : entries) {
        out.insert({entry.group, entry.key});
    }
    return out;
}

QVariantMap entry(const QString& id, const QString& name)
{
    return {{ConfigDefaults::namedEntryIdField(), id}, {ConfigDefaults::namedEntryNameField(), name}};
}

const QString kId1 = QStringLiteral("{11111111-1111-1111-1111-111111111111}");
const QString kId2 = QStringLiteral("{22222222-2222-2222-2222-222222222222}");

} // namespace

QString readQml(const QString& name)
{
    return PlacementTest::readModuleFile(QStringLiteral("qml/pages/workspaces/") + name);
}

class TestWorkspacesConfigPages : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// Each page owns the keys that its manifest listed by hand before the
    /// page became data, and no key is listed twice.
    void data_ownsTheSameKeys()
    {
        using CD = ConfigDefaults;
        const QString behavior = CD::workspacesBehaviorGroup();
        const KeySet behaviorKeys{
            {behavior, CD::enabledKey()},
            {behavior, CD::snapBackOsdHintKey()},
            {behavior, CD::fullscreenOwnWorkspaceKey()},
            {behavior, CD::maximizedOwnWorkspaceKey()},
            {behavior, CD::borderlessOwnWorkspaceKey()},
        };
        QCOMPARE(keySet(workspacesBehaviorPageEntries()), behaviorKeys);
        QCOMPARE(workspacesBehaviorPageEntries().size(), behaviorKeys.size());

        QCOMPARE(keySet(workspacesNamedPageEntries()), (KeySet{{CD::workspacesNamedGroup(), CD::entriesKey()}}));
        QCOMPARE(workspacesNamedPageEntries().size(), 1);

        const QString chords = CD::shortcutsGlobalGroup();
        KeySet shortcutKeys{
            {chords, CD::workspaceFocusUpKey()},           {chords, CD::workspaceFocusDownKey()},
            {chords, CD::workspaceMoveWindowUpKey()},      {chords, CD::workspaceMoveWindowDownKey()},
            {chords, CD::workspaceMoveColumnUpKey()},      {chords, CD::workspaceMoveColumnDownKey()},
            {chords, CD::workspaceReorderUpKey()},         {chords, CD::workspaceReorderDownKey()},
            {chords, CD::workspaceMoveToMonitorLeftKey()}, {chords, CD::workspaceMoveToMonitorRightKey()},
        };
        for (int slot = 1; slot <= CD::WorkspaceSlotCount; ++slot) {
            shortcutKeys.insert({chords, CD::workspaceFocusSlotKey(slot)});
            shortcutKeys.insert({chords, CD::workspaceMoveSlotKey(slot)});
            shortcutKeys.insert({CD::workspacesSlotsGroup(), CD::workspaceSlotTargetIdKey(slot)});
            shortcutKeys.insert({CD::workspacesSlotsGroup(), CD::workspaceSlotTargetKey(slot)});
        }
        QCOMPARE(keySet(workspacesShortcutsPageEntries()), shortcutKeys);
        QCOMPARE(workspacesShortcutsPageEntries().size(), shortcutKeys.size());
    }

    /// Every key of the data is a key of the schema, so the page can read
    /// it.
    void data_keysAreInTheSchema()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        for (const auto* entries :
             {&workspacesBehaviorPageEntries(), &workspacesNamedPageEntries(), &workspacesShortcutsPageEntries()}) {
            for (const PhosphorControl::ConfigEntry& e : *entries) {
                QVERIFY2(settings.schema().findKey(e.group, e.key), qPrintable(e.group + QLatin1Char('/') + e.key));
            }
        }
    }

    /// A Behavior switch writes its key through the page.
    void behavior_switchWritesThroughThePage()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        SettingsValueSource source(settings);
        ConfigPage page(QStringLiteral("workspaces-behavior"), source, workspacesBehaviorPageEntries());
        const bool before = settings.workspacesMaximizedOwnWorkspace();

        QJSEngine engine;
        QJSEngine::setObjectOwnership(&page, QJSEngine::CppOwnership);
        engine.globalObject().setProperty(QStringLiteral("page"), engine.newQObject(&page));
        engine.evaluate(QStringLiteral("page.values.workspacesMaximizedOwnWorkspace = %1")
                            .arg(before ? QStringLiteral("false") : QStringLiteral("true")));

        QCOMPARE(settings.workspacesMaximizedOwnWorkspace(), !before);
    }

    /// The named list leaves out an entry with no name and keeps the id and
    /// name of the others, in order.
    void part_namedListsTheDeclaredEntries()
    {
        const QVariantList stored{entry(kId1, QStringLiteral("Mail")), entry(QString(), QString()),
                                  entry(QString(), QStringLiteral("Chat"))};
        IsolatedConfigGuard guard;
        Settings settings;
        settings.setWorkspacesNamedEntries(stored);
        NamedWorkspaces part(settings, {}, 20);
        const QVariantList named = part.named();
        QCOMPARE(named.size(), 2);
        QCOMPARE(named.at(0).toMap(), entry(kId1, QStringLiteral("Mail")));
        QCOMPARE(named.at(1).toMap(), entry(QString(), QStringLiteral("Chat")));

        QCOMPARE(part.name(kId1), QStringLiteral("Mail"));
        QCOMPARE(part.name(kId2), QString());
        QCOMPARE(part.name(QString()), QString());
    }

    /// withEntryIds keeps an id and gives a new one only to an entry without
    /// one.
    void part_withEntryIdsKeepsIds()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        NamedWorkspaces part(settings, {}, 20);
        const QVariantList out =
            part.withEntryIds({entry(kId1, QStringLiteral("Mail")), entry(QString(), QStringLiteral("Chat"))});
        QCOMPARE(out.size(), 2);
        QCOMPARE(out.at(0).toMap().value(ConfigDefaults::namedEntryIdField()).toString(), kId1);
        const QString minted = out.at(1).toMap().value(ConfigDefaults::namedEntryIdField()).toString();
        QVERIFY(!canonicalWorkspaceEntryId(minted).isEmpty());
        QVERIFY(!canonicalWorkspaceEntryId(part.newEntryId()).isEmpty());
    }

    /// The shortcut key uses the id, or the name while the entry has no id.
    void part_shortcutKey()
    {
        const QString field = ConfigDefaults::namedEntryFocusShortcutField();
        QCOMPARE(namedEntryShortcutKey(entry(kId1, QStringLiteral("Mail")), field),
                 QStringLiteral("entry:%1:%2").arg(kId1, field));
        QCOMPARE(namedEntryShortcutKey(entry(QString(), QStringLiteral(" Chat ")), field),
                 QStringLiteral("entry:Chat:%1").arg(field));
    }

    /// The name rule, the constants and the field names.
    void part_rulesAndConstants()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        NamedWorkspaces part(
            settings,
            [] {
                return true;
            },
            20);
        QVERIFY(part.atCap());
        QCOMPARE(part.desktopCap(), 20);
        QCOMPARE(part.slotCount(), ConfigDefaults::WorkspaceSlotCount);
        QCOMPARE(part.nameMaxLength(), ConfigDefaults::WorkspaceNameMaxLength);
        QCOMPARE(part.entryMaxCount(), ConfigDefaults::WorkspaceNamedEntryMaxCount);
        QCOMPARE(part.fields().value(QStringLiteral("id")).toString(), ConfigDefaults::namedEntryIdField());
        QCOMPARE(part.fields().size(), 6);

        const QVariantMap accepted = part.checkName(QStringLiteral("  Mail  "));
        QVERIFY(accepted.value(QStringLiteral("accepted")).toBool());
        QCOMPARE(accepted.value(QStringLiteral("verdict")).toString(), QStringLiteral("accepted"));
        QCOMPARE(accepted.value(QStringLiteral("name")).toString(), QStringLiteral("Mail"));
        QCOMPARE(part.checkName(QStringLiteral("   ")).value(QStringLiteral("verdict")).toString(),
                 QStringLiteral("empty"));
        QCOMPARE(part.checkName(QString(ConfigDefaults::WorkspaceNameMaxLength + 1, QLatin1Char('a')))
                     .value(QStringLiteral("verdict"))
                     .toString(),
                 QStringLiteral("tooLong"));
    }

    /// The feature runs when the host has it, the feature is enabled and
    /// the host's prerequisite is met, and each change is announced once. A
    /// host without dynamic workspaces has no feature. A change to the named
    /// list is announced as namedChanged.
    void part_ownsWhetherTheFeatureRuns()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        settings.setWorkspacesEnabled(false);
        settings.setHostValue(ConfigDefaults::workspacesBehaviorGroup(), TestHost::consentKey(), true);
        NamedWorkspaces part(settings, {}, 20);
        QVERIFY(!part.active());
        QVERIFY(!part.atCap());
        QSignalSpy active(&part, &NamedWorkspaces::activeChanged);
        QSignalSpy named(&part, &NamedWorkspaces::namedChanged);
        settings.setWorkspacesEnabled(true);
#ifndef PLACEMENT_TEST_HOST_NO_WORKSPACES
        QVERIFY(part.available());
        QVERIFY(part.active());
        QCOMPARE(active.count(), 1);
        settings.setHostValue(ConfigDefaults::workspacesBehaviorGroup(), TestHost::consentKey(), true);
        QCOMPARE(active.count(), 1);
        settings.setWorkspacesEnabled(false);
        QVERIFY(!part.active());
        QCOMPARE(active.count(), 2);
#else
        QVERIFY(!part.available());
        QVERIFY(!part.active());
        QCOMPARE(active.count(), 0);
#endif
        settings.setWorkspacesNamedEntries({entry(kId1, QStringLiteral("Mail"))});
        QCOMPARE(named.count(), 1);
    }

    /// The host's prerequisite gates the feature: a change of the host key
    /// that it reads, and a change that the host's watch announces, update
    /// `active` once each.
    void part_followsTheHostPrerequisite()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        settings.setWorkspacesEnabled(true);
        settings.setHostValue(ConfigDefaults::workspacesBehaviorGroup(), TestHost::consentKey(), false);
        NamedWorkspaces part(settings, {}, 20);
        QVERIFY(!part.active());
        QSignalSpy active(&part, &NamedWorkspaces::activeChanged);
#ifndef PLACEMENT_TEST_HOST_NO_WORKSPACES
        settings.setHostValue(ConfigDefaults::workspacesBehaviorGroup(), TestHost::consentKey(), true);
        QVERIFY(part.active());
        QCOMPARE(active.count(), 1);
        // The watch announces a change that nothing caused, so nothing is
        // announced again.
        TestHost::announceWorkspacesPrerequisiteChange();
        QCOMPARE(active.count(), 1);
        // A change outside the settings reaches the part through the watch.
        TestHost::setExternalWorkspacesPrerequisite(false);
        const auto restore = qScopeGuard([] {
            TestHost::setExternalWorkspacesPrerequisite(true);
        });
        TestHost::announceWorkspacesPrerequisiteChange();
        QVERIFY(!part.active());
        QCOMPARE(active.count(), 2);
        TestHost::setExternalWorkspacesPrerequisite(true);
        TestHost::announceWorkspacesPrerequisiteChange();
        QVERIFY(part.active());
        QCOMPARE(active.count(), 3);
        settings.setHostValue(ConfigDefaults::workspacesBehaviorGroup(), TestHost::consentKey(), false);
        QVERIFY(!part.active());
        QCOMPARE(active.count(), 4);
#else
        settings.setHostValue(ConfigDefaults::workspacesBehaviorGroup(), TestHost::consentKey(), true);
        QVERIFY(!part.active());
        QCOMPARE(active.count(), 0);
#endif
    }

    /// The anchors of the Behavior rows are bound in the page, and their
    /// section is the Behavior card.
    void behavior_anchorsAreThePageAnchors()
    {
        const QString text = readQml(QStringLiteral("WorkspacesBehaviorPage.qml"));
        QVERIFY(!text.isEmpty());
        for (const PhosphorControl::ConfigEntry& e : workspacesBehaviorPageEntries()) {
            if (e.section.isEmpty()) {
                continue;
            }
            QVERIFY2(text.contains(QStringLiteral("searchAnchor: \"%1\"").arg(e.anchor)), qPrintable(e.anchor));
            QVERIFY2(text.contains(QStringLiteral("searchAnchor: \"%1\"").arg(e.section)), qPrintable(e.section));
        }
    }

    /// Each page QML takes its ConfigPage as `controller`, reads the
    /// `workspaces` part, and reads nothing from settingsController.
    void pages_readTheirParts_data()
    {
        QTest::addColumn<QString>("file");
        QTest::newRow("behavior") << QStringLiteral("WorkspacesBehaviorPage.qml");
        QTest::newRow("named") << QStringLiteral("NamedWorkspacesPage.qml");
        QTest::newRow("shortcuts") << QStringLiteral("WorkspacesShortcutsPage.qml");
        QTest::newRow("named row") << QStringLiteral("NamedWorkspaceRow.qml");
    }
    void pages_readTheirParts()
    {
        QFETCH(QString, file);
        const QString text = readQml(file);
        QVERIFY(!text.isEmpty());
        QVERIFY(!text.contains(QStringLiteral("settingsController")));
        QVERIFY(text.contains(QStringLiteral("controller.parts.workspaces"))
                || text.contains(QStringLiteral("required property QtObject workspaces")));
    }
};

QTEST_MAIN(TestWorkspacesConfigPages)
#include "test_workspaces_config_pages.moc"
