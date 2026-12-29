// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementControlCore/PlacementHostResolver.h>

#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/ConfigMigrationHost.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorIpc/IpcClient.h>
#include <PhosphorIpc/IpcRouter.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorProtocol/ServiceConstants.h>

#include <QFileInfo>

namespace PhosphorPlacementControlCore {

namespace {

/// Distinct non-empty socket roles across @p descriptors, with the recorded
/// host's role first when @p record names an installed descriptor.
QStringList candidateSocketRoles(const QList<PhosphorConfig::HostDescriptor>& descriptors,
                                 const std::optional<PhosphorConfig::HostRecord>& record)
{
    QStringList roles;
    if (record.has_value()) {
        for (const PhosphorConfig::HostDescriptor& descriptor : descriptors) {
            if (descriptor.id == record->host && !descriptor.socketRole.isEmpty()) {
                roles.append(descriptor.socketRole);
                break;
            }
        }
    }
    for (const PhosphorConfig::HostDescriptor& descriptor : descriptors) {
        if (!descriptor.socketRole.isEmpty() && !roles.contains(descriptor.socketRole)) {
            roles.append(descriptor.socketRole);
        }
    }
    return roles;
}

QString resolveSocketPath(const QString& socketRole,
                          const std::function<QString(const QString& socketRole)>& socketPathForRole)
{
    if (socketRole.isEmpty()) {
        return {};
    }
    if (socketPathForRole) {
        return socketPathForRole(socketRole);
    }
    return PhosphorIpc::IpcRouter::displaySocketPathForApp(socketRole);
}

} // namespace

qint64 probePlacementSocketPid(const QString& socketPath)
{
    // QLocalSocket::connectToServer() treats a path not starting with '/' as a
    // name under /tmp, while QFileInfo::exists() checks CWD or Qt resources.
    if (!socketPath.startsWith(QLatin1Char('/')) || !QFileInfo::exists(socketPath)) {
        return 0;
    }
    PhosphorIpc::IpcClient client;
    client.setConnectTimeout(0);
    if (!client.connectToServer(socketPath)) {
        return 0;
    }
    const qint64 pid = client.state() == PhosphorIpc::IpcClient::State::Connected ? client.serverPid() : 0;
    client.close();
    return pid;
}

qint64 probePlacementHostPid(const QList<PhosphorConfig::HostDescriptor>& descriptors,
                             const std::optional<PhosphorConfig::HostRecord>& record,
                             const std::function<QString(const QString& socketRole)>& socketPathForRole,
                             const std::function<qint64(const QString& socketPath)>& probeSocket)
{
    const QStringList roles = candidateSocketRoles(descriptors, record);
    for (const QString& role : roles) {
        const QString socketPath = resolveSocketPath(role, socketPathForRole);
        const qint64 pid = probeSocket ? probeSocket(socketPath) : probePlacementSocketPid(socketPath);
        if (pid > 0) {
            return pid;
        }
    }
    return 0;
}

ResolvedPlacementHost resolvePlacementHost(const QList<PhosphorConfig::HostDescriptor>& descriptors,
                                           const std::optional<PhosphorConfig::HostRecord>& record, qint64 hostPid,
                                           const QStringList& currentDesktops, bool hasExplicitHost,
                                           const std::function<QString()>& legacyConfigPath,
                                           const std::function<QString(const QString& socketRole)>& socketPathForRole)
{
    ResolvedPlacementHost out;
    std::optional<PhosphorConfig::HostResolution> directoryResult;
    if (!descriptors.isEmpty()) {
        directoryResult = PhosphorConfig::HostDirectory::resolve(descriptors, record, hostPid, currentDesktops);
        if (directoryResult->host.has_value() && !directoryResult->configPath.isEmpty()) {
            out.source = ResolvedPlacementHost::Source::HostDirectory;
            out.descriptor = directoryResult->host;
            out.configPath = directoryResult->configPath;
            out.socketPath = resolveSocketPath(directoryResult->host->socketRole, socketPathForRole);
            if (directoryResult->host->configVersion.has_value() && *directoryResult->host->configVersion >= 1) {
                out.configVersion = *directoryResult->host->configVersion;
            } else if (const int hostVersion = PhosphorEngineRuntime::configMigrationHost().schemaVersion;
                       hostVersion > 1) {
                bool matchesMigrationHost = false;
                if (PhosphorEngineRuntime::configMigrationHost().configFilePath != nullptr) {
                    matchesMigrationHost = PhosphorEngineRuntime::isMigrationHostConfigPath(out.configPath);
                } else if (hasExplicitHost) {
                    const QString hostPath =
                        legacyConfigPath ? legacyConfigPath() : PhosphorEngineRuntime::ConfigDefaults::configFilePath();
                    matchesMigrationHost = PhosphorEngineRuntime::isMigrationHostConfigPath(out.configPath, hostPath);
                }
                out.configVersion = matchesMigrationHost ? hostVersion : 1;
            } else {
                out.configVersion = 1;
            }
            out.running = directoryResult->running;
            return out;
        }
    }

    if (hasExplicitHost) {
        const QString path =
            legacyConfigPath ? legacyConfigPath() : PhosphorEngineRuntime::ConfigDefaults::configFilePath();
        if (!path.isEmpty()) {
            out.source = ResolvedPlacementHost::Source::LegacyHost;
            out.configPath = path;
            out.socketPath = resolveSocketPath(QString(PhosphorPlacementIpc::SocketRole), socketPathForRole);
            out.configVersion = PhosphorEngineRuntime::configMigrationHost().schemaVersion;
            out.running = hostPid > 0;
            return out;
        }
    }

    if (directoryResult.has_value()) {
        out.running = directoryResult->running;
        out.candidates = directoryResult->candidates;
    }
    return out;
}

ResolvedPlacementHost resolvePlacementHost()
{
    const PhosphorConfig::HostDirectory directory{QString{PhosphorProtocol::Service::HostApi}};
    const QList<PhosphorConfig::HostDescriptor> descriptors = directory.descriptors();
    const std::optional<PhosphorConfig::HostRecord> record = directory.record();

    const auto socketPathForRole = [](const QString& socketRole) {
        return PhosphorIpc::IpcRouter::displaySocketPathForApp(socketRole);
    };
    const qint64 hostPid = probePlacementHostPid(descriptors, record, socketPathForRole);

    return resolvePlacementHost(
        descriptors, record, hostPid, PhosphorConfig::HostDirectory::currentDesktops(),
        PhosphorEngineRuntime::hasPlacementSettingsHost(),
        [] {
            return PhosphorEngineRuntime::ConfigDefaults::configFilePath();
        },
        socketPathForRole);
}

} // namespace PhosphorPlacementControlCore
