// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_settings_edits.cpp
 * @brief connectSettingsEdits(): every edit of a setting reaches the dirty
 *        tracking of SettingsSession, a key of the host included.
 */

#include "placementsettingsnamespace.h"

#include <QSignalSpy>
#include <QTest>

#include <PhosphorEngineRuntime/Settings.h>
#include "helpers/TestHost.h"
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include "services/settingsedits.h"
#include "helpers/IsolatedConfigGuard.h"

using namespace PhosphorPlacementSettings;
using PhosphorPlacementSettings::TestHelpers::IsolatedConfigGuard;

/// Stands in for SettingsSession: its edited() signal is the sink.
class EditSink : public QObject
{
    Q_OBJECT

Q_SIGNALS:
    void edited();
};

class TestSettingsEdits : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// A write of a Settings Q_PROPERTY reaches the sink.
    void propertyEdit_reachesTheSink()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditSink sink;
        connectSettingsEdits(settings, &sink, QMetaMethod::fromSignal(&EditSink::edited));
        QSignalSpy spy(&sink, &EditSink::edited);

        settings.setWorkspacesMaximizedOwnWorkspace(!settings.workspacesMaximizedOwnWorkspace());

        QVERIFY(spy.count() >= 1);
    }

    /// A write of a key that the host declares (HostSettingsExtension)
    /// reaches the sink. These keys have no Q_PROPERTY on Settings: before
    /// the fix, a change of one of them marked no page dirty.
    void hostEdit_reachesTheSink_data()
    {
        QTest::addColumn<QString>("group");
        QTest::addColumn<QString>("key");
        QTest::addColumn<QVariant>("value");
        QTest::newRow("plain preference")
            << ConfigDefaults::workspacesBehaviorGroup() << TestHost::rebindShortcutsKey() << QVariant(false);
        QTest::newRow("machine-scoped consent")
            << ConfigDefaults::workspacesBehaviorGroup() << TestHost::consentKey() << QVariant(true);
        QTest::newRow("group of the host")
            << TestHost::renderingGroup() << TestHost::gpuKey() << QVariant(QStringLiteral("1002:73bf"));
        QTest::newRow("token key") << ConfigDefaults::animationsGroup() << TestHost::focusedModeKey()
                                   << QVariant(QStringLiteral("revealed"));
    }
    void hostEdit_reachesTheSink()
    {
        QFETCH(QString, group);
        QFETCH(QString, key);
        QFETCH(QVariant, value);
        IsolatedConfigGuard guard;
        Settings settings;
        EditSink sink;
        connectSettingsEdits(settings, &sink, QMetaMethod::fromSignal(&EditSink::edited));
        QSignalSpy spy(&sink, &EditSink::edited);

        QVERIFY(settings.setHostValue(group, key, value));

        QCOMPARE(spy.count(), 1);
    }

    /// A write that does not move the value reaches no sink.
    void hostNoOp_reachesNoSink()
    {
        IsolatedConfigGuard guard;
        Settings settings;
        EditSink sink;
        connectSettingsEdits(settings, &sink, QMetaMethod::fromSignal(&EditSink::edited));
        QSignalSpy spy(&sink, &EditSink::edited);

        const QString group = ConfigDefaults::workspacesBehaviorGroup();
        settings.setHostValue(group, TestHost::rebindShortcutsKey(),
                              settings.hostValue(group, TestHost::rebindShortcutsKey()));

        QCOMPARE(spy.count(), 0);
    }
};

QTEST_MAIN(TestSettingsEdits)
#include "test_settings_edits.moc"
