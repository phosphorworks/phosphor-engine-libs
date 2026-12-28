// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "services/placementhostresolver.h"

#include <PhosphorConfig/HostDirectory.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorIpc/IpcRouter.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

using PhosphorConfig::HostDescriptor;
using PhosphorConfig::HostRecord;
using PhosphorPlacementSettings::probePlacementHostPid;
using PhosphorPlacementSettings::probePlacementSocketPid;
using PhosphorPlacementSettings::ResolvedPlacementHost;
using PhosphorPlacementSettings::resolvePlacementHost;

namespace {

HostDescriptor makeDescriptor(const QString& id, const QString& name, const QString& configPath,
                              const QStringList& desktops,
                              const QString& socketRole = QStringLiteral("phosphor-placement"))
{
    HostDescriptor d;
    d.id = id;
    d.name = name;
    d.socketRole = socketRole;
    d.backend = QStringLiteral("json");
    d.configPath = configPath;
    d.desktops = desktops;
    return d;
}

HostRecord makeRecord(const QString& hostId, const QString& configPath, qint64 pid)
{
    HostRecord r;
    r.host = hostId;
    r.configPath = configPath;
    r.pid = pid;
    r.written = QDateTime::currentDateTimeUtc();
    return r;
}

} // namespace

class TestPlacementHostResolver : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void noDescriptorsAndNoExplicitHost_returnsNone()
    {
        bool legacyCalled = false;
        const ResolvedPlacementHost resolved = resolvePlacementHost(
            {}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false,
            [&legacyCalled] {
                legacyCalled = true;
                return QStringLiteral("/tmp/legacy/config.json");
            },
            [](const QString& role) {
                return QStringLiteral("/run/test/%1.sock").arg(role);
            });

        QCOMPARE(resolved.source, ResolvedPlacementHost::Source::None);
        QVERIFY(!resolved.isValid());
        QVERIFY(resolved.configPath.isEmpty());
        QVERIFY(!resolved.descriptor.has_value());
        QVERIFY(resolved.candidates.isEmpty());
        QVERIFY(!legacyCalled);
    }

    void noDescriptorsWithExplicitHost_fallsBackToLegacyConfig()
    {
        const ResolvedPlacementHost resolved = resolvePlacementHost(
            {}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, true,
            [] {
                return QStringLiteral("/tmp/legacy/config.json");
            },
            [](const QString& role) {
                return QStringLiteral("/run/test/%1.sock").arg(role);
            });

        QCOMPARE(resolved.source, ResolvedPlacementHost::Source::LegacyHost);
        QVERIFY(resolved.isValid());
        QCOMPARE(resolved.configPath, QStringLiteral("/tmp/legacy/config.json"));
        QCOMPARE(resolved.socketPath, QStringLiteral("/run/test/phosphor-placement.sock"));
        QVERIFY(!resolved.descriptor.has_value());
    }

    void singleDescriptorMatchingDesktop_winsOverLegacyAndSkipsLegacyCallback()
    {
        QTemporaryDir configRoot;
        QVERIFY(configRoot.isValid());
        const QByteArray savedConfig = qgetenv("XDG_CONFIG_HOME");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", configRoot.path().toUtf8());
        const auto restore = qScopeGuard([savedConfig, hadConfig] {
            if (hadConfig) {
                qputenv("XDG_CONFIG_HOME", savedConfig);
            } else {
                qunsetenv("XDG_CONFIG_HOME");
            }
        });

        const HostDescriptor alpha =
            makeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                           QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/alpha/config.json"),
                           {QStringLiteral("DesktopAlpha")}, QStringLiteral("custom-placement"));

        bool legacyCalled = false;
        const ResolvedPlacementHost resolved = resolvePlacementHost(
            {alpha}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, true,
            [&legacyCalled] {
                legacyCalled = true;
                return QStringLiteral("/tmp/legacy/config.json");
            },
            [](const QString& role) {
                return QStringLiteral("/run/test/%1.sock").arg(role);
            });

        QCOMPARE(resolved.source, ResolvedPlacementHost::Source::HostDirectory);
        QVERIFY(resolved.isValid());
        QVERIFY(resolved.descriptor.has_value());
        QCOMPARE(resolved.descriptor->id, QStringLiteral("alpha"));
        QCOMPARE(resolved.configPath, configRoot.filePath(QStringLiteral("phosphor-works/alpha/config.json")));
        QCOMPARE(resolved.socketPath, QStringLiteral("/run/test/custom-placement.sock"));
        QVERIFY(!legacyCalled);
    }

    void twoDescriptors_runningHostRecordWinsRegardlessOfDesktop()
    {
        const HostDescriptor alpha = makeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                                    QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/alpha/config.json"),
                                                    {QStringLiteral("DesktopAlpha")});
        const HostDescriptor beta = makeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"),
                                                   QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/beta/config.json"),
                                                   {QStringLiteral("DesktopBeta")});

        constexpr qint64 RunningPid = 42424;
        const QString betaConfig = QStringLiteral("/tmp/active-beta/config.json");
        const HostRecord record = makeRecord(QStringLiteral("beta"), betaConfig, RunningPid);

        const ResolvedPlacementHost resolved = resolvePlacementHost(
            {alpha, beta}, record, RunningPid, {QStringLiteral("DesktopAlpha")}, false, {}, [](const QString& role) {
                return QStringLiteral("/run/test/%1.sock").arg(role);
            });

        QCOMPARE(resolved.source, ResolvedPlacementHost::Source::HostDirectory);
        QVERIFY(resolved.isValid());
        QVERIFY(resolved.running);
        QVERIFY(resolved.descriptor.has_value());
        QCOMPARE(resolved.descriptor->id, QStringLiteral("beta"));
        QCOMPARE(resolved.configPath, betaConfig);
    }

    void twoDescriptors_desktopFallbackAndAmbiguousCandidates()
    {
        QTemporaryDir configRoot;
        QVERIFY(configRoot.isValid());
        const QByteArray savedConfig = qgetenv("XDG_CONFIG_HOME");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", configRoot.path().toUtf8());
        const auto restore = qScopeGuard([savedConfig, hadConfig] {
            if (hadConfig) {
                qputenv("XDG_CONFIG_HOME", savedConfig);
            } else {
                qunsetenv("XDG_CONFIG_HOME");
            }
        });

        const HostDescriptor alpha = makeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                                    QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/alpha/config.json"),
                                                    {QStringLiteral("DesktopAlpha"), QStringLiteral("SharedDesktop")});
        const HostDescriptor beta = makeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"),
                                                   QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/beta/config.json"),
                                                   {QStringLiteral("DesktopBeta"), QStringLiteral("SharedDesktop")});

        // Single desktop match chooses that host.
        const ResolvedPlacementHost matched =
            resolvePlacementHost({alpha, beta}, std::nullopt, 0, {QStringLiteral("DesktopBeta")}, false);
        QCOMPARE(matched.source, ResolvedPlacementHost::Source::HostDirectory);
        QVERIFY(matched.descriptor.has_value());
        QCOMPARE(matched.descriptor->id, QStringLiteral("beta"));
        QCOMPARE(matched.configPath, configRoot.filePath(QStringLiteral("phosphor-works/beta/config.json")));

        // No matching desktop returns None with empty candidates.
        const ResolvedPlacementHost unmatched =
            resolvePlacementHost({alpha, beta}, std::nullopt, 0, {QStringLiteral("OtherDesktop")}, false);
        QCOMPARE(unmatched.source, ResolvedPlacementHost::Source::None);
        QVERIFY(!unmatched.isValid());
        QVERIFY(unmatched.candidates.isEmpty());

        // Ambiguous desktop match returns None with both candidates listed.
        const ResolvedPlacementHost ambiguous =
            resolvePlacementHost({alpha, beta}, std::nullopt, 0, {QStringLiteral("SharedDesktop")}, false);
        QCOMPARE(ambiguous.source, ResolvedPlacementHost::Source::None);
        QVERIFY(!ambiguous.isValid());
        QCOMPARE(ambiguous.candidates.size(), 2);

        // User choice (pid 0) resolves the ambiguity.
        const QString alphaPath = configRoot.filePath(QStringLiteral("phosphor-works/alpha/config.json"));
        const ResolvedPlacementHost chosen =
            resolvePlacementHost({alpha, beta}, makeRecord(QStringLiteral("alpha"), alphaPath, 0), 0,
                                 {QStringLiteral("SharedDesktop")}, false);
        QCOMPARE(chosen.source, ResolvedPlacementHost::Source::HostDirectory);
        QVERIFY(chosen.descriptor.has_value());
        QCOMPARE(chosen.descriptor->id, QStringLiteral("alpha"));
        QCOMPARE(chosen.configPath, alphaPath);
    }

    void probeSocketPid_readsRunningRouterPidAndZeroWhenStopped()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString socketPath = dir.filePath(QStringLiteral("placement-probe.sock"));

        QCOMPARE(probePlacementSocketPid(QString()), 0);
        QCOMPARE(probePlacementSocketPid(socketPath), 0);

        PhosphorIpc::IpcRouter router;
        QVERIFY(router.start(socketPath));
        QCOMPARE(probePlacementSocketPid(socketPath), QCoreApplication::applicationPid());

        router.stop();
        QCOMPARE(probePlacementSocketPid(socketPath), 0);
    }

    void probeSocketPid_rejectsRelativeAndResourcePaths()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString savedCwd = QDir::currentPath();
        QVERIFY(QDir::setCurrent(dir.path()));
        const auto restoreCwd = qScopeGuard([savedCwd] {
            QDir::setCurrent(savedCwd);
        });

        const QString relativeName = QStringLiteral("relative-probe.sock");
        PhosphorIpc::IpcRouter router;
        QVERIFY(router.start(dir.filePath(relativeName)));
        const auto stopRouter = qScopeGuard([&router] {
            router.stop();
        });

        // Even though the socket exists relative to CWD, non-absolute paths must return 0.
        QVERIFY(QFile::exists(relativeName));
        QCOMPARE(probePlacementSocketPid(relativeName), 0);
        QCOMPARE(probePlacementSocketPid(QStringLiteral("./") + relativeName), 0);
        QCOMPARE(probePlacementSocketPid(QStringLiteral(":/qt/resource.sock")), 0);
    }

    void twoDescriptorsWithDistinctSocketRoles_probesRecordedLaterHostAndResolvesIt()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString alphaSock = dir.filePath(QStringLiteral("alpha.sock"));
        const QString betaSock = dir.filePath(QStringLiteral("beta.sock"));

        PhosphorIpc::IpcRouter betaRouter;
        QVERIFY(betaRouter.start(betaSock));
        const auto stopRouter = qScopeGuard([&betaRouter] {
            betaRouter.stop();
        });

        const HostDescriptor alpha =
            makeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                           QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/alpha/config.json"),
                           {QStringLiteral("DesktopAlpha")}, QStringLiteral("alpha-placement"));
        const HostDescriptor beta = makeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"),
                                                   QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/beta/config.json"),
                                                   {QStringLiteral("DesktopBeta")}, QStringLiteral("beta-placement"));

        const QString betaConfig = dir.filePath(QStringLiteral("beta/config.json"));
        const HostRecord record = makeRecord(QStringLiteral("beta"), betaConfig, QCoreApplication::applicationPid());

        QStringList probedRoles;
        const auto socketForRole = [&](const QString& role) {
            probedRoles.append(role);
            if (role == QLatin1String("alpha-placement")) {
                return alphaSock;
            }
            if (role == QLatin1String("beta-placement")) {
                return betaSock;
            }
            return QString();
        };

        const qint64 pid = probePlacementHostPid({alpha, beta}, record, socketForRole);
        QCOMPARE(pid, QCoreApplication::applicationPid());
        // Recorded host's role was probed first and matched immediately.
        QCOMPARE(probedRoles, QStringList{QStringLiteral("beta-placement")});

        const ResolvedPlacementHost resolved = resolvePlacementHost(
            {alpha, beta}, record, pid, {QStringLiteral("DesktopAlpha")}, false, {}, socketForRole);
        QCOMPARE(resolved.source, ResolvedPlacementHost::Source::HostDirectory);
        QVERIFY(resolved.running);
        QVERIFY(resolved.descriptor.has_value());
        QCOMPARE(resolved.descriptor->id, QStringLiteral("beta"));
        QCOMPARE(resolved.configPath, betaConfig);
        QCOMPARE(resolved.socketPath, betaSock);
    }

    void descriptorWithoutSocketRole_skipsProbingAndLeavesSocketPathEmpty()
    {
        QTemporaryDir configRoot;
        QVERIFY(configRoot.isValid());
        const QByteArray savedConfig = qgetenv("XDG_CONFIG_HOME");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", configRoot.path().toUtf8());
        const auto restore = qScopeGuard([savedConfig, hadConfig] {
            if (hadConfig) {
                qputenv("XDG_CONFIG_HOME", savedConfig);
            } else {
                qunsetenv("XDG_CONFIG_HOME");
            }
        });

        HostDescriptor busOnly = makeDescriptor(QStringLiteral("bus-only"), QStringLiteral("Bus Only Host"),
                                                QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/bus-only/config.json"),
                                                {QStringLiteral("DesktopBus")}, QString());
        busOnly.busName = QStringLiteral("org.example.Placement");

        bool socketLookedUp = false;
        const auto socketForRole = [&socketLookedUp](const QString& role) {
            socketLookedUp = true;
            return QStringLiteral("/run/test/%1.sock").arg(role);
        };

        QCOMPARE(probePlacementHostPid({busOnly}, std::nullopt, socketForRole), 0);
        QVERIFY(!socketLookedUp);

        const ResolvedPlacementHost resolved =
            resolvePlacementHost({busOnly}, std::nullopt, 0, {QStringLiteral("DesktopBus")}, false, {}, socketForRole);
        QCOMPARE(resolved.source, ResolvedPlacementHost::Source::HostDirectory);
        QVERIFY(resolved.isValid());
        QVERIFY(resolved.socketPath.isEmpty());
        QVERIFY(!socketLookedUp);
    }

    void ambiguousDescriptorsWithExplicitHost_fallsBackCleanlyWithoutStaleCandidates()
    {
        const HostDescriptor alpha = makeDescriptor(QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
                                                    QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/alpha/config.json"),
                                                    {QStringLiteral("SharedDesktop")});
        const HostDescriptor beta = makeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"),
                                                   QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/beta/config.json"),
                                                   {QStringLiteral("SharedDesktop")});

        const auto legacy = [] {
            return QStringLiteral("/tmp/legacy/config.json");
        };
        const auto socketForRole = [](const QString& role) {
            return QStringLiteral("/run/test/%1.sock").arg(role);
        };

        const ResolvedPlacementHost idleFallback = resolvePlacementHost(
            {alpha, beta}, std::nullopt, 0, {QStringLiteral("SharedDesktop")}, true, legacy, socketForRole);
        QCOMPARE(idleFallback.source, ResolvedPlacementHost::Source::LegacyHost);
        QVERIFY(idleFallback.isValid());
        QCOMPARE(idleFallback.configPath, QStringLiteral("/tmp/legacy/config.json"));
        QVERIFY(idleFallback.candidates.isEmpty());
        QCOMPARE(idleFallback.running, false);

        const ResolvedPlacementHost runningFallback = resolvePlacementHost(
            {alpha, beta}, std::nullopt, 12345, {QStringLiteral("SharedDesktop")}, true, legacy, socketForRole);
        QCOMPARE(runningFallback.source, ResolvedPlacementHost::Source::LegacyHost);
        QVERIFY(runningFallback.candidates.isEmpty());
        QCOMPARE(runningFallback.running, true);
    }

    void configVersion_resolvesPerHostAndFallsBackSafely()
    {
        QTemporaryDir configRoot;
        QVERIFY(configRoot.isValid());
        const QByteArray savedConfig = qgetenv("XDG_CONFIG_HOME");
        const bool hadConfig = qEnvironmentVariableIsSet("XDG_CONFIG_HOME");
        qputenv("XDG_CONFIG_HOME", configRoot.path().toUtf8());
        const auto restoreEnv = qScopeGuard([savedConfig, hadConfig] {
            if (hadConfig) {
                qputenv("XDG_CONFIG_HOME", savedConfig);
            } else {
                qunsetenv("XDG_CONFIG_HOME");
            }
        });

        static QString s_alphaPath;
        s_alphaPath = configRoot.filePath(QStringLiteral("phosphor-works/alpha/config.json"));

        const auto savedHost = PhosphorEngineRuntime::configMigrationHost();
        const auto restoreHost = qScopeGuard([savedHost] {
            PhosphorEngineRuntime::setConfigMigrationHost(savedHost);
        });
        PhosphorEngineRuntime::ConfigMigrationHost host;
        host.schemaVersion = 12;
        host.configFilePath = []() {
            return s_alphaPath;
        };
        PhosphorEngineRuntime::setConfigMigrationHost(host);

        // 1. Explicit ConfigVersion: 1 wins over process-wide schemaVersion 12.
        HostDescriptor betaExplicit = makeDescriptor(QStringLiteral("beta"), QStringLiteral("Beta Host"),
                                                     QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/beta/config.json"),
                                                     {QStringLiteral("DesktopBeta")});
        betaExplicit.configVersion = 1;
        const ResolvedPlacementHost resolvedBetaExplicit =
            resolvePlacementHost({betaExplicit}, std::nullopt, 0, {QStringLiteral("DesktopBeta")}, false);
        QCOMPARE(resolvedBetaExplicit.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedBetaExplicit.configVersion, std::optional<int>(1));

        // 2. Explicit ConfigVersion: 12 propagates cleanly.
        HostDescriptor alphaExplicit = makeDescriptor(
            QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
            QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/alpha/config.json"), {QStringLiteral("DesktopAlpha")});
        alphaExplicit.configVersion = 12;
        const ResolvedPlacementHost resolvedAlphaExplicit =
            resolvePlacementHost({alphaExplicit}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false);
        QCOMPARE(resolvedAlphaExplicit.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedAlphaExplicit.configVersion, std::optional<int>(12));

        // 3. Omitted ConfigVersion for a foreign host defaults to 1 (not 12).
        const HostDescriptor betaOmitted = makeDescriptor(
            QStringLiteral("beta"), QStringLiteral("Beta Host"),
            QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/beta/config.json"), {QStringLiteral("DesktopBeta")});
        const ResolvedPlacementHost resolvedBetaOmitted =
            resolvePlacementHost({betaOmitted}, std::nullopt, 0, {QStringLiteral("DesktopBeta")}, false);
        QCOMPARE(resolvedBetaOmitted.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedBetaOmitted.configVersion, std::optional<int>(1));

        // 4. Omitted ConfigVersion for the migration host's own config path uses schemaVersion (12).
        const HostDescriptor alphaOmitted = makeDescriptor(
            QStringLiteral("alpha"), QStringLiteral("Alpha Host"),
            QStringLiteral("$XDG_CONFIG_HOME/phosphor-works/alpha/config.json"), {QStringLiteral("DesktopAlpha")});
        const ResolvedPlacementHost resolvedAlphaOmitted =
            resolvePlacementHost({alphaOmitted}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false);
        QCOMPARE(resolvedAlphaOmitted.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedAlphaOmitted.configVersion, std::optional<int>(12));

        // 5. Legacy fallback uses schemaVersion (12).
        const ResolvedPlacementHost resolvedLegacy = resolvePlacementHost(
            {}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, true,
            [] {
                return s_alphaPath;
            },
            [](const QString& role) {
                return QStringLiteral("/run/test/%1.sock").arg(role);
            });
        QCOMPARE(resolvedLegacy.source, ResolvedPlacementHost::Source::LegacyHost);
        QCOMPARE(resolvedLegacy.configVersion, std::optional<int>(12));

        // 6. Non-positive ConfigVersion in a descriptor is ignored and falls back safely.
        HostDescriptor betaNonPositive = betaOmitted;
        betaNonPositive.configVersion = 0;
        const ResolvedPlacementHost resolvedNonPositive =
            resolvePlacementHost({betaNonPositive}, std::nullopt, 0, {QStringLiteral("DesktopBeta")}, false);
        QCOMPARE(resolvedNonPositive.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedNonPositive.configVersion, std::optional<int>(1));

        // 7. When configFilePath is null and hasExplicitHost is true, omitted
        // ConfigVersion matches against legacyConfigPath.
        PhosphorEngineRuntime::ConfigMigrationHost noPathHost;
        noPathHost.schemaVersion = 12;
        PhosphorEngineRuntime::setConfigMigrationHost(noPathHost);
        const ResolvedPlacementHost resolvedExplicitMatch =
            resolvePlacementHost({alphaOmitted}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, true, [] {
                return s_alphaPath;
            });
        QCOMPARE(resolvedExplicitMatch.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedExplicitMatch.configVersion, std::optional<int>(12));

        const ResolvedPlacementHost resolvedNeutralNoPath =
            resolvePlacementHost({alphaOmitted}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false);
        QCOMPARE(resolvedNeutralNoPath.source, ResolvedPlacementHost::Source::HostDirectory);
        QCOMPARE(resolvedNeutralNoPath.configVersion, std::optional<int>(1));

        // 8. Unresolved host leaves configVersion empty.
        const ResolvedPlacementHost resolvedNone =
            resolvePlacementHost({}, std::nullopt, 0, {QStringLiteral("DesktopAlpha")}, false);
        QCOMPARE(resolvedNone.source, ResolvedPlacementHost::Source::None);
        QCOMPARE(resolvedNone.configVersion, std::nullopt);
    }
};

QTEST_GUILESS_MAIN(TestPlacementHostResolver)
#include "test_placement_host_resolver.moc"
