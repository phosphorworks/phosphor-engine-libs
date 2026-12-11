// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The `placement` module plugin passes the checks of phosphor-control's
// ModuleTestHost. A process of its own: ModuleTestHost loads its own copy of
// the plugin, and two copies in one process would register the QML types of
// the library twice. Built twice, once with a host without dynamic
// workspaces.

#include "helpers/ModuleHarness.h"

#include <PhosphorControl/ModuleTestHost.h>

#include <QTest>

using PhosphorPlacementSettings::TestHelpers::modulePluginPath;
using PhosphorPlacementSettings::TestHelpers::moduleStagingDirectory;

class TestPlacementModuleTestHost : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    /// The checks of phosphor-control pass: the metadata, the registration,
    /// the QML sources, the apply and discard round and the search entries.
    void moduleTestHost_passes()
    {
        PhosphorControl::ModuleTestHost host(modulePluginPath());
        host.setStagingDirectory(moduleStagingDirectory());
        const QStringList problems = host.run();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementModuleTestHost)
#include "test_placement_module_testhost.moc"
