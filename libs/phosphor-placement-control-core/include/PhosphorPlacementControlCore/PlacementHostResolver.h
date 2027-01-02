// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementcontrolcore_export.h"

#include <PhosphorConfig/HostDirectory.h>

#include <QLatin1StringView>
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QtTypes>

#include <functional>
#include <optional>

namespace PhosphorPlacementControlCore {

/// Well-known capability tokens advertised in a placement host descriptor's
/// `Capabilities` array. Modules gate host-specific UI on these capability
/// tokens rather than host names.
namespace HostCapability {
inline constexpr QLatin1StringView DynamicWorkspaces{"dynamic-workspaces"};
inline constexpr QLatin1StringView ExternalWindowDecorations{"external-window-decorations"};
inline constexpr QLatin1StringView KWinEffects{"kwin-effects"};
inline constexpr QLatin1StringView CompositorOutputs{"compositor-outputs"};
inline constexpr QLatin1StringView VirtualScreens{"virtual-screens"};
} // namespace HostCapability

/// Well-known keys of a placement host descriptor's `ProgramNames` object.
namespace HostProgram {
inline constexpr QLatin1StringView LayoutEditor{"layout-editor"};
} // namespace HostProgram

/// The placement host that placement settings modules edit: its config file,
/// its IPC socket, its descriptor and capabilities, and how the host was chosen.
struct PHOSPHORPLACEMENTCONTROLCORE_EXPORT ResolvedPlacementHost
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

    [[nodiscard]] QString hostId() const
    {
        return descriptor.has_value() ? descriptor->id : QString();
    }

    [[nodiscard]] QString hostName() const
    {
        return descriptor.has_value() ? descriptor->name : QString();
    }

    /// The name of the program @p program of the host, such as
    /// HostProgram::LayoutEditor. Empty when the host gives none.
    [[nodiscard]] QString programName(QLatin1StringView program) const
    {
        return descriptor.has_value() ? descriptor->programNames.value(program) : QString();
    }

    [[nodiscard]] QStringList capabilities() const
    {
        return descriptor.has_value() ? descriptor->capabilities : QStringList();
    }

    [[nodiscard]] bool hasCapability(QStringView capability) const
    {
        return descriptor.has_value() && descriptor->hasCapability(capability);
    }

    [[nodiscard]] bool hasCapability(QLatin1StringView capability) const
    {
        return descriptor.has_value() && descriptor->capabilities.contains(capability);
    }

    bool operator==(const ResolvedPlacementHost&) const = default;
};

/// Probe the server process ID of the phosphor-ipc Unix socket at @p socketPath
/// through SO_PEERCRED. @p socketPath must be a filesystem-absolute path
/// starting with '/'. Returns 0 when the path is not filesystem-absolute,
/// absent, refuses the connection, or runs as another user.
[[nodiscard]] PHOSPHORPLACEMENTCONTROLCORE_EXPORT qint64 probePlacementSocketPid(const QString& socketPath);

/// Probe candidate socket roles declared by @p descriptors to find a running
/// host's process ID. Checks the recorded host's socket role first when
/// present, then other distinct non-empty roles in descriptor order. Stops at
/// the first non-zero PID. Skips descriptors with an empty socketRole.
[[nodiscard]] PHOSPHORPLACEMENTCONTROLCORE_EXPORT qint64 probePlacementHostPid(
    const QList<PhosphorConfig::HostDescriptor>& descriptors, const std::optional<PhosphorConfig::HostRecord>& record,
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
[[nodiscard]] PHOSPHORPLACEMENTCONTROLCORE_EXPORT ResolvedPlacementHost resolvePlacementHost(
    const QList<PhosphorConfig::HostDescriptor>& descriptors, const std::optional<PhosphorConfig::HostRecord>& record,
    qint64 hostPid, const QStringList& currentDesktops, bool hasExplicitHost,
    const std::function<QString()>& legacyConfigPath = {},
    const std::function<QString(const QString& socketRole)>& socketPathForRole = {});

/// Resolve the placement host for this process using
/// PhosphorConfig::HostDirectory("placement"), the running IPC socket peer PID,
/// XDG_CURRENT_DESKTOP, and PhosphorEngineRuntime::hasPlacementSettingsHost().
[[nodiscard]] PHOSPHORPLACEMENTCONTROLCORE_EXPORT ResolvedPlacementHost resolvePlacementHost();

} // namespace PhosphorPlacementControlCore
