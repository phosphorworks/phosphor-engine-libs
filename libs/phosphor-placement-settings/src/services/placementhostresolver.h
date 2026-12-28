// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <PhosphorConfig/HostDirectory.h>

#include <QList>
#include <QString>
#include <QStringList>
#include <QtTypes>

#include <functional>
#include <optional>

namespace PhosphorPlacementSettings {

/// The placement host that the `placement` settings module edits: its config
/// file, its IPC socket, and how the host was chosen.
struct ResolvedPlacementHost
{
    enum class Source {
        /// No placement host was found for this session, so the module omits
        /// all of its pages.
        None,
        /// A host descriptor from PhosphorConfig::HostDirectory chose the
        /// host and its config file.
        HostDirectory,
        /// No host descriptor resolved, and the host process installed an
        /// explicit PlacementSettingsHost, so the module falls back to the
        /// process's ConfigDefaults::configFilePath().
        LegacyHost,
    };

    Source source = Source::None;
    /// Absolute path to the host's config.json. Empty when source is None.
    QString configPath;
    /// Path to the host's placement IPC socket. Empty when the resolved
    /// descriptor declares no socketRole, when source is None, or when no
    /// socket path can be derived for the current environment.
    QString socketPath;
    /// Schema version of the host's config.json, or nullopt when source is None.
    std::optional<int> configVersion = std::nullopt;
    /// The resolved descriptor when source is HostDirectory.
    std::optional<PhosphorConfig::HostDescriptor> descriptor;
    /// Descriptors that matched the current desktop when several matched and
    /// no record chose between them. Empty unless source is None.
    QList<PhosphorConfig::HostDescriptor> candidates;
    /// Whether a process currently serves the placement IPC socket.
    bool running = false;

    [[nodiscard]] bool isValid() const
    {
        return source != Source::None && !configPath.isEmpty();
    }
};

/// Probe the server process ID of the phosphor-ipc Unix socket at @p socketPath
/// through SO_PEERCRED. @p socketPath must be a filesystem-absolute path
/// starting with '/'. Returns 0 when the path is not filesystem-absolute,
/// absent, refuses the connection, or runs as another user.
[[nodiscard]] qint64 probePlacementSocketPid(const QString& socketPath);

/// Probe candidate socket roles declared by @p descriptors to find a running
/// host's process ID. Checks the recorded host's socket role first when
/// present, then other distinct non-empty roles in descriptor order. Stops at
/// the first non-zero PID. Skips descriptors with an empty socketRole.
[[nodiscard]] qint64
probePlacementHostPid(const QList<PhosphorConfig::HostDescriptor>& descriptors,
                      const std::optional<PhosphorConfig::HostRecord>& record,
                      const std::function<QString(const QString& socketRole)>& socketPathForRole = {},
                      const std::function<qint64(const QString& socketPath)>& probeSocket = {});

/// Choose the placement host from @p descriptors, @p record, @p hostPid and
/// @p currentDesktops through PhosphorConfig::HostDirectory::resolve().
///
/// When HostDirectory chooses a host, its resolved configPath and socketRole
/// always win, even when @p hasExplicitHost is true. A descriptor with an empty
/// socketRole leaves socketPath empty. When HostDirectory yields no host and
/// @p hasExplicitHost is true, falls back to @p legacyConfigPath (or
/// ConfigDefaults::configFilePath()) with the default socket role. Leaves
/// candidates empty. When neither applies, returns Source::None with any
/// ambiguous candidates from HostDirectory::resolve().
[[nodiscard]] ResolvedPlacementHost
resolvePlacementHost(const QList<PhosphorConfig::HostDescriptor>& descriptors,
                     const std::optional<PhosphorConfig::HostRecord>& record, qint64 hostPid,
                     const QStringList& currentDesktops, bool hasExplicitHost,
                     const std::function<QString()>& legacyConfigPath = {},
                     const std::function<QString(const QString& socketRole)>& socketPathForRole = {});

/// Resolve the placement host for this process using
/// PhosphorConfig::HostDirectory("placement"), the running IPC socket peer PID,
/// XDG_CURRENT_DESKTOP, and PhosphorEngineRuntime::hasPlacementSettingsHost().
[[nodiscard]] ResolvedPlacementHost resolvePlacementHost();

} // namespace PhosphorPlacementSettings
