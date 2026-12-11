// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

/**
 * @file test_settings_edits.cpp
 * @brief connectSettingsEdits(): every edit of a setting of the engine reaches
 *        the dirty tracking of SettingsSession, and an edit of a key of the
 *        host does not.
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
    /// reaches no sink. No page of the module owns such a key: the host's
    /// extension tracks it in its own staging domain, so a mark of the
    /// module's page would stay on a page that has nothing to save.
    void hostEdit_reachesNoSink_data()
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
    void hostEdit_reachesNoSink()
    {
        QFETCH(QString, group);
        QFETCH(QString, key);
        QFETCH(QVariant, value);
        IsolatedConfigGuard guard;
        Settings settings;
        EditSink sink;
        connectSettingsEdits(settings, &sink, QMetaMethod::fromSignal(&EditSink::edited));
        QSignalSpy spy(&sink, &EditSink::edited);

        QSignalSpy hostSpy(&settings, &Settings::hostValueChanged);
        QVERIFY(settings.setHostValue(group, key, value));

        QCOMPARE(hostSpy.count(), 1);
        QCOMPARE(spy.count(), 0);
    }
};

QTEST_MAIN(TestSettingsEdits)
#include "test_settings_edits.moc"
