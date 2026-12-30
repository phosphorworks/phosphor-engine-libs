// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

// The `placement-tiling` module plugin passes phosphor-control's
// ModuleTestHost contract checks in its own process.

#include <PhosphorControl/ModuleTestHost.h>

#include <QDir>
#include <QTest>

#ifndef P_TILING_MODULE_PLUGIN
#error "P_TILING_MODULE_PLUGIN must be defined by tests/CMakeLists.txt"
#endif
#ifndef P_MODULE_STAGING_DIR
#error "P_MODULE_STAGING_DIR must be defined by tests/CMakeLists.txt"
#endif

class TestPlacementTilingModuleTestHost : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void moduleTestHost_passes()
    {
        QDir().mkpath(QStringLiteral(P_MODULE_STAGING_DIR));
        PhosphorControl::ModuleTestHost host(QStringLiteral(P_TILING_MODULE_PLUGIN));
        host.setStagingDirectory(QStringLiteral(P_MODULE_STAGING_DIR));
        const QStringList problems = host.run();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
    }
};

QTEST_MAIN(TestPlacementTilingModuleTestHost)
#include "test_placement_tiling_module_testhost.moc"
