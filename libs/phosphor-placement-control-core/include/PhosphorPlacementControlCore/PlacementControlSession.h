// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "phosphorplacementcontrolcore_export.h"

#include <PhosphorPlacementControlCore/ISettingsSession.h>
#include <PhosphorPlacementControlCore/PlacementHostResolver.h>

#include <QLatin1StringView>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QStringView>

#include <memory>

namespace PhosphorConfig {
class IBackend;
} // namespace PhosphorConfig

namespace PhosphorControl {
class ApplicationController;
class ModuleContext;
} // namespace PhosphorControl

namespace PhosphorEngineRuntime {
class PlacementCoreSettings;
} // namespace PhosphorEngineRuntime

namespace PhosphorRules {
class RuleStore;
class RuleStoreWatcher;
} // namespace PhosphorRules

namespace PhosphorPlacementControlCore {

class PlacementIpcClient;
class PlacementServiceWatcher;

/// Shared per-application session core for placement control modules.
///
/// Owns the resolved placement host metadata (from HostDirectory("placement")
/// or explicit legacy fallback), the shared PhosphorConfig::IBackend opened
/// through ModuleContext::configBackend(), one PhosphorRules::RuleStore beside
/// the config file, one PlacementIpcClient, one PlacementServiceWatcher, and a
/// PlacementCoreSettings facade over the shared backend.
///
/// Both `placement.so` and future per-mode `placement-<mode>.so` control
/// modules share one PlacementControlSession per ApplicationController so all
/// placement modules edit the same host config transaction, watch the same
/// rules.json, and query the same host capabilities.
class PHOSPHORPLACEMENTCONTROLCORE_EXPORT PlacementControlSession : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString hostId READ hostId CONSTANT)
    Q_PROPERTY(QString hostName READ hostName CONSTANT)
    Q_PROPERTY(QString configPath READ configFilePath CONSTANT)
    Q_PROPERTY(QStringList capabilities READ capabilities CONSTANT)
    Q_PROPERTY(bool serviceRunning READ isServiceRunning NOTIFY serviceRunningChanged)
    Q_PROPERTY(bool supportsDynamicWorkspaces READ supportsDynamicWorkspaces CONSTANT)
    Q_PROPERTY(bool appliesWindowAppearance READ appliesWindowAppearance CONSTANT)

public:
    ~PlacementControlSession() override;

    /// Create a PlacementControlSession for @p host on @p context. Opens the
    /// shared config backend through ModuleContext::configBackend(), builds
    /// the RuleStore beside it, creates PlacementIpcClient,
    /// PlacementServiceWatcher, and PlacementCoreSettings, and registers the
    /// session for @p context.application().
    ///
    /// Call on the GUI thread only. Returns nullptr when @p host is invalid,
    /// when @p context yields no config backend, or when the backend reads no
    /// file.
    [[nodiscard]] static std::unique_ptr<PlacementControlSession> create(PhosphorControl::ModuleContext& context,
                                                                         ResolvedPlacementHost host);

    /// Create a PlacementControlSession over an already-opened @p backend for
    /// @p app (may be null in standalone unit tests). @p backend must outlive
    /// the returned session. Call on the GUI thread only. Returns nullptr when
    /// @p host is invalid, @p backend is null, or @p backend reads no file.
    [[nodiscard]] static std::unique_ptr<PlacementControlSession>
    create(PhosphorControl::ApplicationController* app, ResolvedPlacementHost host, PhosphorConfig::IBackend* backend);

    /// Returns the first live PlacementControlSession registered for @p app, or
    /// nullptr if none is registered. Call on the GUI thread only.
    [[nodiscard]] static PlacementControlSession* forApplication(const PhosphorControl::ApplicationController* app);

    /// Returns the most recently installed active PlacementControlSession in
    /// this process, or nullptr when none is active. Call on the GUI thread
    /// only.
    [[nodiscard]] static PlacementControlSession* activeSession();
    static void setActiveSession(PlacementControlSession* session);

    /// Effective host capability checks combining the resolved host descriptor
    /// capabilities with any explicit PlacementSettingsHost installed in this
    /// process.
    [[nodiscard]] bool supportsDynamicWorkspaces() const;
    [[nodiscard]] bool appliesWindowAppearance() const;

    /// Convenience queries against activeSession() combined with
    /// PlacementSettingsHost, used by static topology helpers.
    [[nodiscard]] static bool activeSupportsDynamicWorkspaces();
    [[nodiscard]] static bool activeAppliesWindowAppearance();

    [[nodiscard]] const ResolvedPlacementHost& host() const noexcept
    {
        return m_host;
    }
    [[nodiscard]] QString hostId() const
    {
        return m_host.hostId();
    }
    [[nodiscard]] QString hostName() const
    {
        return m_host.hostName();
    }
    [[nodiscard]] QStringList capabilities() const
    {
        return m_host.capabilities();
    }
    Q_INVOKABLE [[nodiscard]] bool hasCapability(const QString& capability) const
    {
        return m_host.hasCapability(QStringView(capability));
    }
    [[nodiscard]] bool hasCapability(QLatin1StringView capability) const
    {
        return m_host.hasCapability(capability);
    }

    [[nodiscard]] PhosphorConfig::IBackend* backend() const noexcept
    {
        return m_backend;
    }
    [[nodiscard]] QString configFilePath() const
    {
        return m_configFilePath;
    }
    [[nodiscard]] PhosphorRules::RuleStore* ruleStore() const noexcept
    {
        return m_ruleStore.get();
    }
    [[nodiscard]] PhosphorRules::RuleStoreWatcher* ruleStoreWatcher() const noexcept
    {
        return m_ruleStoreWatcher.get();
    }
    [[nodiscard]] PlacementIpcClient* ipcClient() const noexcept
    {
        return m_ipc.get();
    }
    [[nodiscard]] PlacementServiceWatcher* serviceWatcher() const noexcept
    {
        return m_service.get();
    }
    [[nodiscard]] PhosphorEngineRuntime::PlacementCoreSettings* coreSettings() const noexcept
    {
        return m_coreSettings.get();
    }
    [[nodiscard]] bool isServiceRunning() const;

    /// Optional higher-level settings session attached by the primary
    /// `placement` module so sibling per-mode modules can query config health
    /// and page dirty/reset coordination.
    [[nodiscard]] ISettingsSession* settingsSession() const noexcept
    {
        return m_settingsSession;
    }
    void setSettingsSession(ISettingsSession* session);

    /// Stop the shared IPC client cleanly before teardown.
    void stopIpc();

    /// Disconnect all owned QObjects from @p application during teardown.
    void detachFrom(QObject* application);

Q_SIGNALS:
    void serviceRunningChanged();

private:
    PlacementControlSession(PhosphorControl::ApplicationController* app, ResolvedPlacementHost host,
                            PhosphorConfig::IBackend* backend, QString configFilePath);

    QPointer<PhosphorControl::ApplicationController> m_app;
    QMetaObject::Connection m_appDestroyed;
    ResolvedPlacementHost m_host;
    PhosphorConfig::IBackend* m_backend = nullptr;
    QString m_configFilePath;
    std::unique_ptr<PhosphorRules::RuleStore> m_ruleStore;
    std::unique_ptr<PhosphorRules::RuleStoreWatcher> m_ruleStoreWatcher;
    std::unique_ptr<PlacementIpcClient> m_ipc;
    std::unique_ptr<PlacementServiceWatcher> m_service;
    std::unique_ptr<PhosphorEngineRuntime::PlacementCoreSettings> m_coreSettings;
    ISettingsSession* m_settingsSession = nullptr;
    QMetaObject::Connection m_settingsSessionDestroyed;
};

} // namespace PhosphorPlacementControlCore
