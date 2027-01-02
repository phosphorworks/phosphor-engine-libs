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
class PageRegistry;
} // namespace PhosphorControl

namespace PhosphorEngineRuntime {
class PlacementCoreSettings;
class Settings;
} // namespace PhosphorEngineRuntime

namespace PhosphorRules {
class RuleStore;
class RuleStoreWatcher;
} // namespace PhosphorRules

namespace PhosphorPlacementControlCore {

class PlacementIpcClient;
class PlacementModeMismatchMonitor;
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

    /// Acquires the shared PlacementControlSession for @p context.application().
    /// When another placement control module (for example `placement.so` or
    /// `placement-snapping.so`) already created a shared session for the same
    /// application, returns a shared handle to that session so all sibling
    /// placement modules share one Settings, one RuleStore, one IPC connection,
    /// and one config transaction. Otherwise creates a new shared session.
    [[nodiscard]] static std::shared_ptr<PlacementControlSession> acquire(PhosphorControl::ModuleContext& context,
                                                                          ResolvedPlacementHost host);

    /// Acquires the shared PlacementControlSession for @p app over an
    /// already-opened @p backend (for unit tests and direct host callers).
    [[nodiscard]] static std::shared_ptr<PlacementControlSession>
    acquire(PhosphorControl::ApplicationController* app, ResolvedPlacementHost host, PhosphorConfig::IBackend* backend);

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
    [[nodiscard]] QString programName(QLatin1StringView program) const
    {
        return m_host.programName(program);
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
    /// Returns the shared PhosphorEngineRuntime::Settings instance for this
    /// session, creating it once on first call over backend() and ruleStore().
    /// Invokes PlacementSettingsHost::settingsCreated once when created.
    [[nodiscard]] PhosphorEngineRuntime::Settings* ensureSettings();
    [[nodiscard]] PhosphorEngineRuntime::Settings* sharedSettings() const noexcept
    {
        return m_sharedSettings.get();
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

    /// Starts the shared IPC client at most once per session.
    void startIpc();

    /// Stop the shared IPC client cleanly before teardown.
    void stopIpc();

    /// Announces that a module committed, reloaded, or reset the shared
    /// Settings baseline so sibling modules refresh their dirty/modified state.
    void notifySettingsBaselineChanged();

    /// Announces that the primary settings session's dirty page set changed so
    /// sibling per-mode modules refresh their toggle confirmation prompts.
    void notifySettingsDirtyChanged();

    /// Returns the shared PlacementModeMismatchMonitor for this session,
    /// creating it once on first call and updating its known module list on
    /// subsequent calls. Sets @p created to true when this call created it.
    [[nodiscard]] PlacementModeMismatchMonitor*
    ensureModeMismatchMonitor(const QStringList& installedControlModules,
                              PhosphorControl::PageRegistry* registry = nullptr, bool* created = nullptr);
    [[nodiscard]] PlacementModeMismatchMonitor* modeMismatchMonitor() const noexcept
    {
        return m_modeMismatchMonitor.get();
    }

    /// Disconnect all owned QObjects from @p application during teardown.
    void detachFrom(QObject* application);

Q_SIGNALS:
    void serviceRunningChanged();
    void settingsBaselineChanged();
    void settingsDirtyChanged();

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
    std::unique_ptr<PhosphorEngineRuntime::Settings> m_sharedSettings;
    bool m_ipcStarted = false;
    std::unique_ptr<PlacementModeMismatchMonitor> m_modeMismatchMonitor;
};

} // namespace PhosphorPlacementControlCore
