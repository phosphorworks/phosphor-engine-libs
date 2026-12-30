// SPDX-FileCopyrightText: 2026 Phosphor Works Team
// SPDX-License-Identifier: LGPL-2.1-or-later

#include <PhosphorPlacementControlCore/PlacementModeMismatch.h>

#include <PhosphorPlacementControlCore/PlacementIpcClient.h>

#include <PhosphorControl/Notice.h>
#include <PhosphorControl/PageRegistry.h>
#include <PhosphorEngine/PlacementModePluginLoader.h>
#include <PhosphorPlacementIpc/Names.h>
#include <PhosphorPlacementIpc/PlacementTypes.h>
#include <PhosphorRegistry/PluginCatalog.h>

#include <QCoreApplication>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <utility>

namespace PhosphorPlacementControlCore {

namespace {

constexpr QLatin1StringView kModeModulePrefix("placement-");

QString expectedSettingsModuleFor(const RuntimeModeEntry& mode)
{
    if (!mode.settingsModuleId.isEmpty()) {
        return mode.settingsModuleId;
    }
    return QString(kModeModulePrefix) + mode.id;
}

QString modeDisplayName(const RuntimeModeEntry& mode)
{
    return mode.name.isEmpty() ? mode.id : mode.name;
}

QString modeSuffixLabel(const QString& moduleId)
{
    if (!moduleId.startsWith(kModeModulePrefix)) {
        return moduleId;
    }
    const QString suffix = moduleId.mid(kModeModulePrefix.size());
    if (suffix.isEmpty()) {
        return moduleId;
    }
    return suffix.at(0).toUpper() + suffix.mid(1);
}

QString joinList(const QStringList& items)
{
    return items.join(QStringLiteral(", "));
}

QString trMismatch(const char* sourceText)
{
    return QCoreApplication::translate("PhosphorPlacementControlCore::ModeMismatch", sourceText);
}

QList<RuntimeModeEntry> parseModesListResult(const QJsonValue& value)
{
    QList<RuntimeModeEntry> result;
    const QJsonArray modes = value.isArray() ? value.toArray()
        : value.isObject()                   ? value.toObject().value(QLatin1StringView("modes")).toArray()
                                             : QJsonArray();
    result.reserve(modes.size());
    for (const QJsonValue& itemVal : modes) {
        if (!itemVal.isObject()) {
            continue;
        }
        const QJsonObject item = itemVal.toObject();
        const QString id = item.value(QLatin1StringView("id")).toString().trimmed();
        if (id.isEmpty()) {
            continue;
        }
        RuntimeModeEntry entry;
        entry.id = id;
        entry.name = item.value(QLatin1StringView("name")).toString().trimmed();
        if (entry.name.isEmpty()) {
            entry.name = item.value(QLatin1StringView("displayName")).toString().trimmed();
        }
        entry.settingsModuleId = item.value(QLatin1StringView("settingsModuleId")).toString().trimmed();
        result.append(std::move(entry));
    }
    return result;
}

QString modulePrefixOfPageId(const QString& pageId)
{
    const qsizetype colon = pageId.indexOf(QLatin1Char(':'));
    if (colon <= 0) {
        return QString();
    }
    return pageId.left(colon);
}

} // namespace

QString ModeMismatchResult::noticeText() const
{
    if (!hasMismatch()) {
        return QString();
    }
    const bool hasMissingSettings = !runtimeMissingSettings.isEmpty();
    const bool hasMissingRuntime = !settingsMissingRuntime.isEmpty();
    if (hasMissingSettings && hasMissingRuntime) {
        return trMismatch("Installed placement modes and settings modules do not match.");
    }
    if (hasMissingSettings) {
        if (runtimeMissingSettings.size() == 1) {
            return trMismatch("The %1 placement mode has no settings module installed.")
                .arg(modeDisplayName(runtimeMissingSettings.constFirst()));
        }
        return trMismatch("Some placement modes have no settings module installed.");
    }
    if (settingsMissingRuntime.size() == 1) {
        return trMismatch("The %1 settings module has no matching runtime mode.")
            .arg(settingsMissingRuntime.constFirst());
    }
    return trMismatch("Some placement settings modules have no matching runtime mode.");
}

QString ModeMismatchResult::noticeDetail() const
{
    if (!hasMismatch()) {
        return QString();
    }
    QStringList missingSettingsLabels;
    missingSettingsLabels.reserve(runtimeMissingSettings.size());
    QStringList missingSettingsModeNames;
    missingSettingsModeNames.reserve(runtimeMissingSettings.size());
    for (const RuntimeModeEntry& mode : runtimeMissingSettings) {
        missingSettingsLabels.append(expectedSettingsModuleFor(mode));
        missingSettingsModeNames.append(modeDisplayName(mode));
    }

    QStringList missingRuntimeLabels;
    missingRuntimeLabels.reserve(settingsMissingRuntime.size());
    for (const QString& moduleId : settingsMissingRuntime) {
        missingRuntimeLabels.append(modeSuffixLabel(moduleId));
    }

    const bool hasMissingSettings = !missingSettingsLabels.isEmpty();
    const bool hasMissingRuntime = !missingRuntimeLabels.isEmpty();
    if (hasMissingSettings && hasMissingRuntime) {
        return trMismatch("Missing settings modules: %1. Missing runtime modes: %2. Saved settings stay intact.")
            .arg(joinList(missingSettingsLabels), joinList(missingRuntimeLabels));
    }
    if (hasMissingSettings) {
        return trMismatch("Install %1 to configure %2. Saved settings stay intact.")
            .arg(joinList(missingSettingsLabels), joinList(missingSettingsModeNames));
    }
    return trMismatch("Install the %1 placement mode plugin to use these settings. Saved settings stay intact.")
        .arg(joinList(missingRuntimeLabels));
}

ModeMismatchResult computeModeMismatch(const QList<RuntimeModeEntry>& runtimeModes,
                                       const QStringList& installedControlModules)
{
    ModeMismatchResult result;

    QSet<QString> installedSet;
    for (const QString& moduleId : installedControlModules) {
        const QString trimmed = moduleId.trimmed();
        if (!trimmed.isEmpty()) {
            installedSet.insert(trimmed);
        }
    }

    QSet<QString> seenRuntimeIds;
    QList<RuntimeModeEntry> uniqueRuntime;
    uniqueRuntime.reserve(runtimeModes.size());
    for (const RuntimeModeEntry& mode : runtimeModes) {
        if (mode.id.isEmpty() || seenRuntimeIds.contains(mode.id)) {
            continue;
        }
        seenRuntimeIds.insert(mode.id);
        uniqueRuntime.append(mode);
    }

    for (const RuntimeModeEntry& mode : std::as_const(uniqueRuntime)) {
        const QString expected = expectedSettingsModuleFor(mode);
        const QString conventional = QString(kModeModulePrefix) + mode.id;
        if (!installedSet.contains(expected) && !installedSet.contains(conventional)) {
            result.runtimeMissingSettings.append(mode);
        }
    }

    QStringList sortedModules = installedSet.values();
    sortedModules.sort();
    for (const QString& moduleId : std::as_const(sortedModules)) {
        if (!moduleId.startsWith(kModeModulePrefix) || moduleId.size() <= kModeModulePrefix.size()) {
            continue;
        }
        const QString modeSuffix = moduleId.mid(kModeModulePrefix.size());
        const bool matched =
            std::any_of(uniqueRuntime.cbegin(), uniqueRuntime.cend(), [&](const RuntimeModeEntry& mode) {
                return mode.settingsModuleId == moduleId || mode.id == modeSuffix;
            });
        if (!matched) {
            result.settingsMissingRuntime.append(moduleId);
        }
    }

    std::sort(result.runtimeMissingSettings.begin(), result.runtimeMissingSettings.end(),
              [](const RuntimeModeEntry& a, const RuntimeModeEntry& b) {
                  return a.id < b.id;
              });
    return result;
}

QList<RuntimeModeEntry> scanInstalledRuntimeModes(const QList<PhosphorRegistry::PluginSearchPath>& searchPaths)
{
    PhosphorRegistry::PluginCatalog catalog(PhosphorEngine::PlacementModePluginLoader::placementEngineSeam());
    catalog.setLiveReload(false);
    catalog.setSearchPaths(searchPaths.isEmpty() ? PhosphorEngine::PlacementModePluginLoader::defaultSearchPaths()
                                                 : searchPaths);
    catalog.scan();

    QList<RuntimeModeEntry> modes;
    const QList<PhosphorRegistry::PluginMetadata> offered = catalog.plugins();
    modes.reserve(offered.size());
    for (const PhosphorRegistry::PluginMetadata& plugin : offered) {
        const QJsonObject& meta = plugin.metaData;
        const QString id = meta.value(QLatin1StringView("Id")).toString().trimmed();
        if (id.isEmpty()) {
            continue;
        }
        RuntimeModeEntry entry;
        entry.id = id;
        entry.name = meta.value(QLatin1StringView("Name")).toString().trimmed();
        entry.settingsModuleId = meta.value(QLatin1StringView("SettingsModuleId")).toString().trimmed();
        modes.append(std::move(entry));
    }
    std::sort(modes.begin(), modes.end(), [](const RuntimeModeEntry& a, const RuntimeModeEntry& b) {
        return a.id < b.id;
    });
    return modes;
}

PlacementModeMismatchMonitor::PlacementModeMismatchMonitor(PlacementIpcClient* ipc, QStringList installedControlModules,
                                                           PhosphorControl::PageRegistry* registry,
                                                           QList<PhosphorRegistry::PluginSearchPath> offlineSearchPaths,
                                                           QObject* parent)
    : QObject(parent)
    , m_ipc(ipc)
    , m_registry(registry)
    , m_installedModules(std::move(installedControlModules))
    , m_offlineSearchPaths(std::move(offlineSearchPaths))
    , m_notice(new PhosphorControl::Notice(this))
{
    m_notice->setSeverity(PhosphorControl::Notice::Severity::Information);

    if (m_registry) {
        collectRegistryModules();
        connect(m_registry, &PhosphorControl::PageRegistry::pageRegistered, this, [this](const QString& pageId) {
            const QString mod = modulePrefixOfPageId(pageId);
            if (!mod.isEmpty() && !m_installedModules.contains(mod)) {
                m_installedModules.append(mod);
                recompute();
            }
        });
    }

    if (m_ipc) {
        m_modesChangedSub = m_ipc->subscribe(PhosphorPlacementIpc::Target::Modes, PhosphorPlacementIpc::Event::Changed);
        connect(m_ipc, &PlacementIpcClient::ready, this, &PlacementModeMismatchMonitor::queryIpcModes);
        connect(m_ipc, &PlacementIpcClient::disconnected, this, [this](const QString&) {
            ++m_queryGen;
            refreshOffline();
        });
        connect(m_ipc, &PlacementIpcClient::eventReceived, this,
                [this](const QString& target, const QString& signalName, const QJsonArray&) {
                    if (target == PhosphorPlacementIpc::Target::Modes
                        && signalName == PhosphorPlacementIpc::Event::Changed) {
                        queryIpcModes();
                    }
                });
    }

    // When an IPC socket is configured and has not yet connected or
    // disconnected, wait for ready() or disconnected() before running the
    // offline scan so an in-flight IPC connect never flashes a false-positive
    // offline mismatch notice.
    if (m_ipc && !m_ipc->socketPath().isEmpty() && !m_ipc->isConnected() && !m_ipc->hasDisconnected()) {
        return;
    }

    refresh();
}

PlacementModeMismatchMonitor::~PlacementModeMismatchMonitor()
{
    if (m_ipc && m_modesChangedSub != 0) {
        m_ipc->unsubscribe(m_modesChangedSub);
    }
}

void PlacementModeMismatchMonitor::refresh()
{
    collectRegistryModules();
    if (m_ipc && m_ipc->isConnected()) {
        queryIpcModes();
    } else {
        refreshOffline();
    }
}

void PlacementModeMismatchMonitor::setInstalledControlModules(QStringList installedControlModules)
{
    m_installedModules = std::move(installedControlModules);
    collectRegistryModules();
    recompute();
}

void PlacementModeMismatchMonitor::queryIpcModes()
{
    if (!m_ipc || !m_ipc->isConnected()) {
        refreshOffline();
        return;
    }
    const quint64 gen = ++m_queryGen;
    m_ipc->call(PhosphorPlacementIpc::Target::Modes, QLatin1StringView("list"), {}, this,
                [this, gen](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_queryGen) {
                        return;
                    }
                    const bool validModesPayload = !reply.isError()
                        && (reply.result.isArray()
                            || (reply.result.isObject()
                                && reply.result.toObject().value(QLatin1StringView("modes")).isArray()));
                    if (validModesPayload) {
                        applyRuntimeModes(parseModesListResult(reply.result));
                        return;
                    }
                    queryPlacementStatusFallback(gen);
                });
}

void PlacementModeMismatchMonitor::queryPlacementStatusFallback(quint64 gen)
{
    if (!m_ipc || !m_ipc->isConnected()) {
        refreshOffline();
        return;
    }
    m_ipc->call(PhosphorPlacementIpc::Target::Placement, QLatin1StringView("status"), {}, this,
                [this, gen](const PhosphorIpc::IpcReply& reply) {
                    if (gen != m_queryGen) {
                        return;
                    }
                    if (!reply.isError() && reply.result.isObject()) {
                        const auto status = PhosphorPlacementIpc::PlacementStatus::fromJson(reply.result.toObject());
                        if (status.has_value()) {
                            QHash<QString, QString> offlineSettingsModuleById;
                            for (const RuntimeModeEntry& offline : scanInstalledRuntimeModes(m_offlineSearchPaths)) {
                                if (!offline.id.isEmpty() && !offline.settingsModuleId.isEmpty()) {
                                    offlineSettingsModuleById.insert(offline.id, offline.settingsModuleId);
                                }
                            }
                            QList<RuntimeModeEntry> modes;
                            modes.reserve(status->modes.size());
                            for (const PhosphorPlacementIpc::ModeSummaryInfo& summary : status->modes) {
                                if (summary.id.isEmpty()) {
                                    continue;
                                }
                                modes.append(RuntimeModeEntry{
                                    .id = summary.id,
                                    .name = summary.name,
                                    .settingsModuleId = offlineSettingsModuleById.value(summary.id),
                                });
                            }
                            applyRuntimeModes(std::move(modes));
                            return;
                        }
                    }
                    refreshOffline();
                });
}

void PlacementModeMismatchMonitor::refreshOffline()
{
    applyRuntimeModes(scanInstalledRuntimeModes(m_offlineSearchPaths));
}

void PlacementModeMismatchMonitor::collectRegistryModules()
{
    if (!m_registry) {
        return;
    }
    for (const PhosphorControl::PageRegistry::Entry& entry : m_registry->allPagesRef()) {
        const QString mod = modulePrefixOfPageId(entry.id);
        if (!mod.isEmpty() && !m_installedModules.contains(mod)) {
            m_installedModules.append(mod);
        }
    }
}

void PlacementModeMismatchMonitor::applyRuntimeModes(QList<RuntimeModeEntry> runtimeModes)
{
    m_hasRuntimeModes = true;
    m_runtimeModes = std::move(runtimeModes);
    recompute();
}

void PlacementModeMismatchMonitor::recompute()
{
    if (!m_hasRuntimeModes) {
        return;
    }
    const ModeMismatchResult next = computeModeMismatch(m_runtimeModes, m_installedModules);
    if (next == m_current && m_notice->text() == next.noticeText() && m_notice->detail() == next.noticeDetail()) {
        return;
    }
    m_current = next;
    m_notice->setText(m_current.noticeText());
    m_notice->setDetail(m_current.noticeDetail());
    Q_EMIT mismatchChanged();
}

} // namespace PhosphorPlacementControlCore
