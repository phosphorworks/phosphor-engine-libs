// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementControlCore/PlacementControlSession.h>

#include <PhosphorPlacementControlCore/PlacementIpcClient.h>
#include <PhosphorPlacementControlCore/PlacementModeMismatch.h>
#include <PhosphorPlacementControlCore/PlacementServiceWatcher.h>

#include <PhosphorConfig/IBackend.h>
#include <PhosphorConfig/JsonBackend.h>
#include <PhosphorControl/ApplicationController.h>
#include <PhosphorControl/ModuleContext.h>
#include <PhosphorEngineRuntime/ConfigBackends.h>
#include <PhosphorEngineRuntime/ConfigDefaults.h>
#include <PhosphorEngineRuntime/EngineRegistration.h>
#include <PhosphorEngineRuntime/PlacementCoreSettings.h>
#include <PhosphorEngineRuntime/PlacementSettingsHost.h>
#include <PhosphorEngineRuntime/Settings.h>
#include <PhosphorRules/RuleStore.h>
#include <PhosphorRules/RuleStoreWatcher.h>

#include <QHash>
#include <QList>
#include <QLoggingCategory>

#include <utility>

namespace PhosphorPlacementControlCore {

Q_STATIC_LOGGING_CATEGORY(lcPlacementControlCore, "phosphor.placementcontrol.core")

namespace {

using SessionList = QList<QPointer<PlacementControlSession>>;

QHash<const PhosphorControl::ApplicationController*, SessionList>& sessionRegistry()
{
    static QHash<const PhosphorControl::ApplicationController*, SessionList> registry;
    return registry;
}

QHash<const PhosphorControl::ApplicationController*, std::weak_ptr<PlacementControlSession>>& sharedSessionRegistry()
{
    static QHash<const PhosphorControl::ApplicationController*, std::weak_ptr<PlacementControlSession>> registry;
    return registry;
}

QPointer<PlacementControlSession>& activeSessionSlot()
{
    static QPointer<PlacementControlSession> slot;
    return slot;
}

QString configFileOf(PhosphorConfig::IBackend* backend)
{
    const auto* json = dynamic_cast<const PhosphorConfig::JsonBackend*>(backend);
    return json != nullptr ? json->filePath() : QString();
}

} // namespace

PlacementControlSession::PlacementControlSession(PhosphorControl::ApplicationController* app,
                                                 ResolvedPlacementHost host, PhosphorConfig::IBackend* backend,
                                                 QString configFilePath)
    : QObject(nullptr)
    , m_app(app)
    , m_host(std::move(host))
    , m_backend(backend)
    , m_configFilePath(std::move(configFilePath))
    , m_ruleStore(std::make_unique<PhosphorRules::RuleStore>(
          PhosphorEngineRuntime::ConfigDefaults::rulesFilePathBeside(m_configFilePath)))
    , m_ruleStoreWatcher(std::make_unique<PhosphorRules::RuleStoreWatcher>(*m_ruleStore))
    , m_ipc(std::make_unique<PlacementIpcClient>(m_host.socketPath))
    , m_service(std::make_unique<PlacementServiceWatcher>(m_ipc.get()))
    , m_coreSettings(std::make_unique<PhosphorEngineRuntime::PlacementCoreSettings>(m_backend))
{
    m_ruleStore->load();
    connect(m_service.get(), &PlacementServiceWatcher::runningChanged, this,
            &PlacementControlSession::serviceRunningChanged);
    if (m_app != nullptr) {
        const PhosphorControl::ApplicationController* const appKey = m_app.data();
        sessionRegistry()[appKey].append(this);
        m_appDestroyed = connect(m_app.data(), &QObject::destroyed, this, [appKey] {
            sessionRegistry().remove(appKey);
            sharedSessionRegistry().remove(appKey);
        });
    }
}

PlacementControlSession::~PlacementControlSession()
{
    QObject::disconnect(m_appDestroyed);
    QObject::disconnect(m_settingsSessionDestroyed);
    m_settingsSession = nullptr;
    if (m_service) {
        QObject::disconnect(m_service.get(), nullptr, this, nullptr);
    }
    if (activeSessionSlot() == this) {
        activeSessionSlot().clear();
    }
    auto& registry = sessionRegistry();
    for (auto it = registry.begin(); it != registry.end();) {
        SessionList& list = it.value();
        list.removeIf([this](const QPointer<PlacementControlSession>& entry) {
            return entry.isNull() || entry == this;
        });
        if (list.isEmpty()) {
            it = registry.erase(it);
        } else {
            ++it;
        }
    }
    auto& sharedReg = sharedSessionRegistry();
    for (auto it = sharedReg.begin(); it != sharedReg.end();) {
        if (it.value().expired()) {
            it = sharedReg.erase(it);
        } else {
            ++it;
        }
    }
    stopIpc();
}

std::unique_ptr<PlacementControlSession> PlacementControlSession::create(PhosphorControl::ModuleContext& context,
                                                                         ResolvedPlacementHost host)
{
    if (!host.isValid()) {
        return nullptr;
    }
    const std::optional<int> configVersion = host.configVersion;
    PhosphorConfig::IBackend* backend = context.configBackend(host.configPath, [configVersion](const QString& path) {
        return PhosphorEngineRuntime::createConfigBackend(path, configVersion);
    });
    if (backend == nullptr) {
        qCWarning(lcPlacementControlCore) << "The host gave no config backend, so no placement session was created";
        return nullptr;
    }
    return create(context.application(), std::move(host), backend);
}

std::unique_ptr<PlacementControlSession> PlacementControlSession::create(PhosphorControl::ApplicationController* app,
                                                                         ResolvedPlacementHost host,
                                                                         PhosphorConfig::IBackend* backend)
{
    if (!host.isValid() || backend == nullptr) {
        return nullptr;
    }
    const QString configFile = configFileOf(backend);
    if (configFile.isEmpty()) {
        qCWarning(lcPlacementControlCore) << "The config backend of the host reads no file, so no placement session "
                                             "was created";
        return nullptr;
    }
    // Before the session reads the rules and a module reads the settings and the
    // packs. A host that named its pack folders keeps them. The other
    // registrations are the same for each host.
    PhosphorEngineRuntime::registerEngineRuntime();
    return std::unique_ptr<PlacementControlSession>(
        new PlacementControlSession(app, std::move(host), backend, configFile));
}

std::shared_ptr<PlacementControlSession> PlacementControlSession::acquire(PhosphorControl::ModuleContext& context,
                                                                          ResolvedPlacementHost host)
{
    PhosphorControl::ApplicationController* const app = context.application();
    if (app != nullptr) {
        auto& sharedReg = sharedSessionRegistry();
        const auto it = sharedReg.find(app);
        if (it != sharedReg.end()) {
            if (std::shared_ptr<PlacementControlSession> existing = it.value().lock()) {
                return existing;
            }
            sharedReg.erase(it);
        }
    }
    std::unique_ptr<PlacementControlSession> created = create(context, std::move(host));
    if (!created) {
        return nullptr;
    }
    std::shared_ptr<PlacementControlSession> shared(created.release());
    if (app != nullptr) {
        sharedSessionRegistry().insert(app, shared);
    }
    return shared;
}

std::shared_ptr<PlacementControlSession> PlacementControlSession::acquire(PhosphorControl::ApplicationController* app,
                                                                          ResolvedPlacementHost host,
                                                                          PhosphorConfig::IBackend* backend)
{
    if (app != nullptr) {
        auto& sharedReg = sharedSessionRegistry();
        const auto it = sharedReg.find(app);
        if (it != sharedReg.end()) {
            if (std::shared_ptr<PlacementControlSession> existing = it.value().lock()) {
                return existing;
            }
            sharedReg.erase(it);
        }
    }
    std::unique_ptr<PlacementControlSession> created = create(app, std::move(host), backend);
    if (!created) {
        return nullptr;
    }
    std::shared_ptr<PlacementControlSession> shared(created.release());
    if (app != nullptr) {
        sharedSessionRegistry().insert(app, shared);
    }
    return shared;
}

PlacementControlSession* PlacementControlSession::forApplication(const PhosphorControl::ApplicationController* app)
{
    if (app == nullptr) {
        return nullptr;
    }
    auto& registry = sessionRegistry();
    const auto it = registry.find(app);
    if (it == registry.end()) {
        return nullptr;
    }
    SessionList& list = it.value();
    list.removeIf([](const QPointer<PlacementControlSession>& entry) {
        return entry.isNull();
    });
    if (list.isEmpty()) {
        registry.erase(it);
        return nullptr;
    }
    return list.constFirst().data();
}

PlacementControlSession* PlacementControlSession::activeSession()
{
    return activeSessionSlot().data();
}

void PlacementControlSession::setActiveSession(PlacementControlSession* session)
{
    activeSessionSlot() = session;
}

bool PlacementControlSession::supportsDynamicWorkspaces() const
{
    return PhosphorEngineRuntime::placementSettingsHost().supportsDynamicWorkspaces
        || m_host.hasCapability(HostCapability::DynamicWorkspaces);
}

bool PlacementControlSession::appliesWindowAppearance() const
{
    return PhosphorEngineRuntime::placementSettingsHost().appliesWindowAppearance
        && !m_host.hasCapability(HostCapability::ExternalWindowDecorations);
}

bool PlacementControlSession::activeSupportsDynamicWorkspaces()
{
    if (const PlacementControlSession* active = activeSession()) {
        return active->supportsDynamicWorkspaces();
    }
    return PhosphorEngineRuntime::placementSettingsHost().supportsDynamicWorkspaces;
}

bool PlacementControlSession::activeAppliesWindowAppearance()
{
    if (const PlacementControlSession* active = activeSession()) {
        return active->appliesWindowAppearance();
    }
    return PhosphorEngineRuntime::placementSettingsHost().appliesWindowAppearance;
}

PhosphorEngineRuntime::Settings* PlacementControlSession::ensureSettings()
{
    if (!m_sharedSettings) {
        m_sharedSettings =
            std::make_unique<PhosphorEngineRuntime::Settings>(m_backend, nullptr, m_ruleStore.get(), nullptr);
        connect(m_sharedSettings.get(), &PhosphorEngineRuntime::Settings::configFileRead, this,
                &PlacementControlSession::settingsBaselineChanged);
        if (const auto& settingsCreated = PhosphorEngineRuntime::placementSettingsHost().settingsCreated) {
            settingsCreated(*m_sharedSettings);
        }
    }
    return m_sharedSettings.get();
}

bool PlacementControlSession::isServiceRunning() const
{
    return m_service != nullptr && m_service->isRunning();
}

void PlacementControlSession::setSettingsSession(ISettingsSession* session)
{
    if (m_settingsSession == session) {
        return;
    }
    QObject::disconnect(m_settingsSessionDestroyed);
    m_settingsSession = session;
    if (session != nullptr && session->lifetimeObject() != nullptr) {
        m_settingsSessionDestroyed = connect(session->lifetimeObject(), &QObject::destroyed, this, [this] {
            m_settingsSession = nullptr;
        });
    }
}

void PlacementControlSession::startIpc()
{
    if (m_ipc && !m_ipcStarted) {
        m_ipcStarted = true;
        m_ipc->start();
    }
}

void PlacementControlSession::stopIpc()
{
    m_ipcStarted = false;
    if (m_ipc) {
        m_ipc->stop();
    }
}

void PlacementControlSession::notifySettingsBaselineChanged()
{
    Q_EMIT settingsBaselineChanged();
}

void PlacementControlSession::notifySettingsDirtyChanged()
{
    Q_EMIT settingsDirtyChanged();
}

PlacementModeMismatchMonitor*
PlacementControlSession::ensureModeMismatchMonitor(const QStringList& installedControlModules,
                                                   PhosphorControl::PageRegistry* registry, bool* created)
{
    if (!m_modeMismatchMonitor) {
        m_modeMismatchMonitor =
            std::make_unique<PlacementModeMismatchMonitor>(m_ipc.get(), installedControlModules, registry);
        if (created != nullptr) {
            *created = true;
        }
        return m_modeMismatchMonitor.get();
    }
    if (!installedControlModules.isEmpty()) {
        m_modeMismatchMonitor->setInstalledControlModules(installedControlModules);
    }
    if (created != nullptr) {
        *created = false;
    }
    return m_modeMismatchMonitor.get();
}

void PlacementControlSession::detachFrom(QObject* application)
{
    if (application == nullptr) {
        return;
    }
    for (QObject* root :
         {static_cast<QObject*>(this), static_cast<QObject*>(m_ruleStore.get()),
          static_cast<QObject*>(m_ruleStoreWatcher.get()), static_cast<QObject*>(m_ipc.get()),
          static_cast<QObject*>(m_service.get()), static_cast<QObject*>(m_coreSettings.get()),
          static_cast<QObject*>(m_sharedSettings.get()), static_cast<QObject*>(m_modeMismatchMonitor.get())}) {
        if (root == nullptr) {
            continue;
        }
        QObject::disconnect(root, nullptr, application, nullptr);
        const QList<QObject*> children = root->findChildren<QObject*>();
        for (QObject* child : children) {
            QObject::disconnect(child, nullptr, application, nullptr);
        }
    }
}

} // namespace PhosphorPlacementControlCore
